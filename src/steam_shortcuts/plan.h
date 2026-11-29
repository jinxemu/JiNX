// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "steam_shortcuts/state.h"
#include "steam_shortcuts/types.h"

namespace Jinx::SteamShortcuts {

struct SyncOptions {
    /// The exe every shortcut starts (StableExePath: $APPIMAGE, else the JiNX binary).
    std::string exe;
    /// Start folder of new shortcuts; empty: the exe's folder.
    std::string start_dir;
    /// Title IDs whose "Show in Steam" switch is off.
    std::set<std::string> hidden;
    /// Title ID -> hash of the art built for it. A game without an entry gets no art actions.
    std::map<std::string, std::string> art_hash;
    /// Take over hand-made JiNX shortcuts (D7). Off: they are left alone and the game gets a
    /// new shortcut.
    bool take_over = true;
    /// Remove our shortcuts of games no longer found. Off by default: a game folder that is
    /// missing for a while (an SD card out) must not cost play time or collections.
    bool remove_missing = false;
    /// Hash of JiNX's own art for its app shortcut (AppArtHash); empty: that art is left alone.
    std::string app_art_hash;
};

enum class ActionKind {
    Add,              ///< new shortcut `shortcut`
    TakeOver,         ///< adopt hand-made shortcut `appid` (state only); `value` = its name
    Rename,           ///< `value` = new name
    SetLaunchOptions, ///< `value` = new launch options
    SetExe,           ///< `value` = new exe
    SetStartDir,      ///< `value` = new start folder (with a new exe only)
    SetArt,           ///< all art of the game; `value` = its hash
    Remove,           ///< remove our shortcut `appid`
    Forget,           ///< drop the state record (its shortcut is gone already)
    RenameApp,        ///< the app shortcut's old name: `value` = AppShortcutName (no record)
    SetAppArt,        ///< JiNX's own art on the app shortcut; `title_id` = AppArtKey,
                      ///< `value` = its hash (record: AccountState::app)
};

struct Action {
    ActionKind kind{};
    std::string title_id;
    uint32_t appid{}; ///< 0 for Add, and for actions on the shortcut an Add in the same plan makes
    Shortcut shortcut; ///< Add only
    std::string value;
};

/// What to do so that Steam shows each found game (unless hidden) as one shortcut named after
/// its NACP title that starts it in JiNX. Pure: reads nothing, changes nothing.
/// - Shortcuts in `state` are ours: they get the title (unless the user renamed it in Steam),
///   the exe, JiNX's launch arguments (keeping any wrapper around them) and new art.
/// - A hand-made "JiNX – <x>" / "JiNX - <x>" shortcut, or one whose exe is an JiNX AppImage,
///   that maps to a found game (its --program-id, its -g file or its name) is taken over with
///   its appid.
/// - A hidden game's shortcut is removed when JiNX made it; a taken-over one is only forgotten.
/// - A game without a title is left out (its shortcut and record stay as they are).
/// - Shortcuts that are not ours are never changed; the "JiNX" app shortcut is never taken over.
///   Under its name before the rename ("Edinx", "Edinx Touch") and starting an AppImage of either
///   name or an Edinx*.sh wrapper, it is renamed "JiNX" (RenameApp, same appid, exe kept).
/// - With options.app_art_hash, the app shortcut gets JiNX's own art (SetAppArt) when that art
///   changed since JiNX last set it there; a slot that holds the user's own image is kept.
/// Applying the plan and planning again gives no actions.
std::vector<Action> PlanSync(const std::vector<Game>& games, const std::vector<Shortcut>& existing,
                             const AccountState& state, const SyncOptions& options);

/// JiNX's launch arguments for a game, quoted: --program-id <TID> -f -g <file>.
std::string GameLaunchArgs(const Game& game);

/// For take-over: the <x> of "JiNX – <x>" / "JiNX - <x>" (en or em dash, or hyphen; the name
/// before the rename, "Edinx – <x>", too), empty when the name has no such prefix.
std::string JinxPrefixedTitle(std::string_view name);

/// The name of the JiNX app shortcut.
inline constexpr std::string_view AppShortcutName = "JiNX";

/// The key of JiNX's own app shortcut art: SetAppArt's `title_id` and its ArtSet in ApplyPlan's
/// `art` (no title ID starts with "@").
inline constexpr std::string_view AppArtKey = "@app";

/// The JiNX app shortcut itself ("JiNX", or its old names), which is not a game.
bool IsJinxAppShortcut(const Shortcut& s);

/// The app shortcut under its name before the rename to JiNX: "Edinx" or "Edinx Touch".
bool IsAppShortcutBeforeJinx(const Shortcut& s);

struct ApplyReport {
    int done = 0;
    std::vector<std::string> failures; ///< one line per failed action, no account data
};

/// Runs `actions` on `backend` and records what worked in `state` (save it afterwards). `art`
/// gives the images for SetArt. Actions of a game whose Add failed are skipped.
/// With `grid_dir` (the account's Steam grid folder), SetArt leaves the user's own art alone:
/// a slot whose file there is not the one JiNX last set is skipped, and so is the icon of a
/// taken-over shortcut that JiNX never gave one.
ApplyReport ApplyPlan(const std::vector<Action>& actions, SteamBackend& backend,
                      AccountState& state, const std::map<std::string, ArtSet>& art,
                      const std::filesystem::path& grid_dir = {});

} // namespace Jinx::SteamShortcuts
