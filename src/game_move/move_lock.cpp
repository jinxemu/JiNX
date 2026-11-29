// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include "game_move/game_move.h"
#include "game_move/internal.h"

namespace Jinx::GameMove {

fs::path DefaultMoveDir() {
    fs::path base;
    if (const char* data = std::getenv("XDG_DATA_HOME"); data != nullptr && data[0] == '/') {
        base = data;
    } else if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
        base = fs::path{home} / ".local" / "share";
    } else {
        return {};
    }
    return base / "JiNX" / "game-move";
}

MoveFlock::MoveFlock(fs::path file_) : file{std::move(file_)} {}

MoveFlock::~MoveFlock() {
    Unlock();
}

bool MoveFlock::TryLock() {
    if (fd >= 0) {
        return true;
    }
    if (file.empty()) {
        return false;
    }
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    fd = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        fd = -1;
        return false;
    }
    return true;
}

void MoveFlock::Unlock() {
    if (fd >= 0) {
        ::flock(fd, LOCK_UN);
        ::close(fd);
        fd = -1;
    }
}

bool MoveFlockHeld(const fs::path& lock_file) {
    const int fd = ::open(lock_file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false; // never made: no move ever ran
    }
    const bool held = ::flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    ::close(fd); // also drops the test lock
    return held;
}

fs::path DefaultLockPath() {
    fs::path dir;
    if (const char* run = std::getenv("XDG_RUNTIME_DIR"); run != nullptr && run[0] != '\0') {
        dir = run;
    } else {
        const char* tmp = std::getenv("TMPDIR");
        dir = fs::path{tmp != nullptr && tmp[0] != '\0' ? tmp : "/tmp"} /
              ("run-" + std::to_string(::getuid()));
    }
    return dir / "JiNX" / "move.lock";
}

bool WriteLockInfo(const fs::path& info, const MoveLock& lock) {
    std::error_code ec;
    fs::create_directories(info.parent_path(), ec);
    std::string text = "title " + lock.title_id + "\n";
    for (const auto& p : lock.paths) {
        const std::string s = p.string();
        if (s.find('\n') == std::string::npos) {
            text += "path " + s + "\n";
        }
    }
    // Written aside, then renamed: a reader never sees half of it
    const fs::path part = info.parent_path() / (info.filename().string() + ".part");
    {
        std::ofstream out{part, std::ios::binary | std::ios::trunc};
        out << text;
        if (!out.flush()) {
            fs::remove(part, ec);
            return false;
        }
    }
    fs::rename(part, info, ec);
    return !ec;
}

std::optional<MoveLock> ReadLock(const fs::path& info, const fs::path& lock_file) {
    // The info file says which game; only a held move lock says that a move runs
    if (!MoveFlockHeld(lock_file)) {
        return std::nullopt;
    }
    MoveLock out;
    std::ifstream in{info};
    std::string line;
    while (in && std::getline(in, line)) {
        const auto space = line.find(' ');
        if (space == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, space);
        const std::string value = line.substr(space + 1);
        if (key == "title") {
            out.title_id = value;
        } else if (key == "path" && !value.empty()) {
            out.paths.emplace_back(value);
        }
    }
    return out;
}

void RemoveLockInfo(const fs::path& info) {
    ::unlink(info.c_str());
}

bool LockBlocks(const MoveLock& lock, std::string_view title_id, const fs::path& file) {
    const auto a = ParseTitleId(lock.title_id);
    const auto b = ParseTitleId(title_id);
    if (a && b && BaseTitleId(*a) == BaseTitleId(*b)) {
        return true;
    }
    if (file.empty()) {
        return false;
    }
    for (const auto& p : lock.paths) {
        if (SameOrInside(file, p)) {
            return true;
        }
    }
    return false;
}

} // namespace Jinx::GameMove
