// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Breath of the Wild 1.9.0: the game profile (schema botw/1), jinx_companion_assets/botw.

#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "companion_assets/builder.h"
#include "companion_assets/pyramid.h"

namespace CompanionAssets::Botw {

inline constexpr std::string_view Schema = "botw/1";
inline constexpr std::string_view TitleId = "01007EF00011E000";

/// The game's map: 12 x 10 cells of 1000 units, columns Z, A..K, rows 0..9.
MapGrid Grid();

/// "H-4" -> {column 8, row 4}.
std::optional<CellId> ParseCell(std::string_view name);

/// A source of the map cells' pictures (tiles.SOURCES): prefix, pixels per cell, halvings.
struct SourceChoice {
    std::string prefix;
    int px;
    int halvings;
};
/// The pictures a pyramid level is sampled from (tiles.pick_source).
SourceChoice PickSource(int level);
/// UI/MapTex/MainField/<prefix><col>-<row><suffix>.sbmaptex
std::string CellPath(const std::string& prefix, int c, int r, const std::string& suffix);
/// The plain/hidden map pyramid's meta.json (tiles.build).
Json TilesMeta(int max_zoom);

std::unique_ptr<Part> MakeTilesPart(const Json& options);
std::unique_ptr<Part> MakeRevealPart(const Json& options);
std::unique_ptr<Part> MakeIconsPart(const Json& options);
std::unique_ptr<Part> MakePointsPart(const Json& options);
std::unique_ptr<Part> MakeItemsPart(const Json& options);
std::unique_ptr<Part> MakeThemePart(const Json& options);
std::unique_ptr<Part> MakeRecipesPart(const Json& options);

/// The profile: tiles, icons, points, items, recipes and reveal (in the Python's order).
const Profile& GetProfile();

/// tiles.check: problems of a pyramid folder.
std::vector<std::string> CheckPyramid(const std::filesystem::path& out, const std::string& name);

} // namespace CompanionAssets::Botw
