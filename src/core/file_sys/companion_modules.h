// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

// The companion game modules JiNX ships (src/companion_modules/): code modules a supported game
// loads as an extra ExeFS file. They are installed at <exe>/../share/JiNX/companion-modules/:
// <title id>/subsdk1 and index.txt, one line per module:
//   <title id> <module name> <version> <game version> <main build ID>[,<main build ID>...]
// The patch manager adds the module as a built-in add-on named AddonName.
namespace FileSys::CompanionModules {

constexpr const char* AddonName = "JiNX Companion";
constexpr const char* SlotName = "subsdk1";

struct Entry {
    u64 title_id = 0;
    std::string name;
    std::string version;
    std::string game_version;
    std::vector<std::string> build_ids; ///< upper-case hex, as in the index
};

/// The index's entries; malformed lines and comments (#) are skipped.
std::vector<Entry> ParseIndex(std::string_view text);

/// The entry for a title, or nullptr.
const Entry* Find(const std::vector<Entry>& index, u64 title_id);

/// Whether the main's build ID (hex, any case, trailing zeros may be cut) is one the entry accepts.
bool AcceptsBuildId(const Entry& entry, std::string_view build_id_hex);

enum class Choice {
    NotListed,    ///< no module for this game
    Disabled,     ///< the player turned the add-on off
    UnknownBuild, ///< the game's main is a build the module was not made for
    SlotTaken,    ///< the game's own ExeFS already has the module's file name
    UserModWins,  ///< an enabled mod in the game's mod folder brings that file
    Missing,      ///< listed, but the module file could not be read
    Load,
};

struct Inputs {
    const Entry* entry = nullptr;
    bool disabled = false;
    std::string main_build_id; ///< hex
    bool game_has_slot = false;
    std::string user_mod_with_slot; ///< the mod's name, empty when none
    bool module_readable = false;
};

struct Decision {
    Choice choice = Choice::NotListed;
    std::string reason; ///< one log line's text
};

/// What to do for a game. Checked in order: listed, switched on, build ID, the game's own slot,
/// a user mod with the same file, the module file.
Decision Choose(const Inputs& in);

/// <exe>/../share/JiNX/companion-modules (or <exe>/companion-modules), empty when neither exists.
std::filesystem::path DefaultDir();

/// The index of DefaultDir(), read once.
const std::vector<Entry>& InstalledIndex();

} // namespace FileSys::CompanionModules
