# SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Qt Quick touch front end ("JiNX-ui"). Started by `JiNX` without a game (`--touch` too); see docs/ports/1b-qml-shell.md.
set(CMAKE_AUTOMOC ON)

find_package(Qt6 COMPONENTS Quick Qml Concurrent QUIET)
if (NOT Qt6Quick_FOUND OR NOT Qt6Qml_FOUND OR NOT Qt6Concurrent_FOUND)
    message(STATUS "Qt Quick not found: JiNX-ui is not built")
    return()
endif()

qt_policy(SET QTP0001 NEW)
if (Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
    qt_policy(SET QTP0004 NEW)
endif()

set(JINX_UI_QML
    Main.qml
    Theme.qml
    FocusRing.qml
    JinxButton.qml
    JinxTextField.qml
    DialogHost.qml
    ScreenHeader.qml
    ScreenFilePicker.qml
    ScreenGameFolders.qml
    ScreenManageData.qml
    ScreenSettings.qml
    SettingRow.qml
    ScreenSetup.qml
    SetupStep.qml
    ScreenHome.qml
    ScreenLibrary.qml
    ScreenGameProperties.qml
    GameCard.qml
    GameRow.qml
    LaunchFlow.qml
    ScreenShellTest.qml
    ScreenAddons.qml
    ScreenGpu.qml
    ScreenFreedreno.qml
    ScreenInGameMenu.qml
    ScreenControllers.qml)
# Profiles and saves (package 8)
list(APPEND JINX_UI_QML
    ProfileAvatar.qml
    ScreenProfiles.qml
    ScreenProfileEdit.qml
    ScreenAvatarPicker.qml
    GameSaveRows.qml)
# The Library's large card of the selected game
list(APPEND JINX_UI_QML
    GameDetailCard.qml
    ButtonBadge.qml)
# The games in Steam's library
list(APPEND JINX_UI_QML
    ScreenSteamLibrary.qml)

# Flat resource paths: every QML file sees the others as types
set(JINX_UI_QML_PATHS)
foreach(qml ${JINX_UI_QML})
    set_source_files_properties(qml/${qml} PROPERTIES QT_RESOURCE_ALIAS ${qml})
    list(APPEND JINX_UI_QML_PATHS qml/${qml})
endforeach()
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_executable(jinx_ui main.cpp)
qt_add_qml_module(jinx_ui
    URI JiNX.UI
    VERSION 1.0
    QML_FILES ${JINX_UI_QML_PATHS}
    SOURCES
        content_install.cpp content_install.h
        dialogs.cpp dialogs.h
        file_browser_model.cpp file_browser_model.h
        file_picker.cpp file_picker.h
        drive_watcher.cpp drive_watcher.h
        game_folders.cpp game_folders.h
        game_icon_provider.cpp game_icon_provider.h
        game_launcher.cpp game_launcher.h
        game_library.cpp game_library.h
        game_properties.cpp game_properties.h
        gamepad_navigator.cpp gamepad_navigator.h
        navigation.cpp navigation.h
        settings_layout.cpp settings_layout.h
        settings_model.cpp settings_model.h
        setup.cpp setup.h
        shell.cpp shell.h
        singleton.h
        steam_keyboard.cpp steam_keyboard.h
        ui_config.cpp ui_config.h
        vma_impl.cpp
        game_addons.cpp game_addons.h
        gpu_devices.cpp gpu_devices.h
        freedreno_model.cpp freedreno_model.h
        in_game_menu.cpp in_game_menu.h
        # Built here too: from qt_common it would pull qt_common's whole moc object, and with it
        # the desktop game list and its message boxes
        ../qt_common/in_game_menu_channel.cpp ../qt_common/in_game_menu_channel.h
        controllers.cpp controllers.h
        input_session.cpp input_session.h
        # Input profiles are the desktop's own code (it needs QtConfig only, no widgets)
        ../yuzu/configuration/input_profiles.cpp ../yuzu/configuration/input_profiles.h
)

# Profiles and saves (package 8); same as listing them under SOURCES above
target_sources(jinx_ui PRIVATE
    profile_avatar_provider.cpp profile_avatar_provider.h
    profiles.cpp profiles.h
    save_data.cpp save_data.h
    saves.cpp saves.h
    zip_helper.cpp zip_helper.h
    steam_library.cpp steam_library.h
    # Game settings > Move (src/game_move)
    game_mover.cpp game_mover.h
    # The offer to install JiNX Companion (docs/companion-store.md)
    companion_offer.cpp companion_offer.h
    companion_offer_logic.cpp companion_offer_logic.h
)

# vma.h is third-party code that does not build warning free
if (NOT MSVC)
    set_source_files_properties(vma_impl.cpp PROPERTIES COMPILE_OPTIONS
        "-Wno-conversion;-Wno-unused-variable;-Wno-unused-parameter;-Wno-missing-field-initializers")
endif()

set_target_properties(jinx_ui PROPERTIES OUTPUT_NAME "JiNX-ui")
# The generated QML type registration has no prior declaration; the repo makes that an error
target_compile_options(jinx_ui PRIVATE -Wno-missing-declarations)
target_link_libraries(jinx_ui PRIVATE Qt6::Quick Qt6::Qml Qt6::Gui Qt6::Concurrent SDL3::SDL3 QuaZip::QuaZip
                      SimpleIni::SimpleIni)
# The games as Steam shortcuts (src/steam_shortcuts)
target_link_libraries(jinx_ui PRIVATE steam_shortcuts steam_shortcuts_art)
target_link_libraries(jinx_ui PRIVATE game_move)
# Portable saves: the game views follow the game's drive (src/save_sync)
target_link_libraries(jinx_ui PRIVATE save_sync)
if (UNIX AND NOT APPLE)
    # These static libraries use each other both ways (qt_common -> input_common, core <->
    # frontend_common, core -> video_core), so the GNU linker scans them as one group
    target_link_libraries(jinx_ui PRIVATE -Wl,--start-group
                          qt_common input_common frontend_common core video_core audio_core network common
                          -Wl,--end-group)
else()
    target_link_libraries(jinx_ui PRIVATE qt_common input_common frontend_common core
                          video_core audio_core network common)
endif()
# vma_impl.cpp compiles the Vulkan Memory Allocator, which is not warning-clean
set_source_files_properties(vma_impl.cpp PROPERTIES COMPILE_OPTIONS
    "-Wno-conversion;-Wno-unused-variable;-Wno-unused-parameter;-Wno-missing-field-initializers")

if (UNIX AND NOT APPLE)
    install(TARGETS jinx_ui)
endif()
