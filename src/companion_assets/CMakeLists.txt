# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Wayfarer's companion assets, built on the player's device from the game's own files
# (README.md). No dependency on core/ or video_core/: it builds and tests on its own
# (tests/CMakeLists.txt). zstd is JiNX's own (externals, TotK's .zs files).

set(COMPANION_ASSETS_SOURCES
    astc.cpp
    astc.h
    astc_tables.h
    botw/botw.cpp
    botw/botw.h
    botw/icons.cpp
    botw/items.cpp
    botw/items.h
    botw/module_points.cpp
    botw/module_points.h
    botw/points.cpp
    botw/recipes.cpp
    botw/reveal.cpp
    botw/theme.cpp
    botw/tiles.cpp
    mk8dx/camera.cpp
    mk8dx/courses.cpp
    mk8dx/cups.cpp
    mk8dx/items.cpp
    mk8dx/mk8dx.cpp
    mk8dx/mk8dx.h
    mk8dx/racers.cpp
    mk8dx/theme.cpp
    mk8dx/upscale.cpp
    mk8dx/ui.cpp
    totk/icons.cpp
    totk/items.cpp
    totk/items.h
    totk/layout.cpp
    totk/layout.h
    totk/mapdata.cpp
    totk/points.cpp
    totk/recipes.cpp
    totk/reveal.cpp
    totk/theme.cpp
    totk/tiles.cpp
    totk/totk.cpp
    totk/totk.h
    bffnt.cpp
    bffnt.h
    bflan.cpp
    bflan.h
    bflyt.cpp
    bflyt.h
    bntx.cpp
    bntx.h
    builder.cpp
    builder.h
    cli.cpp
    compact.cpp
    compact.h
    cli.h
    fonts.cpp
    fonts.h
    formats.cpp
    formats.h
    game_files.cpp
    game_files.h
    image.cpp
    image.h
    msbt.cpp
    msbt.h
    png.cpp
    prune.cpp
    prune.h
    png.h
    profiles.cpp
    profiles.h
    pyjson.cpp
    pyjson.h
    pymath.h
    pyramid.cpp
    pyramid.h
    pyvalue.cpp
    pyvalue.h
    source.cpp
    source.h
    theme_kit.cpp
    theme_kit.h
    trace.cpp
    trace.h
    workers.cpp
    workers.h
    zstd.cpp
    zstd.h
)

add_library(companion_assets STATIC ${COMPANION_ASSETS_SOURCES})
create_target_directory_groups(companion_assets)
target_link_libraries(companion_assets PUBLIC nlohmann_json::nlohmann_json PRIVATE bc_decoder ZLIB::ZLIB Threads::Threads zstd::zstd)
# The float arithmetic must be the Python's, operation by operation: no fused multiply-add
if (NOT MSVC)
    target_compile_options(companion_assets PRIVATE -ffp-contract=off)
endif()
