// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/file_sys/companion_modules.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <fstream>
#include <sstream>
#include <system_error>

#include <fmt/format.h>

#ifdef __linux__
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace FileSys::CompanionModules {

namespace {

std::string Upper(std::string_view s) {
    std::string out{s};
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

bool IsHex(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
    });
}

/// A build ID as the NSO header holds it: 0x20 bytes, so 64 hex digits padded with zeros.
std::string Padded(std::string_view hex) {
    std::string out = Upper(hex);
    if (out.size() < 64) {
        out.append(64 - out.size(), '0');
    }
    return out;
}

} // Anonymous namespace

std::vector<Entry> ParseIndex(std::string_view text) {
    std::vector<Entry> out;
    std::istringstream lines{std::string{text}};
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream fields{line};
        std::string tid, name, version, game_version, ids;
        if (!(fields >> tid >> name >> version >> game_version >> ids) || tid.size() != 16 ||
            !IsHex(tid)) {
            continue;
        }
        Entry e;
        if (std::from_chars(tid.data(), tid.data() + tid.size(), e.title_id, 16).ec != std::errc{}) {
            continue;
        }
        e.name = std::move(name);
        e.version = std::move(version);
        e.game_version = std::move(game_version);
        std::istringstream list{ids};
        std::string id;
        while (std::getline(list, id, ',')) {
            if (IsHex(id) && id.size() <= 64) {
                e.build_ids.push_back(Upper(id));
            }
        }
        if (!e.build_ids.empty()) {
            out.push_back(std::move(e));
        }
    }
    return out;
}

const Entry* Find(const std::vector<Entry>& index, u64 title_id) {
    const auto it = std::find_if(index.begin(), index.end(),
                                 [title_id](const Entry& e) { return e.title_id == title_id; });
    return it == index.end() ? nullptr : &*it;
}

bool AcceptsBuildId(const Entry& entry, std::string_view build_id_hex) {
    if (!IsHex(build_id_hex) || build_id_hex.size() > 64) {
        return false;
    }
    const std::string want = Padded(build_id_hex);
    return std::any_of(entry.build_ids.begin(), entry.build_ids.end(),
                       [&want](const std::string& id) { return Padded(id) == want; });
}

Decision Choose(const Inputs& in) {
    if (in.entry == nullptr) {
        return {Choice::NotListed, "none for this game"};
    }
    const std::string what = fmt::format("{} {} (game {})", in.entry->name, in.entry->version,
                                         in.entry->game_version);
    if (in.disabled) {
        return {Choice::Disabled, fmt::format("{} not loaded: switched off in the add-ons", what)};
    }
    if (!AcceptsBuildId(*in.entry, in.main_build_id)) {
        return {Choice::UnknownBuild,
                fmt::format("{} not loaded: main build {} is not a supported one", what,
                            in.main_build_id.empty() ? "unknown" : in.main_build_id)};
    }
    if (in.game_has_slot) {
        return {Choice::SlotTaken,
                fmt::format("{} not loaded: the game already has {}", what, SlotName)};
    }
    if (!in.user_mod_with_slot.empty()) {
        return {Choice::UserModWins, fmt::format("{} not loaded: the mod \"{}\" brings its own {}",
                                                 what, in.user_mod_with_slot, SlotName)};
    }
    if (!in.module_readable) {
        return {Choice::Missing, fmt::format("{} not loaded: its {} could not be read", what,
                                             SlotName)};
    }
    return {Choice::Load, fmt::format("{} loaded as {}", what, SlotName)};
}

fs::path DefaultDir() {
#ifdef __linux__
    std::array<char, 4096> exe{};
    const ssize_t n = readlink("/proc/self/exe", exe.data(), exe.size() - 1);
    if (n > 0) {
        const fs::path dir =
            fs::path(std::string(exe.data(), static_cast<std::size_t>(n))).parent_path();
        std::error_code ec;
        for (const fs::path& p :
             {dir / ".." / "share" / "JiNX" / "companion-modules", dir / "companion-modules"}) {
            if (fs::is_directory(p, ec)) {
                return p.lexically_normal();
            }
        }
    }
#endif
    return {};
}

const std::vector<Entry>& InstalledIndex() {
    static const std::vector<Entry> index = [] {
        const fs::path dir = DefaultDir();
        if (dir.empty()) {
            return std::vector<Entry>{};
        }
        std::ifstream file{dir / "index.txt", std::ios::binary};
        std::ostringstream text;
        text << file.rdbuf();
        return ParseIndex(text.str());
    }();
    return index;
}

} // namespace FileSys::CompanionModules
