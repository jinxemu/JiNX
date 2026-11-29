// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "steam_shortcuts/types.h"

namespace Jinx::SteamShortcuts {

/// CRC-32 (IEEE 802.3, the zlib one).
uint32_t Crc32(std::string_view data);

/// The appid Steam gives a shortcut it reads from shortcuts.vdf without one:
/// crc32("\"<exe>\"" + name) | 0x80000000. `exe` is the plain path, without quotes.
/// Live AddShortcut returns its own appid; keep the one Steam reports.
uint32_t ShortcutAppId(std::string_view exe, std::string_view name);

/// The 64-bit game id a shortcut is started and (in old Big Picture) gridded by:
/// (appid << 32) | 0x02000000.
uint64_t ShortcutGameId(uint32_t appid);

/// Signed form of an appid, as shortcuts.vdf and some Steam APIs show it (negative for
/// shortcuts).
int32_t SignedAppId(uint32_t appid);

/// File name of an art slot in userdata/<account>/config/grid/: "<appid>p.png" (portrait),
/// "<appid>.png" (wide), "<appid>_hero.png", "<appid>_logo.png", "<appid>_icon.png".
std::string GridFileName(uint32_t appid, ArtKind kind, std::string_view ext = "png");

} // namespace Jinx::SteamShortcuts
