// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// When the touch front end offers to install JiNX Companion (companion_offer.h). Plain C++
// without Qt or the core, so its tests build with a plain compiler, from src/:
//   c++ -std=c++20 -DMINI_CATCH_MAIN -I. -Isteam_shortcuts/tests/mini_catch
//       jinx_ui/companion_offer_logic.cpp tests/jinx_ui/companion_offer.cpp -o co_tests
//   ./co_tests

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Jinx::CompanionOffer {

/// Never two offers closer than this (any game).
constexpr std::int64_t MinGapSeconds = 2 * 60 * 60;

struct Game {
    std::string title_id; ///< 16 upper-case hex digits
    std::string title;
    std::string version; ///< the version the game starts with (its active update); empty: unknown
};

/// A companion module JiNX ships: its game and the game version it was made for.
struct Module {
    std::string title_id;
    std::string game_version;
};

/// What the offer remembers (companion-offer.json in JiNX's config folder).
struct State {
    std::set<std::string> offered;       ///< title ids already offered once
    std::optional<std::int64_t> last_shown; ///< wall clock, seconds since the epoch
};

/// The system's companion store helper (docs/companion-store.md), as far as known.
enum class Helper {
    NotChecked,  ///< not asked yet
    Missing,     ///< no helper on this system
    Failed,      ///< it did not answer as documented
    Unavailable, ///< "available": false
    Installed,   ///< "installed": true
    Available,
};

struct Inputs {
    int internal_panels = 0;
    std::vector<Game> games;
    std::vector<Module> modules;
    State state;
    std::int64_t now = 0;
    Helper helper = Helper::NotChecked;
};

enum class Outcome {
    Show,        ///< show the offer for `game`; `state` already has it marked
    Skip,        ///< nothing to show; `reason` says why
    CheckHelper, ///< ask the helper, then decide again with its answer
};

struct Decision {
    Outcome outcome = Outcome::Skip;
    std::string reason;
    Game game;   ///< Show / CheckHelper: the game the offer is for
    State state; ///< the state to keep (also changed by a Skip when the clock went back)
};

/// The offer's rules: two internal screens, a game whose title has a module and whose version is
/// the module's, at most once per game, never within MinGapSeconds of the last offer (a game
/// skipped for that is not marked), and only when the helper says JiNX Companion is available and
/// not installed.
Decision Decide(const Inputs& in);

/// Connected internal panels (DSI and eDP connectors) under a DRM class folder
/// (/sys/class/drm): entries "card<N>-<type>-<n>" with a "status" file of "connected".
int CountInternalPanels(const std::filesystem::path& drm_class);

/// The helper: `override_path` ($JINX_COMPANION_STORE) when set, else the first
/// <dir>/JiNX/companion-store in `data_dirs` ($XDG_DATA_DIRS, default /usr/local/share:/usr/share)
/// that `is_executable` accepts.
std::optional<std::filesystem::path> FindHelper(
    const char* override_path, const char* data_dirs,
    const std::function<bool(const std::filesystem::path&)>& is_executable);

} // namespace Jinx::CompanionOffer
