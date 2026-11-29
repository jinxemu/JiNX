// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The games the builder knows: Breath of the Wild (botw/1), Tears of the Kingdom (totk/1) and
// Mario Kart 8 Deluxe (mk8dx/1).

#pragma once

#include <string_view>
#include <vector>

#include "companion_assets/builder.h"

namespace CompanionAssets {

/// Every profile, in a fixed order (botw, totk, mk8dx).
const std::vector<const Profile*>& Profiles();
/// The profile of a schema ("totk/1"), a game name ("totk") or a base title id; nullptr when
/// none has it.
const Profile* ProfileForSchema(std::string_view schema);
const Profile* ProfileForGame(std::string_view game);
const Profile* ProfileForTitle(std::string_view title_id);
/// The profile whose root marker a RomFS has (TotK: Pack/ZsDic.pack.zs, BotW: Pack/Bootup.pack,
/// MK8DX: Common/Mush/Course.bin);
/// nullptr when none.
const Profile* ProfileForRomFS(Source& source);
/// "botw/1, totk/1, mk8dx/1"
std::string SchemaList();

} // namespace CompanionAssets
