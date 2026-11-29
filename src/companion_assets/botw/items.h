// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// What the BotW parts icons, items and recipes share: the inventory's items (the icons in
// UI/StockItem) and their display names (botw/items.py display_names).

#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "companion_assets/formats.h"
#include "companion_assets/game_files.h"

namespace CompanionAssets::Botw {

inline constexpr std::string_view StockDir = "UI/StockItem";
inline constexpr std::string_view IconExt = ".sbitemico";
inline constexpr std::string_view MessagesFile = "Message/Msg_USen.product.ssarc";
inline constexpr std::string_view ActorInfoFile = "Actor/ActorInfo.product.sbyml";

using NameMap = std::map<std::string, std::string, std::less<>>;

/// UI/StockItem/<name>.sbitemico: the names, sorted.
std::vector<std::string> StockItems(GameFiles& files);
/// The RomFS paths of those files (what a part that lists them reads).
std::vector<std::string> StockFiles(GameFiles& files);
/// "<ItemName>.NN" (an icon per dye color) -> "<ItemName>".
std::string WithoutDye(std::string_view name);

struct DisplayNames {
    NameMap names;          // internal name -> display name, for the items with an icon
    std::size_t files = 0;  // ActorType/*.msbt files read
    std::size_t stock = 0;  // stock items (dye colors folded)
};
/// items.display_names: the "<ItemName>_Name" labels of ActorType/*.msbt in msgs.
DisplayNames ReadDisplayNames(GameFiles& files, const Sarc& msgs);

/// Sorts names by (display name lowercased, name), stable (the Python's sort key).
void SortByDisplay(std::vector<std::string>& names, const NameMap& display);

/// recipes.check: problems of out/recipes.json; kinds are the effect kinds an ingredient may have.
std::vector<std::string> CheckRecipes(const std::filesystem::path& out,
                                      const std::set<std::string, std::less<>>& kinds);

/// The plain RomFS file a member is read from: itself when it is there, else its pack.
std::string HolderOf(GameFiles& files, std::string_view rel);

} // namespace CompanionAssets::Botw
