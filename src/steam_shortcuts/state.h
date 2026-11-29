// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>

#include "steam_shortcuts/steam_paths.h"
#include "steam_shortcuts/types.h"

namespace Jinx::SteamShortcuts {

/// What JiNX remembers about one game's shortcut in one Steam account.
struct ShortcutRecord {
    uint32_t appid{};
    bool ours = true;         ///< created or taken over by JiNX: the only ones it changes
    bool taken_over = false;  ///< was a hand-made shortcut before (D7)
    std::string name;         ///< the name JiNX last gave it
    std::string art_hash;     ///< hash of the art JiNX last set; empty when none
    /// Slot ("grid", "wide", "hero", "logo", "icon") -> FileHash of the image JiNX last set
    /// there. A slot whose file in Steam's grid folder is not that one holds the user's art.
    std::map<std::string, std::string> art_files{};
};

/// Per Steam account: title ID -> its shortcut.
struct AccountState {
    uint32_t account_id{};
    std::map<std::string, ShortcutRecord> games;
    /// Shortcuts JiNX removed that may still be in the Nintendo Switch collection; kept until
    /// a sync has taken them out.
    std::set<uint32_t> collection_drop{};
    /// The "JiNX" app shortcut's art: what JiNX last set on it (appid, art_hash, art_files);
    /// nullopt until it set some.
    std::optional<ShortcutRecord> app{};

    /// Title ID whose record has `appid`, nullptr when none.
    const std::string* TitleOf(uint32_t appid) const;
};

/// $XDG_DATA_HOME/JiNX/steam-shortcuts (default ~/.local/share/JiNX/steam-shortcuts).
std::filesystem::path StateDir(const EnvGetter& env);

/// <dir>/<account_id>.json
std::filesystem::path StateFile(const std::filesystem::path& dir, uint32_t account_id);

/// Reads an account's state; an empty state when the file is missing. nullopt when the file
/// exists but cannot be read or parsed (the caller should then not sync, so nothing is lost).
std::optional<AccountState> LoadState(const std::filesystem::path& file, uint32_t account_id);

/// Writes an account's state atomically.
bool SaveState(const std::filesystem::path& file, const AccountState& state);

/// An exclusive lock on one account's state ("<state file>.lock", flock), held for a whole
/// sync so two JiNX processes cannot both add the same game. Released when destroyed.
class StateLock {
public:
    /// Waits up to `wait_ms` for the lock; IsHeld() says whether it was taken.
    StateLock(const std::filesystem::path& state_file, int wait_ms);
    ~StateLock();
    StateLock(const StateLock&) = delete;
    StateLock& operator=(const StateLock&) = delete;
    bool IsHeld() const {
        return fd >= 0;
    }

private:
    int fd = -1;
};

/// FNV-1a 64 of a file's bytes, as 16 hex digits; nullopt when it cannot be read.
std::optional<std::string> FileHash(const std::filesystem::path& file);

/// JSON text of a state, and back (for tests and the files above).
std::string StateToJson(const AccountState& state);
std::optional<AccountState> StateFromJson(std::string_view text, uint32_t account_id);

} // namespace Jinx::SteamShortcuts
