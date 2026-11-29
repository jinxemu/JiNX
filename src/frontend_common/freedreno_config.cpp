// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <system_error>
#include <vector>

#include <fmt/format.h>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "frontend_common/freedreno_config.h"

namespace FrontendCommon::Freedreno {

namespace {

constexpr const char* GLOBAL_FILE_NAME = "freedreno.conf";
constexpr const char* GAME_DIR_NAME = "freedreno_games";

/// What ApplyForGameProcess did, for LogApplied (the log is not running when it runs).
struct Applied {
    bool ran = false;
    u64 program_id = 0;
    bool from_arg = false;
    bool global_only = false;
    LaunchVariables launch;
    std::vector<std::string> failed;   ///< names setenv refused
    std::vector<std::string> replaced; ///< names that were already in the environment
    std::vector<std::string> skipped;  ///< reserved names
};

Applied& LastApplied() {
    static Applied applied;
    return applied;
}

std::string_view Trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() &&
           (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) {
        text.remove_suffix(1);
    }
    return text;
}

const char* SourceName(Source source) {
    switch (source) {
    case Source::Game:
        return "the game's own file";
    case Source::Global:
        return "the global file";
    case Source::None:
        break;
    }
    return "no file";
}

} // namespace

std::filesystem::path GlobalFile() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / GLOBAL_FILE_NAME;
}

std::filesystem::path GameFile(u64 program_id) {
    // Upper case, like the game's settings file (config/custom/<program id>.ini)
    return Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / GAME_DIR_NAME /
           fmt::format("{:016X}.conf", program_id);
}

bool IsValidName(std::string_view name) {
    if (name.empty() || name.size() > 128 || (name.front() >= '0' && name.front() <= '9')) {
        return false;
    }
    for (const char c : name) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                        c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool IsValidValue(std::string_view value) {
    return value.find_first_of(std::string_view("\r\n\0", 3)) == std::string_view::npos;
}

std::optional<Variables> Read(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) {
        return std::nullopt;
    }
    Variables variables;
    std::string line;
    while (std::getline(in, line)) {
        const std::string_view text = Trim(line);
        if (text.empty() || text.front() == '#') {
            continue;
        }
        const auto eq = text.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view name = Trim(text.substr(0, eq));
        if (!IsValidName(name)) {
            continue;
        }
        // Spaces around the value mean nothing to Mesa's lists; inside it they are kept
        variables[std::string(name)] = std::string(Trim(text.substr(eq + 1)));
    }
    if (in.bad()) {
        return std::nullopt;
    }
    return variables;
}

bool Write(const std::filesystem::path& file, const Variables& variables) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (ec) {
        return false;
    }
    std::string text = "# Mesa Freedreno / Turnip variables, one NAME=VALUE per line.\n"
                       "# JiNX applies them when a game starts.\n";
    for (const auto& [name, value] : variables) {
        if (!IsValidName(name) || !IsValidValue(value)) {
            return false;
        }
        text += name;
        text += '=';
        text += value;
        text += '\n';
    }
    std::filesystem::path temp = file;
    temp += ".tmp";
    FILE* fp = std::fopen(Common::FS::PathToUTF8String(temp).c_str(), "wb");
    if (fp == nullptr) {
        return false;
    }
    bool ok = std::fwrite(text.data(), 1, text.size(), fp) == text.size();
    ok = std::fflush(fp) == 0 && ok;
#ifndef _WIN32
    ok = fsync(fileno(fp)) == 0 && ok;
#endif
    ok = std::fclose(fp) == 0 && ok;
    if (ok) {
        std::filesystem::rename(temp, file, ec);
        ok = !ec;
    }
    if (!ok) {
        std::filesystem::remove(temp, ec);
    }
    return ok;
}

bool Remove(const std::filesystem::path& file) {
    std::error_code ec;
    std::filesystem::remove(file, ec);
    return !ec && !std::filesystem::exists(file, ec);
}

JinxUse UsedByJinx(std::string_view name) {
    if (name == "IR3_SHADER_DEBUG") {
        return JinxUse::ShaderDebug;
    }
    if (name == "VK_INSTANCE_LAYERS" || name == "VK_LOADER_LAYERS_ENABLE" ||
        name == "VK_LOADER_LAYERS_DISABLE") {
        return JinxUse::VulkanLayers;
    }
    // Also by its name before the rename to JiNX, which still works (common/jinx_env.h)
    if (name == "JINX_KEEP_VR_LAYER" || name == "EDINX_KEEP_VR_LAYER") {
        return JinxUse::KeepVrLayer;
    }
    if (name == PROGRAM_ID_ENV) {
        return JinxUse::Reserved;
    }
    return JinxUse::None;
}

