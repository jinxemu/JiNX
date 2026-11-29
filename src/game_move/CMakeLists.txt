# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Game settings > Move: which files go with a game, where it can go, and the move itself (rename,
# or copy + check + delete across file systems, put back on failure). Plain C++20 without Qt or
# the emulator core. Its tests are in src/tests/game_move; they also build with a plain
# compiler, from src/:
#   c++ -std=c++20 -DMINI_CATCH_MAIN -I. -Isteam_shortcuts/tests/mini_catch \
#       content_finder/*.cpp game_move/*.cpp tests/game_move/game_move.cpp -o gm_tests && ./gm_tests

add_library(game_move STATIC
    game_move.h
    internal.h
    move.cpp
    move_lock.cpp
    plan.cpp
)

create_target_directory_groups(game_move)
target_include_directories(game_move PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(game_move PUBLIC content_finder)
