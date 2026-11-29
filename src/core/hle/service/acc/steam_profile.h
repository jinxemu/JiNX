// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "common/steam_account.h"
#include "common/uuid.h"

namespace Service::Account {

class ProfileManager;

// One Switch profile per Steam account. On every game launch the account that launched JiNX is
// looked up (Common::Steam), its profile is created or refreshed through the ProfileManager and
// selected as the current user. Profiles are never deleted or overwritten.

enum class SteamProfileResult {
    Created,   ///< New profile made for the account.
    Existing,  ///< Profile was already there and up to date.
    Updated,   ///< Name and/or avatar refreshed.
    SlotsFull, ///< All 8 user slots used; nothing created.
    Failed,    ///< The profile manager refused the profile.
};

const char* ToString(SteamProfileResult result);

struct SteamProfileOutcome {
    SteamProfileResult result{SteamProfileResult::Failed};
    Common::UUID uuid{};
};

/// Switch user name for a Steam persona name: cut to 32 bytes of UTF-8, "Player" when empty.
std::string SteamProfileName(std::string_view persona_name);

/// <NAND>/system/save/8000000000000010/su/avators/<uuid>.jpg, where the acc service reads it.
std::filesystem::path ProfileImagePath(const Common::UUID& uuid);

/// Decodes `source` (PNG or JPEG), scales it to 256x256 and writes it as JPEG to `destination`.
bool WriteProfileImage(const std::filesystem::path& source,
                       const std::filesystem::path& destination);

/// Makes sure the account's profile exists with the current name and avatar. `avatar_source`
/// may not exist (the default image is used then). Does not change the current user.
SteamProfileOutcome EnsureSteamProfile(ProfileManager& manager, u64 steam_id,
                                       std::string_view persona_name,
                                       const std::filesystem::path& avatar_source);

/// Makes `uuid` the current and last-opened user. False when the profile does not exist.
bool SelectProfile(ProfileManager& manager, const Common::UUID& uuid);

/// The launch hook: resolves the Steam account, ensures and selects its profile and logs one
/// line. Without a Steam account nothing changes and nullopt is returned.
std::optional<Common::UUID> ApplyLaunchAccount(
    ProfileManager& manager, const Common::Steam::EnvGetter& env = Common::Steam::ProcessEnv);

} // namespace Service::Account