LaunchVariables ForLaunch(u64 program_id, bool global_only) {
    LaunchVariables out;
    if (program_id != 0 && !global_only) {
        const auto file = GameFile(program_id);
        if (auto variables = Read(file)) {
            out.variables = std::move(*variables);
            out.source = Source::Game;
            out.file = file;
            return out;
        }
    }
    const auto file = GlobalFile();
    if (auto variables = Read(file)) {
        out.variables = std::move(*variables);
        out.source = Source::Global;
        out.file = file;
    }
    return out;
}

void ApplyForGameProcess([[maybe_unused]] int argc, [[maybe_unused]] char* argv[], bool global_only) {
    Applied& applied = LastApplied();
    applied = {};
    applied.ran = true;
    applied.global_only = global_only;
#ifndef _WIN32
    const auto parse = [](const char* text) -> u64 {
        char* end = nullptr;
        errno = 0;
        const unsigned long long value = std::strtoull(text, &end, 16);
        return errno == 0 && end != text && *end == '\0' ? static_cast<u64>(value) : 0;
    };
    const std::string_view arg_prefix{PROGRAM_ID_ARG};
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--") {
            break;
        }
        if (arg == arg_prefix && i + 1 < argc) {
            applied.program_id = parse(argv[i + 1]);
            applied.from_arg = true;
            break;
        }
        if (arg.size() > arg_prefix.size() + 1 && arg.starts_with(arg_prefix) &&
            arg[arg_prefix.size()] == '=') {
            applied.program_id = parse(argv[i] + arg_prefix.size() + 1);
            applied.from_arg = true;
            break;
        }
    }
    if (const char* id = std::getenv(PROGRAM_ID_ENV); id != nullptr) {
        if (applied.program_id == 0) {
            applied.program_id = parse(id);
        }
        // Only for this process: the game's own children must not take it for theirs
        unsetenv(PROGRAM_ID_ENV);
    }
    applied.launch = ForLaunch(applied.program_id, global_only);
    for (const auto& [name, value] : applied.launch.variables) {
        if (UsedByJinx(name) == JinxUse::Reserved) {
            applied.skipped.push_back(name);
            continue;
        }
        if (std::getenv(name.c_str()) != nullptr) {
            applied.replaced.push_back(name);
        }
        if (setenv(name.c_str(), value.c_str(), 1) != 0) {
            applied.failed.push_back(name);
        }
    }
#endif
}

void LogApplied() {
    const Applied& applied = LastApplied();
    if (!applied.ran) {
        return;
    }
    const LaunchVariables& launch = applied.launch;
    if (applied.program_id != 0) {
        LOG_INFO(Frontend, "[Freedreno] Game {:016X} (from {})", applied.program_id,
                 applied.from_arg ? PROGRAM_ID_ARG : PROGRAM_ID_ENV);
    } else {
        LOG_INFO(Frontend,
                 "[Freedreno] Game not known at start (no {} argument, e.g. an older Steam shortcut): "
                 "only the global file applies; a game's own variables need its shortcut made again",
                 PROGRAM_ID_ARG);
    }
    if (launch.source == Source::None) {
        LOG_INFO(Frontend, "[Freedreno] No variables file");
        return;
    }
    LOG_INFO(Frontend, "[Freedreno] {} variable(s) from {} ({}){}", launch.variables.size(),
             SourceName(launch.source), Common::FS::PathToUTF8String(launch.file),
             applied.global_only ? ", global settings start" : "");
    for (const auto& [name, value] : launch.variables) {
        LOG_INFO(Frontend, "[Freedreno] {}={}", name, value);
    }
    for (const auto& name : applied.replaced) {
        LOG_INFO(Frontend, "[Freedreno] {} was already set in the environment; the file's value is used",
                 name);
    }
    for (const auto& name : applied.skipped) {
        LOG_WARNING(Frontend, "[Freedreno] {} is JiNX's own and was not applied", name);
    }
    for (const auto& name : applied.failed) {
        LOG_ERROR(Frontend, "[Freedreno] Could not set {}", name);
    }
}

} // namespace FrontendCommon::Freedreno
