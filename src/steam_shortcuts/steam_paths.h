// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Where Steam lives and which account is running. Reads only what Steam leaves on the machine
// (launch environment, loginusers.vdf, registry.vdf); no distro-specific paths.
namespace Jinx::SteamShortcuts {

/// Environment lookup, replaceable for tests. nullopt for an unset variable.
using EnvGetter = std::function<std::optional<std::string>(const char* name)>;

/// The real process environment.
std::optional<std::string> ProcessEnv(const char* name);

/// SteamID64 of an individual account = this base + the 32-bit account id.
inline constexpr uint64_t SteamId64Base = 76561197960265728ull;

/// The Steam account shortcuts are synced for.
struct SteamAccount {
    std::filesystem::path root; ///< Steam install (holds userdata/)
    uint32_t account_id{};      ///< userdata/<account_id>
    std::string source;         ///< how it was found: "SteamAppUser", "registry", "MostRecent"

    uint64_t SteamId64() const { return SteamId64Base + account_id; }
    /// userdata/<id>/config
    std::filesystem::path ConfigDir() const;
    /// userdata/<id>/config/shortcuts.vdf
    std::filesystem::path ShortcutsVdf() const;
    /// userdata/<id>/config/grid
    std::filesystem::path GridDir() const;
};

/// Steam installs that exist, in order, without duplicates (symlinks resolved):
/// $STEAM_COMPAT_CLIENT_INSTALL_PATH, ~/.steam/steam, ~/.steam/root, ~/.local/share/Steam,
/// then Flatpak Steam (~/.var/app/com.valvesoftware.Steam/.local/share/Steam and .../data/Steam).
std::vector<std::filesystem::path> SteamRoots(const EnvGetter& env);

/// registry.vdf files that may exist: ~/.steam/registry.vdf and the Flatpak one.
std::vector<std::filesystem::path> RegistryFiles(const EnvGetter& env);

/// Accounts that signed in on a Steam install: userdata/<id> with config/localconfig.vdf, id 0
/// skipped. Sorted.
std::vector<uint32_t> LocalAccounts(const std::filesystem::path& root);

/// The account that is running, in this order:
/// 1. the account name Steam puts in a launched game's environment (SteamAppUser, SteamUser),
///    looked up in config/loginusers.vdf;
/// 2. ActiveUser of a running Steam in registry.vdf (Registry/HKCU/Software/Valve/Steam/
///    ActiveProcess), when non-zero;
/// 3. the MostRecent account of loginusers.vdf.
/// The account's install is the first root that has userdata/<id>. `why` (optional) receives a
/// short reason on failure, without account data.
std::optional<SteamAccount> FindRunningAccount(const EnvGetter& env, std::string* why = nullptr);

/// The exe a shortcut starts: $APPIMAGE when set (the AppImage the user keeps), else
/// `running_binary`.
std::string StableExePath(const EnvGetter& env, const std::string& running_binary);

} // namespace Jinx::SteamShortcuts
