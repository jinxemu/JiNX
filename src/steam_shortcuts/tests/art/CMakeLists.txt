# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Standalone build of the Steam shortcut art's sample tool, outside JiNX's build:
#   cmake -S src/steam_shortcuts/tests/art -B build-art && cmake --build build-art
#   build-art/art_tool samples <out_dir>
# The art's tests run with the core's (src/steam_shortcuts/tests/CMakeLists.txt, and JiNX's
# `tests` target).
# The font defaults to dist/fonts/ of this tree.

cmake_minimum_required(VERSION 3.22)
project(steam_shortcuts_art_tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
get_filename_component(ROOT_DIR "${SRC_DIR}/.." ABSOLUTE)

option(ART_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
if (ART_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(ZLIB REQUIRED)

add_executable(art_tool
    art_tool.cpp
    "${SRC_DIR}/steam_shortcuts/art.cpp"
    "${SRC_DIR}/companion_assets/image.cpp"
    "${SRC_DIR}/companion_assets/png.cpp")
target_include_directories(art_tool PRIVATE "${SRC_DIR}" "${ROOT_DIR}/externals/stb")
target_compile_definitions(art_tool PRIVATE
    ART_DEFAULT_FONT="${ROOT_DIR}/dist/fonts/NotoSansCJKjp-Bold-Subset.otf")
target_compile_options(art_tool PRIVATE -Wall -Wextra -Wshadow -Wno-unused-parameter
                       -ffp-contract=off)
target_link_libraries(art_tool PRIVATE ZLIB::ZLIB)
