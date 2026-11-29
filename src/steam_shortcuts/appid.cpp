// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>

#include "steam_shortcuts/appid.h"

namespace Jinx::SteamShortcuts {

namespace {

constexpr std::array<uint32_t, 256> MakeCrcTable() {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        table[i] = c;
    }
    return table;
}

constexpr auto CrcTable = MakeCrcTable();

} // namespace

uint32_t Crc32(std::string_view data) {
    uint32_t c = 0xFFFFFFFFu;
    for (const char ch : data) {
        c = CrcTable[(c ^ static_cast<uint8_t>(ch)) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t ShortcutAppId(std::string_view exe, std::string_view name) {
    std::string key;
    key.reserve(exe.size() + name.size() + 2);
    key.push_back('"');
    key.append(exe);
    key.push_back('"');
    key.append(name);
    return Crc32(key) | 0x80000000u;
}

uint64_t ShortcutGameId(uint32_t appid) {
    return (static_cast<uint64_t>(appid) << 32) | 0x02000000u;
}

int32_t SignedAppId(uint32_t appid) {
    return static_cast<int32_t>(appid);
}

std::string GridFileName(uint32_t appid, ArtKind kind, std::string_view ext) {
    std::string name = std::to_string(appid);
    switch (kind) {
    case ArtKind::Grid:
        name += "p";
        break;
    case ArtKind::Wide:
        break;
    case ArtKind::Hero:
        name += "_hero";
        break;
    case ArtKind::Logo:
        name += "_logo";
        break;
    case ArtKind::Icon:
        name += "_icon";
        break;
    }
    name.push_back('.');
    name.append(ext);
    return name;
}

} // namespace Jinx::SteamShortcuts
