// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "common/steam_input.h"

namespace Common::Steam {

bool VirtualPadIsDeckController() {
    const char* const info_path = std::getenv("SteamVirtualGamepadInfo");
    if (info_path == nullptr || *info_path == '\0') {
        return false;
    }
    std::ifstream info{info_path};
    std::string line;
    bool vendor = false;
    while (std::getline(info, line)) {
        if (line == "VID=0x28de") {
            vendor = true;
        } else if (line.rfind("PID=", 0) == 0) {
            return vendor && line == "PID=0x1205";
        }
    }
    return false;
}

std::optional<bool> NintendoButtonLayout() {
    namespace fs = std::filesystem;
    const char* const info_path = std::getenv("SteamVirtualGamepadInfo");
    if (info_path == nullptr || *info_path == '\0') {
        return std::nullopt;
    }
    std::ifstream info{info_path};
    std::string line;
    std::uint64_t handle = 0;
    while (std::getline(info, line)) {
        if (line.rfind("handle=", 0) == 0) {
            handle = std::strtoull(line.c_str() + 7, nullptr, 0);
            break;
        }
    }
    if (handle == 0) {
        return std::nullopt;
    }
    char name[64];
    std::snprintf(name, sizeof(name), "preferences_%012llX.vdf",
                  static_cast<unsigned long long>(handle & 0xffffffffffffULL));

    // One folder per Steam account: the newest file is the account that is signed in
    const fs::path configs = fs::path{info_path}.parent_path().parent_path() / "steamapps" /
                             "common" / "Steam Controller Configs";
    std::error_code ec;
    fs::path newest;
    fs::file_time_type newest_time{};
    for (const auto& account : fs::directory_iterator{configs, ec}) {
        const fs::path file = account.path() / "config" / name;
        const auto time = fs::last_write_time(file, ec);
        if (!ec && (newest.empty() || time > newest_time)) {
            newest = file;
            newest_time = time;
        }
    }
    if (newest.empty()) {
        return std::nullopt;
    }
    std::ifstream preferences{newest};
    while (std::getline(preferences, line)) {
        if (line.find("\"reverse_button_diamond_layout_v2\"") != std::string::npos) {
            return line.find("\"1\"") != std::string::npos;
        }
    }
    return std::nullopt;
}

} // namespace Common::Steam
