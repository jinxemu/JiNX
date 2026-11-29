// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>

#include <QCoreApplication>

#include "settings_layout.h"

#define T(text) QT_TRANSLATE_NOOP("JinxUiSettings", text)

namespace JinxUi {

const std::vector<LayoutScreen>& SettingsScreens() {
    static const std::vector<LayoutScreen> screens = {
        {"system", T("System"), T("Console, language, speed and the CPU"),
         {
             {T("General"),
              {
                  {"use_docked_mode"},
                  {"use_multi_core"},
                  {"memory_layout_mode"},
                  {"use_speed_limit", T("Limit speed"),
                   T("Holds the game at a top speed. Turn it off to unlock the frame rate.")},
                  {"speed_limit"},
                  {"turbo_speed_limit"},
                  {"slow_speed_limit"},
                  {"sync_core_speed"},
              }},
             {T("Console"),
              {
                  {"device_name"},
                  {"language_index"},
                  {"region_index"},
                  {"time_zone_index"},
                  {"sound_index"},
              }},
             {T("Network"),
              {
                  {"ldn_lan_direct", T("Local wireless play"),
                   T("A game's own local wireless play (Wireless Play, Local Play) finds other "
                     "JiNX devices on the same local network. Nothing to set up.")},
              }},
             {T("CPU"),
              {
                  {"cpu_backend"},
                  {"cpu_accuracy"},
                  {"fast_cpu_time"},
                  {"use_custom_cpu_ticks", T("Custom CPU ticks"),
                   T("Use your own tick count instead of the automatic one.")},
                  {"cpu_ticks"},
              }},
             {T("Unsafe CPU optimizations"),
              {
                  {"cpuopt_unsafe_host_mmu"},
                  {"cpuopt_unsafe_unfuse_fma"},
                  {"cpuopt_unsafe_reduce_fp_error"},
                  {"cpuopt_unsafe_ignore_standard_fpcr"},
                  {"cpuopt_unsafe_inaccurate_nan"},
                  {"cpuopt_unsafe_fastmem_check"},
                  {"cpuopt_unsafe_ignore_global_monitor"},
              },
              T("Unsafe. These trade correctness for speed and can break games. They show only while CPU accuracy is Unsafe.")},
         }},
        {"graphics", T("Graphics"), T("Resolution, filters, frame pacing and shaders"),
         {
             {T("Picture"),
              {
                  {"backend"},
                  {"resolution_setup"},
                  {"scaling_filter"},
                  {"fsr_sharpening_slider"},
                  {"anti_aliasing"},
                  {"aspect_ratio"},
                  {"use_vsync", T("VSync mode"),
                   T("FIFO waits for the screen and never tears. Mailbox keeps the newest frame. "
                     "Immediate shows frames as soon as they are ready and can tear.")},
                  {"frame_pacing_mode"},
                  {"post_shader_enabled"},
              }},
             {T("Quality"),
              {
                  {"max_anisotropy"},
                  {"accelerate_astc"},
                  {"astc_recompression"},
                  {"vram_usage_mode"},
                  {"nvdec_emulation"},
                  {"use_disk_shader_cache"},
                  {"use_asynchronous_shaders"},
                  {"use_vulkan_driver_pipeline_cache"},
              }},
             {T("Advanced"),
              {
                  {"gpu_accuracy"},
                  {"dma_accuracy"},
                  {"gpu_fence_behavior"},
                  {"use_reactive_flushing"},
                  {"sync_memory_operations"},
                  {"async_presentation"},
                  {"force_max_clock"},
                  {"use_video_framerate"},
                  {"barrier_feedback_loops"},
                  {"enable_buffer_history"},
                  {"skip_cpu_inner_invalidation"},
                  {"nce_invalidation_gpu_readback"},
                  {"fast_gpu_time"},
                  {"fix_bloom_effects"},
                  {"enable_compute_pipelines"},
              }},
             {T("GPU unswizzle"),
              {
                  {"gpu_unswizzle_enabled"},
                  {"gpu_unswizzle_texture_size"},
                  {"gpu_unswizzle_stream_size"},
                  {"gpu_unswizzle_chunk_size"},
              }},
             {T("Vulkan extensions"),
              {
                  {"dyna_state"},
                  {"vertex_input_dynamic_state"},
                  {"sample_shading_fraction", T("Sample shading"),
                   T("Runs the fragment shader per sample. Higher is nicer and slower.")},
              }},
             {T("GPU"),
              {
                  {"link:ScreenGpu", T("GPU device and driver"),
                   T("Which Vulkan device renders, and Turnip driver variables.")},
              }},
         }},
        {"audio", T("Audio"), T("Output, devices and volume"),
         {
             {T("Output"),
              {
                  {"output_engine"},
                  {"output_device"},
                  {"input_device"},
              }},
             {T("Volume"),
              {
                  {"volume"},
                  {"audio_muted"},
              }},
         }},
        {"controls", T("Controls"), T("Controllers, button mapping and input profiles"),
         {
             {nullptr,
              {
                  {"link:ScreenControllers", T("Controllers"),
                   T("Players, controller types, Auto-map, buttons and input profiles.")},
              }},
         }},
        {"debug", T("Debug"), T("Logging, dumps and developer options"),
         {
             {T("Logging"),
              {
                  {"log_filter", T("Log filter"), T("Which log messages are written, e.g. *:Info.")},
                  {"flush_line", T("Flush the log on every line"),
                   T("Slower, but nothing is lost if the game crashes.")},
                  {"gpu_log_level", T("GPU log detail"),
                   T("How much the GPU code writes to the log. Off writes nothing.")},
              }},
             {T("Debugger"),
              {
                  {"use_gdbstub", T("Enable the GDB stub"),
                   T("Lets a debugger connect to the game.")},
                  {"gdbstub_port", T("GDB stub port"), nullptr},
              },
              T("For developers. Anyone on your network can connect while it is on.")},
             {T("Homebrew"),
              {
                  {"program_args"},
              }},
             {T("Dumps"),
              {
                  {"dump_exefs", T("Dump ExeFS"), T("Writes the game's executable files to the dump folder.")},
                  {"dump_nso", T("Dump NSO files"), T("Writes the game's modules to the dump folder.")},
              }},
             {T("Graphics debugging"),
              {
                  {"debug", T("Graphics API debugging"),
                   T("Turns on the graphics API's checks. Much slower.")},
                  {"shader_feedback", T("Shader feedback"),
                   T("Logs statistics about the compiled pipeline cache.")},
                  {"disable_shader_loop_safety_checks", T("Disable loop safety checks"),
                   T("Runs shaders without loop changes.")},
                  {"disable_macro_jit", T("Disable macro JIT"),
                   T("Makes games run slower.")},
                  {"disable_macro_hle", T("Disable macro HLE"),
                   T("Makes games run slower.")},
                  {"disable_buffer_reorder", T("Disable buffer reorder"),
                   T("Keeps memory uploads in order so they match their draws. May cost speed.")},
              },
              T("For developers. Most of these slow games down.")},
             {T("Advanced"),
              {
                  {"perform_vulkan_check", T("Check Vulkan at startup"),
                   T("Turn it off if the check causes problems with other programs.")},
                  {"disable_web_applet", T("Disable the web applet"), nullptr},
                  {"enable_all_controllers", T("Allow all controller types"), nullptr},
                  {"use_auto_stub", T("Stub unimplemented services"),
                   T("Lets games continue past services that JiNX does not have yet.")},
                  {"quest_flag", T("Kiosk (Quest) mode"), nullptr},
                  {"use_dev_keys", T("Use dev.keys"), nullptr},
                  {"use_debug_asserts", T("Debug asserts"), nullptr},
              },
              T("For developers. A wrong choice here can stop games from starting.")},
         }},
        {"applets", T("Applets"), T("Built-in system screens: keyboard, player select and more"),
         {
             {T("Applets"),
              {
                  {"cabinet_applet_mode"},
                  {"controller_applet_mode"},
                  {"data_erase_applet_mode"},
                  {"error_applet_mode"},
                  {"net_connect_applet_mode"},
                  {"player_select_applet_mode"},
                  {"swkbd_applet_mode"},
                  {"mii_edit_applet_mode"},
                  {"web_applet_mode"},
                  {"shop_applet_mode"},
                  {"photo_viewer_applet_mode"},
                  {"offline_web_applet_mode"},
                  {"login_share_applet_mode"},
                  {"wifi_web_auth_applet_mode"},
                  {"my_page_applet_mode"},
                  {"enable_overlay"},
              }},
         }},
        {"paths", T("Paths"), T("Game folders and where JiNX keeps its data"),
         {
             {nullptr,
              {
                  {"link:ScreenGameFolders", T("Game folders"),
                   T("Where JiNX looks for games, updates and DLC.")},
              }},
             {T("Data folders"),
              {
                  {"path:nand", T("NAND folder"), T("The emulated console storage: system files and installed content.")},
                  {"path:sdmc", T("SD card folder"), T("The emulated SD card.")},
                  {"path:save", T("Save data folder"), T("Where game saves are kept.")},
                  {"path:load", T("Mods folder"), T("Cheats and mods are loaded from here.")},
                  {"path:dump", T("Dump folder"), T("Where dumped files are written.")},
                  {"ext_content_from_game_dirs", T("Find updates and DLC in game folders"),
                   T("Also look for updates and DLC in the folders that hold your games.")},
              }},
         }},
        // Its own screen (ScreenSteamLibrary.qml): the root list opens it directly
        {"screen:ScreenSteamLibrary", T("Steam library"), T("Your games in Steam, with their art"),
         {
             {nullptr,
              {
                  {"link:ScreenSteamLibrary", T("Steam library"),
                   T("Add your games to Steam's library, each with its title and art.")},
              }},
         }},
    };
    return screens;
}

const RangeOverride* FindRangeOverride(const char* key) {
    // speed_limit: the C++ range is 0-9999, but 0 means nothing and the Android app uses 1-400.
    // Turbo and slow follow it so the three always agree.
    static const RangeOverride overrides[] = {
        {"speed_limit", 1, 400, 5},
        {"turbo_speed_limit", 1, 400, 5},
        {"slow_speed_limit", 1, 400, 5},
        {"volume", 0, 200, 5},
        {"fsr_sharpening_slider", 0, 200, 5},
    };
    for (const RangeOverride& entry : overrides) {
        if (std::strcmp(entry.key, key) == 0) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace JinxUi
