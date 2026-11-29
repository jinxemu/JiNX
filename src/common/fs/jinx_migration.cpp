// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

#include "common/fs/jinx_migration.h"

namespace Common::FS::JinxMigration {

namespace fs = std::filesystem;

namespace {

// Names inside the folders before the rename to JiNX, and after.
// QSettings in IniFormat names the file <application>.ini: edinx-touch.ini before, JiNX.ini now.
constexpr const char* OldConf = "edinx-touch.ini";
constexpr const char* NewConf = "JiNX.ini";
constexpr const char* OldLog = "edinx-touch.txt";
constexpr const char* NewLog = "JiNX-ui.txt";
constexpr const char* StateFolder = "steam-shortcuts";

bool Exists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

std::uintmax_t TreeSize(const fs::path& root) {
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(root, ec))) {
        return fs::is_regular_file(fs::symlink_status(root, ec)) ? fs::file_size(root, ec) : 0;
    }
    std::uintmax_t total = 0;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code entry_ec;
        if (it->is_regular_file(entry_ec) && !it->is_symlink(entry_ec)) {
            total += it->file_size(entry_ec);
        }
    }
    return total;
}

bool Fail(std::string& error, const std::string& what, const fs::path& path,
          const std::error_code& ec) {
    error = what + " " + path.string() + ": " + ec.message();
    return false;
}

// One entry, moved by copying and then removing the source (a folder: its entries first).
bool MoveEntry(const fs::path& from, const fs::path& to, std::string& error) {
    std::error_code ec;
    const auto status = fs::symlink_status(from, ec);
    if (ec) {
        return Fail(error, "cannot read", from, ec);
    }
    if (fs::is_symlink(status)) {
        const fs::path target = fs::read_symlink(from, ec);
        if (ec) {
            return Fail(error, "cannot read the link", from, ec);
        }
        fs::remove(to, ec); // a link a stopped move made already
        fs::create_symlink(target, to, ec);
        if (ec) {
            return Fail(error, "cannot make the link", to, ec);
        }
        fs::remove(from, ec);
        return !ec || Fail(error, "cannot remove", from, ec);
    }
    if (fs::is_directory(status)) {
        fs::create_directories(to, ec);
        if (ec) {
            return Fail(error, "cannot make", to, ec);
        }
        fs::permissions(to, status.permissions(), ec);
        std::vector<fs::path> entries;
        for (auto it = fs::directory_iterator(from, ec); !ec && it != fs::directory_iterator();
             it.increment(ec)) {
            entries.push_back(it->path());
        }
        if (ec) {
            return Fail(error, "cannot list", from, ec);
        }
        for (const auto& entry : entries) {
            if (!MoveEntry(entry, to / entry.filename(), error)) {
                return false;
            }
        }
        fs::remove(from, ec);
        return !ec || Fail(error, "cannot remove", from, ec);
    }
    // The source is still there, so it is complete; a copy a stopped move left is replaced
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        return Fail(error, "cannot copy", from, ec);
    }
    fs::remove(from, ec);
    return !ec || Fail(error, "cannot remove", from, ec);
}

fs::path MovingName(const fs::path& to) {
    fs::path moving = to;
    moving += ".moving";
    return moving;
}

// Moves `from` to `to` when `from` is there and `to` is not; one log line either way.
void MoveIfFree(const fs::path& from, const fs::path& to, std::vector<std::string>& log) {
    if (!Exists(from)) {
        return;
    }
    if (Exists(to)) {
        log.push_back("JiNX: " + to.string() + " exists already; " + from.string() +
                      " is left as it is");
        return;
    }
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    std::string error;
    if (MovePath(from, to, error)) {
        log.push_back("JiNX: moved " + from.string() + " to " + to.string());
    } else {
        log.push_back("JiNX: could not move " + from.string() + " to " + to.string() + ": " + error);
    }
}

// <base>/edinx -> <base>/JiNX, going on with a file-by-file move that was stopped half way.
void MoveBase(const fs::path& base, std::vector<std::string>& log) {
    const fs::path from = base / OldDirName;
    const fs::path to = base / NewDirName;
    const fs::path moving = MovingName(to);
    if (Exists(moving) && !Exists(to)) {
        std::string error;
        std::error_code ec;
        if (Exists(from) && !MoveByFiles(from, moving, error)) {
            log.push_back("JiNX: could not finish moving " + from.string() + " to " +
                          to.string() + ": " + error);
            return;
        }
        fs::rename(moving, to, ec);
        log.push_back(ec ? "JiNX: could not rename " + moving.string() + ": " + ec.message()
                         : "JiNX: finished moving " + from.string() + " to " + to.string());
        return;
    }
    MoveIfFree(from, to, log);
}

