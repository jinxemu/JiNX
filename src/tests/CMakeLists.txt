# SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
# SPDX-License-Identifier: GPL-3.0-or-later

# SPDX-FileCopyrightText: 2018 yuzu Emulator Project
# SPDX-License-Identifier: GPL-2.0-or-later

add_executable(tests
    common/bit_field.cpp
    common/cityhash.cpp
    common/container_hash.cpp
    common/fibers.cpp
    common/host_memory.cpp
    common/jinx_migration.cpp
    common/param_package.cpp
    common/range_map.cpp
    common/ring_buffer.cpp
    common/scratch_buffer.cpp
    common/steam_account.cpp
    common/undefined_fix.cpp
    common/unique_function.cpp
    content_finder/content_finder.cpp
    core/companion_bridge.cpp
    core/companion_modules.cpp
    core/core_timing.cpp
    core/internal_network/network.cpp
    core/ldn_lan_direct.cpp
    core/steam_profile.cpp
    save_sync/save_sync.cpp
    steam_shortcuts/steam_shortcuts.cpp
    steam_shortcuts/steam_shortcuts_art.cpp
    video_core/memory_tracker.cpp
    input_common/calibration_configuration_job.cpp
    jinx_ui/companion_offer.cpp
    ${PROJECT_SOURCE_DIR}/src/jinx_ui/companion_offer_logic.cpp
)

create_target_directory_groups(tests)

target_link_libraries(tests PRIVATE common core input_common video_core steam_shortcuts
                      steam_shortcuts_art content_finder save_sync)
# The art's tests draw with the font JiNX ships
target_compile_definitions(tests PRIVATE
    STEAM_SHORTCUTS_ART_FONT="${PROJECT_SOURCE_DIR}/dist/fonts/NotoSansCJKjp-Bold-Subset.otf")
target_link_libraries(tests PRIVATE ${PLATFORM_LIBRARIES} Catch2::Catch2WithMain Threads::Threads)

if (TARGET game_move)
    target_sources(tests PRIVATE game_move/game_move.cpp)
    target_link_libraries(tests PRIVATE game_move)
endif()

add_test(NAME tests COMMAND tests)

# needed for vma
if (NOT MSVC)
    target_compile_options(tests PRIVATE
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-conversion>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-unused-variable>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-unused-parameter>
        $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-missing-field-initializers>)
endif()
