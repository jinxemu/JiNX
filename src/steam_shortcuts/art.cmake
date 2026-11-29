# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Steam shortcut art (art.cpp), for include() from src/steam_shortcuts/CMakeLists.txt.
# Qt-free; the standalone test build is tests/art/CMakeLists.txt.

add_library(steam_shortcuts_art STATIC
    ${CMAKE_CURRENT_LIST_DIR}/art.cpp
    ${CMAKE_CURRENT_LIST_DIR}/art.h
    ${CMAKE_CURRENT_LIST_DIR}/types.h
)
target_link_libraries(steam_shortcuts_art PUBLIC companion_assets PRIVATE stb)
# The same bytes on every machine: no fused multiply-add in the float math
if (NOT MSVC)
    target_compile_options(steam_shortcuts_art PRIVATE -ffp-contract=off)
endif()

# The font of the titles (dist/fonts/subset_font.py), found at <exe>/../share/JiNX/fonts/
# and its copyright notice and license, which the OFL wants with every copy
install(FILES "${PROJECT_SOURCE_DIR}/dist/fonts/NotoSansCJKjp-Bold-Subset.otf"
    DESTINATION "share/JiNX/fonts")
install(FILES "${PROJECT_SOURCE_DIR}/dist/fonts/OFL.txt" DESTINATION "share/JiNX/fonts")

# JiNX's own art for its "JiNX" Steam shortcut (dist/app-art/, made from JiNX_design.svg there),
# found at <exe>/../share/JiNX/app-art/ (app_art.h)
install(FILES
    "${PROJECT_SOURCE_DIR}/dist/app-art/grid.png"
    "${PROJECT_SOURCE_DIR}/dist/app-art/wide.png"
    "${PROJECT_SOURCE_DIR}/dist/app-art/hero.png"
    "${PROJECT_SOURCE_DIR}/dist/app-art/logo.png"
    "${PROJECT_SOURCE_DIR}/dist/app-art/icon.png"
    DESTINATION "share/JiNX/app-art")
