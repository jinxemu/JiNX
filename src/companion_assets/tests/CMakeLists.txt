# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Standalone build of the companion assets library and its test tool, outside JiNX's build:
#   cmake -S src/companion_assets/tests -B build-ca -DNLOHMANN_JSON_INCLUDE=<dir with nlohmann/>
#   cmake --build build-ca && build-ca/companion_assets_tool selftest
# nlohmann_json is taken from find_package when it is installed.

cmake_minimum_required(VERSION 3.22)
project(companion_assets_tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(CA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(SRC_DIR "${CA_DIR}/.." ABSOLUTE)
get_filename_component(ROOT_DIR "${SRC_DIR}/.." ABSOLUTE)

# -DCA_SANITIZE=ON: AddressSanitizer + UBSan (catches lifetime bugs clang builds survive by luck)
option(CA_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
if (CA_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
find_package(nlohmann_json QUIET)
# zstd (TotK's .zs files): the system library and its header
find_path(ZSTD_INCLUDE_DIR zstd.h REQUIRED)
find_library(ZSTD_LIBRARY NAMES zstd REQUIRED)

file(GLOB CA_SOURCES "${CA_DIR}/*.cpp" "${CA_DIR}/botw/*.cpp" "${CA_DIR}/totk/*.cpp" "${CA_DIR}/mk8dx/*.cpp")

add_library(bc_decoder STATIC "${ROOT_DIR}/externals/bc_decoder/bc_decoder.cpp")
target_include_directories(bc_decoder PUBLIC "${ROOT_DIR}/externals/bc_decoder")

add_library(companion_assets STATIC ${CA_SOURCES})
target_include_directories(companion_assets PUBLIC "${SRC_DIR}")
if (nlohmann_json_FOUND)
    target_link_libraries(companion_assets PUBLIC nlohmann_json::nlohmann_json)
else()
    target_include_directories(companion_assets PUBLIC "${NLOHMANN_JSON_INCLUDE}")
endif()
target_include_directories(companion_assets PUBLIC "${ZSTD_INCLUDE_DIR}")
target_link_libraries(companion_assets PRIVATE bc_decoder ZLIB::ZLIB Threads::Threads "${ZSTD_LIBRARY}")
target_compile_options(companion_assets PRIVATE -Wall -Wextra -Wshadow -Wmissing-declarations
                       -Wno-unused-parameter -fno-rtti -ffp-contract=off)

add_executable(companion_assets_tool companion_assets_tool.cpp selftest.cpp mk8dx_check.cpp)
target_compile_definitions(companion_assets_tool PRIVATE CA_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(companion_assets_tool PRIVATE companion_assets ZLIB::ZLIB Threads::Threads "${ZSTD_LIBRARY}")
