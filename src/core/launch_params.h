// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <optional>
#include "common/common_types.h"
#include "network/room.h"

namespace Core {

class System;
struct LaunchParams {
    std::string argv0{};
    std::string filepath{};
    std::string nickname{};
    std::string password{};
    std::string address{};
    std::string input_profile{};
    std::string program_args{};
    std::optional<std::string> config_path{};
    std::optional<int> selected_user{};
    std::optional<u16> override_gdb_port{};
    std::optional<std::string> log_filter{};
    u16 port = Network::DefaultRoomPort;
    bool use_multiplayer = false;
    bool fullscreen = false;
    // -g/--game: start straight into the game, full screen, and exit when it ends
    bool direct_launch = false;
    // --global-config: start the game without its own settings file (built-in game settings apply)
    bool global_config = false;
    bool force_null_render = false;
    bool force_single_core = false;
    // print
    bool print_version = false;
    bool print_help = false;
    // qt
    bool launch_hlaunch = false;
    bool launch_qlaunch = false;
    bool launch_setup = false;
};

/// Cheap pre-scan of argv for -g/--game, safe to call before the full parse and more than once
bool IsDirectLaunch(int argc, char* argv[]) noexcept;
/// The game file of -g/--game (-g <file>, -g<file>, --game <file>, --game=<file>); empty when none
std::string DirectLaunchFile(int argc, char* argv[]);
LaunchParams ParseLaunchParams(Core::System& system, int argc, char *argv[], wchar_t *argv_w[]) noexcept;
void ApplyLaunchParams(LaunchParams const& lp) noexcept;

}
