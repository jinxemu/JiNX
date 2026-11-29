# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Portable saves: the newest copy of a game's saves goes to the save root on the game's drive
# before it starts, backed up first, never deleting anything. Plain C++20 without Qt or the
# emulator core. Its tests are in src/tests/save_sync; they also build with a plain compiler,
# from src/:
#   c++ -std=c++20 -DMINI_CATCH_MAIN -I. -Isteam_shortcuts/tests/mini_catch \
#       content_finder/*.cpp save_sync/*.cpp tests/save_sync/save_sync.cpp -o ss_tests && ./ss_tests

add_library(save_sync STATIC
    save_sync.cpp
    save_sync.h
)

create_target_directory_groups(save_sync)
target_include_directories(save_sync PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(save_sync PUBLIC content_finder)
