// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

// The move of an install made before the product was renamed to JiNX. Plain C++20 without Qt or
// the rest of common, so its tests build with a plain compiler (src/tests/common/jinx_migration.cpp):
// from src/:
//   c++ -std=c++20 -DMINI_CATCH_MAIN -I. -Isteam_shortcuts/tests/mini_catch
//       common/fs/jinx_migration.cpp tests/common/jinx_migration.cpp -o jm_tests && ./jm_tests
//   (one command line)
// This file and its .cpp are the only places that name the old folders.

namespace Common::FS::JinxMigration {

/// The folder name under each XDG base directory, before and after the rename.
inline constexpr const char* OldDirName = "edinx";
inline constexpr const char* NewDirName = "JiNX";

/// Moves `from` to `to`, which must not exist yet: a rename(), and when that cannot work (another
/// filesystem) file by file, each file removed as soon as its copy is complete, so no second copy
/// of the whole folder is ever kept. Such a move goes through "<to>.moving" and is renamed to `to`
/// at the end, so a move that was stopped half way goes on at the next start. False and `error`
/// when it failed; what was moved stays at the new place.
bool MovePath(const std::filesystem::path& from, const std::filesystem::path& to,
              std::string& error);

/// The same, always file by file (for the tests; MovePath uses it when rename() fails).
bool MoveByFiles(const std::filesystem::path& from, const std::filesystem::path& to,
                 std::string& error);

/// On the first start of JiNX: <base>/edinx -> <base>/JiNX for the data, config and cache base
/// directories, each only when <base>/JiNX does not exist yet. Then, in the new folders:
/// the touch front end's preferences edinx-touch.ini -> JiNX.ini, its log edinx-touch.txt ->
/// JiNX-ui.txt, Qt's own cache folder edinx -> JiNX, and the Steam shortcuts state folder when
/// the data folder itself could not be moved. Never copies, never overwrites. Returns one line
/// for each thing it moved or could not move (empty: nothing to do).
std::vector<std::string> Run(const std::filesystem::path& data_home,
                             const std::filesystem::path& config_home,
                             const std::filesystem::path& cache_home);

} // namespace Common::FS::JinxMigration
