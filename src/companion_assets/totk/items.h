// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// What the TotK parts items, icons and recipes share (totk/items.py): the pouch table, the item
// icons and the display names.

#pragma once

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "companion_assets/formats.h"
#include "companion_assets/game_files.h"

namespace CompanionAssets::Totk {

inline constexpr std::string_view IconDir = "UI/Tex/Icon";
inline constexpr std::string_view IconExt = ".bntx.zs"; // the stored name
inline constexpr std::string_view PouchFile = "RSDB/PouchActorInfo.Product.143.rstbl.byml";
inline constexpr std::string_view PouchMessages = "ActorMsg/PouchContent.msbt";
inline constexpr std::string_view CookMessages = "StaticMsg/CookEffect.msbt";

/// PouchActorInfo CureEffectType -> the totk/1 effect kind (recipes.EFFECT_KINDS), in order.
inline constexpr std::pair<std::string_view, std::string_view> EffectKinds[] = {
    {"AttackUp", "attack_up"},
    {"DefenseUp", "defense_up"},
    {"ResistCold", "cold_resist"},
    {"ResistHot", "heat_resist"},
    {"ResistElectric", "shock_resist"},
    {"ResistBurn", "fire_resist"},
    {"AllSpeed", "speed"},
    {"QuietnessUp", "stealth"},
    {"StaminaRecover", "stamina"},
    {"ExStaminaMaxUp", "extra_stamina"},
    {"LifeMaxUp", "extra_hearts"},
    {"LifeRepair", "life_repair"},
    {"LightEmission", "glow"},
    {"NotSlippy", "grip"},
    {"SwimSpeedUp", "swim_speed"},
    {"MiasmaGuard", "gloom_guard"},
    {"AttackUpHot", "attack_up_hot"},
    {"AttackUpCold", "attack_up_cold"},
    {"AttackUpThunderstorm", "attack_up_thunderstorm"},
};

using NameMap = std::map<std::string, std::string, std::less<>>;

/// The icons of UI/Tex/Icon (<ItemName>.bntx.zs), names sorted.
std::vector<std::string> IconNames(GameFiles& files);

struct ItemNames {
    NameMap names;                                 // actor -> "<ItemName>_Name" text, stripped
    NameMap bases;                                 // actor -> "<ItemName>_BaseName" text
    std::map<std::string, Json, std::less<>> rows; // PouchActorInfo rows by __RowId
    std::set<std::string, std::less<>> icons;
    NameMap labels;                                // all of PouchContent.msbt
};
/// items.display_names
ItemNames ReadItemNames(GameFiles& files);

/// The files ReadItemNames reads (stored names), the listed icons included.
std::vector<std::string> ItemNameFiles(GameFiles& files);

} // namespace CompanionAssets::Totk
