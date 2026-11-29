// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "common/uuid.h"

// Launch context: which Steam account started this process. Reads only what Steam leaves on the
// machine (the launch environment and config/loginusers.vdf); no network, no Steam API, no
// distro-specific paths.
namespace Common::Steam {

/// One account entry of config/loginusers.vdf.
struct LoginUser {
    u64 steam_id{};
    std::string account_name;
    std::string persona_name;
    bool most_recent{};
    u64 timestamp{};
};

/// The account that launched the process.
struct LaunchAccount {
    std::string source; ///< Name of the environment variable that matched (never its value).
    u64 steam_id{};
    std::string persona_name;
    std::filesystem::path steam_root; ///< Steam install the account was found in.

    /// config/avatarcache/<steamid64>.png of that install (may not exist).
    std::filesystem::path AvatarPath() const;
};

/// Environment lookup, replaceable for tests. Returns nullopt for an unset variable.
using EnvGetter = std::function<std::optional<std::string>(const char* name)>;

/// Reads the real process environment.
std::optional<std::string> ProcessEnv(const char* name);

/// Environment variables Steam sets for a launched game that carry the account name, in the
/// order they are tried.
inline constexpr const char* AccountNameVars[] = {"SteamAppUser", "SteamUser"};

/// Parses the text of loginusers.vdf (Valve KeyValues). Malformed input yields what could be
/// read before the error; entries without a numeric steamid64 are skipped.
std::vector<LoginUser> ParseLoginUsersVdf(std::string_view text);

/// Steam installs to look in, in order, without duplicates: $STEAM_COMPAT_CLIENT_INSTALL_PATH,
/// $HOME/.local/share/Steam, $HOME/.steam/steam. Only directories that exist are returned.
std::vector<std::filesystem::path> SteamRoots(const EnvGetter& env);

/// Finds the account that launched this process: the first account name variable that is set,
/// mapped to its steamid64 through loginusers.vdf. nullopt when no variable is set or the name
/// is not in any loginusers.vdf. `why` (optional) receives a short reason without account data.
std::optional<LaunchAccount> ResolveLaunchAccount(const EnvGetter& env,
                                                  std::string* why = nullptr);

/// Stable profile UUID for an account: UUIDv5 (RFC 4122, SHA-1) of the steamid64 as a decimal
/// string under the fixed JiNX namespace. The same account maps to the same UUID everywhere.
Common::UUID ProfileUuidForSteamId(u64 steam_id);

/// RFC 4122 version 5 UUID bytes for `name` under `name_space` (both in network byte order).
std::array<u8, 16> UuidV5(const std::array<u8, 16>& name_space, std::string_view name);

/// Cuts a UTF-8 string to at most `max_bytes` bytes without splitting a code point.
std::string TruncateUtf8(std::string_view text, std::size_t max_bytes);

} // namespace Common::Steam
