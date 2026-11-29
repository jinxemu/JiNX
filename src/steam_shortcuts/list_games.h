// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "steam_shortcuts/types.h"

namespace Jinx::SteamShortcuts {

/// What `JiNX --list-games --json` gives the module.
struct GameList {
    std::vector<Game> games;
    std::string exe; ///< launch.exe of the games ($APPIMAGE, else the JiNX binary)
};

/// Parses the output of `JiNX --list-games --json` (src/yuzu/list_games.cpp): an array of
/// objects with title_id, title, file, icon, version and launch {exe, args}. Entries without a
/// title ID or file are skipped; a title ID is upper-cased. nullopt when the text is not a JSON
/// array.
std::optional<GameList> ParseListGames(std::string_view json);

/// The arguments JiNX starts a game with, as in list-games' launch.args:
/// --program-id <TID> -f -g <file>.
std::vector<std::string> LaunchArgs(const Game& game);

} // namespace Jinx::SteamShortcuts
