# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Standalone build of the live writer (DevTools port) with its tests and the manual probe,
# outside JiNX's build, plain C++20 without Qt:
#   cmake -S src/steam_shortcuts/tests/live -B build-sc-live
#   cmake --build build-sc-live && ctest --test-dir build-sc-live
# JiNX-steam-shortcut-probe is for a device with Steam running; the tests need no Steam.

cmake_minimum_required(VERSION 3.22)
project(steam_shortcuts_live CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(SC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
get_filename_component(SRC_DIR "${SC_DIR}/.." ABSOLUTE)

find_package(Threads REQUIRED)

add_library(steam_shortcuts_live STATIC
    "${SC_DIR}/cdp.cpp"
    "${SC_DIR}/json.cpp"
    "${SC_DIR}/live_backend.cpp"
)
target_include_directories(steam_shortcuts_live PUBLIC "${SRC_DIR}")
target_compile_options(steam_shortcuts_live PRIVATE -Wall -Wextra -Wshadow -Wmissing-declarations)

add_executable(steam_shortcuts_live_test live_test.cpp)
target_link_libraries(steam_shortcuts_live_test PRIVATE steam_shortcuts_live Threads::Threads)

add_executable(JiNX-steam-shortcut-probe steam_shortcut_probe.cpp)
target_link_libraries(JiNX-steam-shortcut-probe PRIVATE steam_shortcuts_live)

# -DSC_SANITIZE=ON: AddressSanitizer + UBSan
option(SC_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
if (SC_SANITIZE)
    foreach(t steam_shortcuts_live steam_shortcuts_live_test JiNX-steam-shortcut-probe)
        target_compile_options(${t} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
        target_link_options(${t} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()

enable_testing()
add_test(NAME steam_shortcuts_live_test COMMAND steam_shortcuts_live_test)
# The collection scripts against a fake collectionStore, with node when it is there
find_program(NODE_EXECUTABLE node)
if (NODE_EXECUTABLE)
    add_test(NAME steam_shortcuts_collection_js
             COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/collection_test.mjs"
                     $<TARGET_FILE:JiNX-steam-shortcut-probe>)
endif()
