// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "steam_shortcuts/plan.h"
#include "steam_shortcuts/steam_paths.h"
#include "steam_shortcuts/types.h"

// One whole sync of the running Steam account: read the state and Steam's shortcuts, plan,
// back up shortcuts.vdf before the first write, apply, save the state. The front end runs it on
// a worker thread; it never asks the user anything itself (see TakeOverChoice::Ask).
namespace Jinx::SteamShortcuts {

/// What to do with hand-made "JiNX – <game>" shortcuts (D7).
enum class TakeOverChoice {
    Ask, ///< not decided yet: leave them and their games alone, list them in the result
    Yes, ///< take them over (keep their appid, play time and links; rename to the title)
    No,  ///< leave them alone; their games get shortcuts of their own
};

struct SyncRequest {
    std::vector<Game> games;
    /// exe, start_dir, hidden, remove_missing; take_over and art_hash are set by RunSync.
    SyncOptions options;
    TakeOverChoice take_over = TakeOverChoice::Ask;
    /// Hash of a game's art without drawing it (art.h ArtInputHash); nullopt: no art for it.
    /// Unset: no art at all.
    std::function<std::optional<std::string>(const Game&)> art_hash;
    /// Draws a game's art (art.h BuildArt); called only for games whose art is set this time.
    std::function<std::optional<ArtSet>(const Game&)> build_art;
    /// Hash of JiNX's own art for its "JiNX" app shortcut (app_art.h AppArtHash); nullopt or
    /// unset: that shortcut's art is left alone.
    std::function<std::optional<std::string>()> app_art_hash;
    /// The app art to set (app_art.h CopyAppArt); called only when it is set this time.
    std::function<std::optional<ArtSet>()> build_app_art;
    /// The backend's reason for its last failure (LiveBackend::LastError), for the result.
    std::function<std::string()> backend_error;
    /// The account the running Steam has signed in (LiveBackend::RunningAccountId). When it
    /// is not `account`, nothing is changed; when it is unknown, the sync goes on with a note.
    std::function<std::optional<uint32_t>()> running_account;
    /// How long to wait for another JiNX's sync of the same account.
    int lock_wait_ms = 5000;
    /// The Steam collection that holds every shortcut of ours (SwitchCollection); empty: JiNX
    /// leaves collections alone (Settings switch off).
    std::string collection;
    /// Date for the backup's name, YYYYMMDD; empty: today (local time).
    std::string date;
    /// When it turns true the sync stops between games; what is done so far is saved.
    const std::atomic_bool* cancel = nullptr;
};

struct SyncResult {
    bool ok = false;        ///< the sync ran (some actions may still have failed)
    bool cancelled = false;
    std::string error;      ///< why it did not run, in words for the UI
    int in_steam = 0;       ///< found games that have their shortcut after the sync
    int added = 0;
    int renamed = 0;
    int taken_over = 0;
    int removed = 0;
    int art_set = 0;        ///< games whose art was set
    bool app_art_set = false; ///< JiNX's own art was set on its app shortcut
    std::vector<std::string> failures; ///< one line per failed action
    std::vector<std::string> notes;    ///< things worth a log line that did not fail
    /// Why the collection is not complete ("Nintendo Switch" collection: ...); empty when it is
    /// or when it was left alone. Never fails the sync.
    std::string collection_error;
    /// TakeOverChoice::Ask: names of the hand-made shortcuts left alone until the user answers.
    std::vector<std::string> take_over_names;
    /// The backup this sync made; empty when none was needed.
    std::filesystem::path backup;
};

/// The collection JiNX puts its shortcuts in.
inline constexpr std::string_view SwitchCollection = "Nintendo Switch";

/// Runs one sync for `account` through `backend`; the state file lives in `state_dir`.
SyncResult RunSync(const SyncRequest& request, SteamBackend& backend, const SteamAccount& account,
                   const std::filesystem::path& state_dir);

/// Prefix of the backup JiNX makes before its first write to an account's shortcuts.
inline constexpr std::string_view BackupSuffix = ".JiNX-before-sync-";
/// The same before the rename to JiNX (migration): such a backup counts as made.
inline constexpr std::string_view BackupSuffixBeforeJinx = ".edinx-before-sync-";

/// Copies `shortcuts_vdf` to "<shortcuts_vdf>.JiNX-before-sync-<date>" once per account: when
/// any such backup exists already, nothing happens and nullopt comes back without an error. A
/// missing shortcuts.vdf gets an empty backup file (there was nothing before). nullopt with
/// `error` set when the copy fails.
std::optional<std::filesystem::path> BackupBeforeFirstSync(const std::filesystem::path& shortcuts_vdf,
                                                           std::string_view date, std::string& error);

/// "12 games in Steam, 2 renamed" and the like, for the UI and the log; a collection problem is
/// added at the end.
std::string DescribeResult(const SyncResult& result);

} // namespace Jinx::SteamShortcuts
