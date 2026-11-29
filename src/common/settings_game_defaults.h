// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace Settings {

/**
 * Applies JiNX's built-in settings for one game. Call it after the game's own config is loaded:
 * a setting the user set for that game wins, every other one the table names takes the table
 * value. The values are never written to the game's config file, so a later JiNX can change them.
 *
 * Each entry is a stopgap for an open bug; it goes away when the bug is fixed in JiNX itself.
 *
 * @returns how many settings the table changed.
 */
int ApplyGameDefaults(u64 title_id);

/**
 * The built-in value of one setting for one game, read only, for front ends that show what a game
 * will get. The value is in the setting's own string form (what the config file holds: numbers for
 * enums, "true" / "false" for switches).
 *
 * @returns nothing when the table has no entry for this game and key.
 */
std::optional<std::string_view> GameDefault(u64 title_id, std::string_view key);

/// The keys the table sets for one game, in table order; empty for a game it does not list.
std::vector<std::string_view> GameDefaultKeys(u64 title_id);

/// Every game the table lists (for checks of the table itself).
std::vector<u64> GamesWithDefaults();

} // namespace Settings
