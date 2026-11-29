// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cctype>

#include "steam_shortcuts/json.h"
#include "steam_shortcuts/list_games.h"

namespace Jinx::SteamShortcuts {

std::optional<GameList> ParseListGames(std::string_view text) {
    const auto doc = Json::Parse(text);
    if (!doc || !doc->IsArray()) {
        return std::nullopt;
    }
    GameList out;
    for (const auto& item : doc->array) {
        if (!item.IsObject()) {
            continue;
        }
        Game g;
        g.title_id = item.StringOr("title_id", item.StringOr("id"));
        for (auto& c : g.title_id) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        g.title = item.StringOr("title");
        g.file = item.StringOr("file");
        g.icon_png = item.StringOr("icon");     // null when the game has no icon
        g.version = item.StringOr("version");   // null when unknown
        if (g.title_id.empty() || g.file.empty()) {
            continue;
        }
        if (out.exe.empty()) {
            if (const auto* launch = item.Find("launch"); launch != nullptr) {
                out.exe = launch->StringOr("exe");
            }
        }
        out.games.push_back(std::move(g));
    }
    return out;
}

std::vector<std::string> LaunchArgs(const Game& game) {
    // --program-id first: the game's own Freedreno variables apply before its file is read.
    return {"--program-id", game.title_id, "-f", "-g", game.file};
}

} // namespace Jinx::SteamShortcuts