// Absolute paths into the old folders, in the settings files of the new config folder: a
// setting that still named the old folder would make it again.
void RewritePaths(const fs::path& config, const std::vector<std::pair<std::string, std::string>>& swaps,
                  std::vector<std::string>& log) {
    std::error_code ec;
    if (!fs::is_directory(config, ec)) {
        return;
    }
    for (auto it = fs::recursive_directory_iterator(config, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const fs::path& path = it->path();
        std::error_code entry_ec;
        if (!it->is_regular_file(entry_ec) || it->is_symlink(entry_ec) ||
            (path.extension() != ".ini" && path.extension() != ".conf")) {
            continue;
        }
        std::string text;
        {
            std::ifstream in(path, std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (!in.good() && !in.eof()) {
                continue;
            }
        }
        std::string out = text;
        for (const auto& [old_prefix, new_prefix] : swaps) {
            for (std::size_t at = 0; (at = out.find(old_prefix, at)) != std::string::npos;) {
                // Only the folder itself or a path under it, not a longer name
                const std::size_t end = at + old_prefix.size();
                if (end < out.size() && out[end] != '/' && out[end] != '\n' && out[end] != '\r' &&
                    out[end] != '"') {
                    at = end;
                    continue;
                }
                out.replace(at, old_prefix.size(), new_prefix);
                at += new_prefix.size();
            }
        }
        if (out == text) {
            continue;
        }
        fs::path tmp = path;
        tmp += ".jinx-tmp";
        {
            std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
            file << out;
            if (!file.good()) {
                fs::remove(tmp, entry_ec);
                continue;
            }
        }
        fs::rename(tmp, path, entry_ec);
        if (entry_ec) {
            fs::remove(tmp, entry_ec);
            continue;
        }
        log.push_back("JiNX: " + path.string() + " now names the JiNX folders");
    }
}

} // Anonymous namespace

bool MoveByFiles(const fs::path& from, const fs::path& to, std::string& error) {
    return MoveEntry(from, to, error);
}

bool MovePath(const fs::path& from, const fs::path& to, std::string& error) {
    error.clear();
    if (Exists(to)) {
        error = to.string() + " exists already";
        return false;
    }
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) {
        return true;
    }
    if (ec != std::errc::cross_device_link && ec != std::errc::device_or_resource_busy) {
        return Fail(error, "cannot rename", from, ec);
    }
    // Another filesystem (or a mount point): file by file, through "<to>.moving"
    const fs::path moving = MovingName(to);
    std::error_code space_ec;
    const auto space = fs::space(to.parent_path(), space_ec);
    if (!Exists(moving) && !space_ec && space.available < TreeSize(from) + (64ULL << 20)) {
        error = "not enough free space next to " + to.string();
        return false;
    }
    if (!MoveByFiles(from, moving, error)) {
        return false;
    }
    fs::rename(moving, to, ec);
    return !ec || Fail(error, "cannot rename", moving, ec);
}

std::vector<std::string> Run(const fs::path& data_home, const fs::path& config_home,
                             const fs::path& cache_home) {
    std::vector<std::string> log;
    for (const fs::path& base : {data_home, config_home, cache_home}) {
        if (!base.empty()) {
            MoveBase(base, log);
        }
    }
    const fs::path data = data_home / NewDirName;
    const fs::path config = config_home / NewDirName;
    const fs::path cache = cache_home / NewDirName;

    // The touch front end's preferences, also out of an old config folder that stayed
    MoveIfFree(config / OldConf, config / NewConf, log);
    MoveIfFree(config_home / OldDirName / OldConf, config / NewConf, log);
    // Its log, and the one before it
    MoveIfFree(data / "log" / OldLog, data / "log" / NewLog, log);
    MoveIfFree(data / "log" / (std::string{OldLog} + ".old"),
               data / "log" / (std::string{NewLog} + ".old"), log);
    // Qt's cache (QML disk cache) under the application name
    if (!cache_home.empty()) {
        MoveIfFree(cache / OldDirName, cache / NewDirName, log);
    }
    // The Steam shortcuts state when the data folder itself stayed
    MoveIfFree(data_home / OldDirName / StateFolder, data / StateFolder, log);

    if (!log.empty()) {
        std::vector<std::pair<std::string, std::string>> swaps;
        for (const fs::path& base : {data_home, config_home, cache_home}) {
            if (!base.empty() && !Exists(base / OldDirName)) {
                swaps.emplace_back((base / OldDirName).string(), (base / NewDirName).string());
            }
        }
        RewritePaths(config, swaps, log);
    }
    return log;
}

} // namespace Common::FS::JinxMigration
