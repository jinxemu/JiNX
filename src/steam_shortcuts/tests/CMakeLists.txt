# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Standalone build of the steam_shortcuts core and its tests, outside JiNX's build and without
# Catch2 (mini_catch/ has the few macros the tests use):
#   cmake -S src/steam_shortcuts/tests -B build-sc && cmake --build build-sc && ctest --test-dir build-sc
# Or with a plain compiler, from src/:
#   c++ -std=c++20 -DMINI_CATCH_MAIN -I. -Isteam_shortcuts/tests/mini_catch \
#       steam_shortcuts/*.cpp tests/steam_shortcuts/steam_shortcuts.cpp -o sc_tests && ./sc_tests
# Inside JiNX the same tests are part of the `tests` target (src/tests/CMakeLists.txt). With
# zlib, steam_shortcuts_art_tests runs the art's tests too.

cmake_minimum_required(VERSION 3.22)
project(steam_shortcuts_tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(SC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(SRC_DIR "${SC_DIR}/.." ABSOLUTE)

# -DSC_SANITIZE=ON: AddressSanitizer + UBSan
option(SC_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
if (SC_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

# The core and the live writer; the art is below (it needs the companion assets PNG code)
add_library(steam_shortcuts STATIC
    "${SC_DIR}/app_art.cpp"
    "${SC_DIR}/appid.cpp"
    "${SC_DIR}/cdp.cpp"
    "${SC_DIR}/json.cpp"
    "${SC_DIR}/launch_options.cpp"
    "${SC_DIR}/list_games.cpp"
    "${SC_DIR}/live_backend.cpp"
    "${SC_DIR}/offline_backend.cpp"
    "${SC_DIR}/plan.cpp"
    "${SC_DIR}/state.cpp"
    "${SC_DIR}/steam_paths.cpp"
    "${SC_DIR}/sync.cpp"
    "${SC_DIR}/vdf.cpp")
target_include_directories(steam_shortcuts PUBLIC "${SRC_DIR}")
if (NOT MSVC)
    target_compile_options(steam_shortcuts PRIVATE -Wall -Wextra -Wshadow -Wconversion)
endif()

add_executable(steam_shortcuts_tests "${SRC_DIR}/tests/steam_shortcuts/steam_shortcuts.cpp")
target_compile_definitions(steam_shortcuts_tests PRIVATE MINI_CATCH_MAIN)
target_include_directories(steam_shortcuts_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/mini_catch")
target_link_libraries(steam_shortcuts_tests PRIVATE steam_shortcuts)

enable_testing()
add_test(NAME steam_shortcuts_tests COMMAND steam_shortcuts_tests)

# The art's tests, with the companion assets PNG code it draws with
find_package(ZLIB)
if (ZLIB_FOUND)
    get_filename_component(ROOT_DIR "${SRC_DIR}/.." ABSOLUTE)
    add_executable(steam_shortcuts_art_tests
        "${SRC_DIR}/tests/steam_shortcuts/steam_shortcuts_art.cpp"
        "${SC_DIR}/art.cpp"
        "${SRC_DIR}/companion_assets/image.cpp"
        "${SRC_DIR}/companion_assets/png.cpp")
    target_include_directories(steam_shortcuts_art_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/mini_catch" "${SRC_DIR}" "${ROOT_DIR}/externals/stb")
    target_compile_definitions(steam_shortcuts_art_tests PRIVATE MINI_CATCH_MAIN
        STEAM_SHORTCUTS_ART_FONT="${ROOT_DIR}/dist/fonts/NotoSansCJKjp-Bold-Subset.otf")
    if (NOT MSVC)
        target_compile_options(steam_shortcuts_art_tests PRIVATE -ffp-contract=off)
    endif()
    target_link_libraries(steam_shortcuts_art_tests PRIVATE ZLIB::ZLIB)
    add_test(NAME steam_shortcuts_art_tests COMMAND steam_shortcuts_art_tests)
endif()
