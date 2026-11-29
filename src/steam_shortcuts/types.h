// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Shared types of the Steam shortcut module: JiNX's games as non-Steam shortcuts of the Steam
// account that is running. Plain C++20, no Qt, so the core and its tests build anywhere.
namespace Jinx::SteamShortcuts {

/// One game as `JiNX --list-games --json` reports it.
struct Game {
    std::string title_id; ///< 16 upper-case hex digits
    std::string title;    ///< the game's own NACP title, trimmed
    std::string file;     ///< absolute path of the game file
    std::string icon_png; ///< NACP icon as PNG in the icon cache; empty when none
    std::string version;  ///< display version; empty when unknown
};

/// One non-Steam shortcut. `exe` and `start_dir` are plain paths without the double quotes
/// Steam keeps around them in shortcuts.vdf; backends add and strip the quotes.
struct Shortcut {
    uint32_t appid{}; ///< Steam's 32-bit shortcut appid (high bit set)
    std::string name, exe, start_dir, launch_options, icon;
    std::vector<std::string> tags;
    /// False when Steam did not say what the shortcut starts (exe, start_dir, launch_options
    /// are then empty, not real): such a shortcut is never changed or taken over.
    bool details_known = true;
};

/// Steam's artwork slots: portrait 600x900, landscape 920x430, hero 1920x620, logo
/// (transparent), icon (square).
enum class ArtKind { Grid, Wide, Hero, Logo, Icon };

/// The images of one game, PNG paths by slot, and the line the UI shows for their source.
struct ArtSet {
    std::map<ArtKind, std::string> files;
    std::string credit;
    std::string hash; ///< of everything the images depend on: same hash, same images
};

/// Where shortcuts are read and written: live through Steam (DevTools port) or offline in
/// shortcuts.vdf. Every call fails cleanly (nullopt / false) instead of throwing.
class SteamBackend {
public:
    virtual ~SteamBackend() = default;
    virtual std::optional<std::vector<Shortcut>> List() = 0;
    virtual std::optional<uint32_t> Add(const Shortcut&) = 0;
    virtual bool Rename(uint32_t appid, const std::string& name) = 0;
    virtual bool SetLaunchOptions(uint32_t appid, const std::string& opts) = 0;
    virtual bool SetExe(uint32_t appid, const std::string& exe) = 0;
    virtual bool SetStartDir(uint32_t appid, const std::string& dir) = 0;
    virtual bool SetArt(uint32_t appid, ArtKind kind, const std::string& png_path) = 0;
    virtual bool Remove(uint32_t appid) = 0;
    /// Puts `add` into the static user collection named `name` and takes `remove` out of it;
    /// other apps in it (the user's own) are left alone. A user collection of that name (the
    /// user's, or one Steam ROM Manager made) is used; one is made only when none exists. False
    /// with `reason` when not all of it was done (what could be done is kept).
    virtual bool EnsureCollection(const std::string& name, const std::vector<uint32_t>& add,
                                  const std::vector<uint32_t>& remove, std::string& reason) = 0;
};

} // namespace Jinx::SteamShortcuts
