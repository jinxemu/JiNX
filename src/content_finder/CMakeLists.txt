# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Finds games, keys and firmware where other setups keep them, for use in place. Plain C++20
# without Qt or the emulator core, so the core, the front ends and --list-games share it. Its
# tests are in src/tests/content_finder; they also build with a plain compiler, from src/:
#   c++ -std=c++20 -DMINI_CATCH_MAIN -I. -Isteam_shortcuts/tests/mini_catch \
#       content_finder/*.cpp tests/content_finder/content_finder.cpp -o cf_tests && ./cf_tests

add_library(content_finder STATIC
    content_finder.cpp
    content_finder.h
    games.cpp
    internal.h
    keys_firmware.cpp
    save_roots.cpp
)

create_target_directory_groups(content_finder)
target_include_directories(content_finder PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
