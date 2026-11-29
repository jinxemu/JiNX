# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# JiNX's games as non-Steam shortcuts of the running Steam account. The core is plain C++20
# with no dependency on the rest of JiNX (or Qt), so it can move to its own project later;
# its tests are in src/tests/steam_shortcuts and build standalone too (tests/CMakeLists.txt).

add_library(steam_shortcuts STATIC
    app_art.cpp
    app_art.h
    appid.cpp
    appid.h
    json.cpp
    json.h
    launch_options.cpp
    launch_options.h
    list_games.cpp
    list_games.h
    offline_backend.cpp
    offline_backend.h
    plan.cpp
    plan.h
    state.cpp
    state.h
    steam_paths.cpp
    steam_paths.h
    sync.cpp
    sync.h
    types.h
    vdf.cpp
    vdf.h
)

# The live writer: Steam's DevTools port over POSIX sockets
if (NOT WIN32)
    target_sources(steam_shortcuts PRIVATE
        cdp.cpp
        cdp.h
        live_backend.cpp
        live_backend.h
    )
endif()

create_target_directory_groups(steam_shortcuts)
target_include_directories(steam_shortcuts PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")

# The art (stb_truetype + the companion assets PNG code)
include(art.cmake)
