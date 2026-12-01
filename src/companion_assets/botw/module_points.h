// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The BotW companion module's points table, built from the player's own RomFS when the module
// says hello: the travel points (shrines Dungeon000..119, towers Tower01..15) with their flags and
// warp destination, and every other drawn marker's found flag. The module gets it as rows (see
// src/companion_modules/botw/logic.hpp, "the points table"); nothing of it is built into the module.

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "companion_assets/source.h"

namespace CompanionAssets::Botw {

struct ModulePoint {
    std::string id;
    int kind = 0; ///< 0 shrine, 1 tower
    std::string unlock_flag;
    std::optional<std::string> clear_flag;
    std::string warp_map;
    std::string warp_pos;
    std::optional<std::string> found_flag;
};

struct ModuleExtra {
    std::string id;
    std::string found_flag;
};

struct ModulePoints {
    std::vector<ModulePoint> points; ///< shrines then towers, each by id
    std::vector<ModuleExtra> extra;  ///< in the markers' order
    std::string from;                ///< where Static.smubin was read
};

/// Reads Map/MainField/Static.smubin (loose, or in Pack/Bootup.pack or Pack/TitleBG.pack) and builds
/// the table. Throws FormatError with the reason when the file is missing or not as expected
/// (not 120 shrines + 15 towers, a travel point without its warp destination, a found flag that
/// does not follow the name rule, a character the module does not take).
ModulePoints BuildModulePoints(Source& source);

/// The rows of the module's "points.table" message.
std::string EncodeModulePoints(const ModulePoints& table);

} // namespace CompanionAssets::Botw
