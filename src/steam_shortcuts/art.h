// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Steam library art for one game, made on the device from the game's NACP icon and title: no
// network, no key. Qt-free (stb_truetype + the companion assets PNG code), so it builds and
// tests on its own (tests/CMakeLists.txt). Same input, same bytes.

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "steam_shortcuts/types.h"

namespace Jinx::SteamShortcuts {

inline constexpr const char* ArtCredit = "Made by JiNX from the game's own icon and title";

struct ArtOptions {
    /// Fonts tried in order for each character; empty means DefaultArtFonts().
    std::vector<std::filesystem::path> fonts;
};

/// The shipped font (<exe>/../share/JiNX/fonts/), then system Noto CJK fonts that exist, for
/// characters the shipped subset lacks.
std::vector<std::filesystem::path> DefaultArtFonts();

/// Hash of everything the images depend on (art version, title, icon bytes, fonts). Cheap: no
/// rendering. Equal to BuildArt's ArtSet::hash.
std::optional<std::string> ArtInputHash(const Game& game, const ArtOptions& options = {});

/// Writes <out_dir>/<title_id>-{grid,wide,hero,logo,icon}.png and <title_id>-art.hash. When the
/// stamp matches and all files exist, nothing is rendered again. nullopt (and *error) when no
/// font loads, the title ID is empty or a file cannot be written. A missing or broken icon
/// still gives a full set, drawn from the title alone.
std::optional<ArtSet> BuildArt(const Game& game, const std::filesystem::path& out_dir,
                               const ArtOptions& options = {}, std::string* error = nullptr);

} // namespace Jinx::SteamShortcuts
