// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "steam_shortcuts/types.h"

// JiNX's own art for its "JiNX" app shortcut: five PNGs shipped with JiNX (dist/app-art/,
// installed at <exe>/../share/JiNX/app-art/). Each sync copies them to JiNX's art folder, a path
// that stays put between starts (the AppImage's own folder changes every start), and sets them
// on the app shortcut the way a game's art is set (PlanSync, ActionKind::SetAppArt).

namespace Jinx::SteamShortcuts {

/// The shipped app art folder; empty when JiNX was installed without it.
std::filesystem::path DefaultAppArtDir();

/// Hash of the shipped files' bytes; nullopt when one of the five is missing.
std::optional<std::string> AppArtHash(const std::filesystem::path& shipped_dir);

/// Copies the shipped files to <out_dir>/app-{grid,wide,hero,logo,icon}.png (only those that
/// differ) and returns them as an ArtSet. nullopt (and *error) when one cannot be copied.
std::optional<ArtSet> CopyAppArt(const std::filesystem::path& shipped_dir,
                                 const std::filesystem::path& out_dir,
                                 std::string* error = nullptr);

} // namespace Jinx::SteamShortcuts
