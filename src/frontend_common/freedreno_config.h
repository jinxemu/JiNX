// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "common/common_types.h"

/// Mesa Freedreno / Turnip environment variables (TU_DEBUG, IR3_SHADER_DEBUG, FD_DEV_FEATURES,
/// ...), global or per game. The plain C++ part of Eden's Android `native_freedreno.cpp`, without
/// its JNI wrappers, in the Android layout under the config folder:
///   <config>/freedreno.conf                          the global variables
///   <config>/freedreno_games/<program id>.conf      a game's own variables
/// One `NAME=VALUE` per line, `#` starts a comment. A game's file, when there is one, is used
/// instead of the global file (not merged with it); a game's file with no variables means "none
/// for this game". No file means "use global".
///
/// The game process applies them with setenv at the very start of main(), before anything can
/// load the Vulkan driver (the driver reads most of them once, when it starts).
namespace FrontendCommon::Freedreno {

using Variables = std::map<std::string, std::string>;

/// `--program-id <16 hex digits>` on the game's command line tells the game process which game it
/// is before it has read the file: the touch front end and the --list-games launch args (Steam
/// shortcuts) pass it. The launch-params parser accepts and ignores it.
inline constexpr const char* PROGRAM_ID_ARG = "--program-id";
/// The same through the environment (an older touch front end). Removed after reading it.
inline constexpr const char* PROGRAM_ID_ENV = "JINX_PROGRAM_ID";

std::filesystem::path GlobalFile();
std::filesystem::path GameFile(u64 program_id);

/// The variables in a file. Nothing when the file does not exist or cannot be read. Lines whose
/// name is not a valid variable name are skipped.
std::optional<Variables> Read(const std::filesystem::path& file);
/// Writes the file as a whole: a temporary file next to it, flushed to disk, then renamed over
/// it, so a crash or a full disk keeps the old file. False when it could not be written.
bool Write(const std::filesystem::path& file, const Variables& variables);
/// True when the file is gone afterwards (also when there was none).
bool Remove(const std::filesystem::path& file);

/// Letters, digits and '_', not starting with a digit, at most 128 characters.
bool IsValidName(std::string_view name);
/// One line: no line break and no NUL.
bool IsValidValue(std::string_view value);

/// Variables JiNX itself sets or reads in the game process, so a value here meets JiNX's own.
enum class JinxUse {
    None,
    /// IR3_SHADER_DEBUG: JiNX adds "nopreamble" on Adreno 7xx while turnip_no_preamble is on.
    ShaderDebug,
    /// VK_INSTANCE_LAYERS, VK_LOADER_LAYERS_ENABLE, VK_LOADER_LAYERS_DISABLE: JiNX removes the
    /// Steam VR layer (VK_LAYER_VALVE_fdm_injection) from them after these are applied.
    VulkanLayers,
    /// JINX_KEEP_VR_LAYER=1 turns that removal off.
    KeepVrLayer,
    /// JiNX's own, never taken from these files (PROGRAM_ID_ENV).
    Reserved,
};
JinxUse UsedByJinx(std::string_view name);

enum class Source { None, Global, Game };

struct LaunchVariables {
    Variables variables;
    Source source = Source::None;
    std::filesystem::path file; ///< the file they came from; empty for Source::None
};

/// What a game start uses: the game's own file when it has one (and `global_only` is false),
/// else the global file. Program id 0 means "not known": the global file.
LaunchVariables ForLaunch(u64 program_id, bool global_only);

/// The game process: applies the variables for this start with setenv. Reads the program id from
/// PROGRAM_ID_ARG (or PROGRAM_ID_ENV, which is removed). Without one (a Steam shortcut made before
/// the argument existed) only the global file applies, and LogApplied says so. Call first thing in main(), before any Vulkan call,
/// and before JiNX's own environment fixes (Common::StripSteamVrLayer), so those still apply on
/// top. Logs nothing (the log is not up yet); LogApplied() writes what was done.
void ApplyForGameProcess(int argc, char* argv[], bool global_only);

/// Writes to the log what ApplyForGameProcess did. Does nothing when it did not run.
void LogApplied();

} // namespace FrontendCommon::Freedreno
