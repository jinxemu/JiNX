// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "common/steam_account.h"
#include "common/uuid.h"

namespace Service::Account {

class ProfileManager;

// One-off migration: moves the saves of chosen titles from an existing profile to a Steam
// account's profile (created if needed), after a tar backup of user/save. Only ever run by hand:
//   JiNX --adopt-profile <steamid64> --from <uuid> [--titles <tid,...>] [--dry-run]

struct AdoptOptions {
    u64 steam_id{};
    std::string from_folder;  ///< Save folder name of the old profile (32 hex digits).
    std::vector<u64> titles;  ///< Empty = every title of the old profile.
    bool dry_run{};
};

struct AdoptMove {
    std::string title;            ///< Title folder name (16 hex digits).
    std::filesystem::path from;
    std::filesystem::path to;
    std::string blocked;          ///< Empty when the move can run, else the reason it is skipped.
};

struct AdoptPlan {
    std::string to_folder;
    std::vector<AdoptMove> moves;
    std::string error;            ///< Set when nothing can run at all.
};

/// True when argv asks for the adopt tool.
bool HasAdoptProfileArg(int argc, char** argv);

/// Parses the adopt arguments. nullopt with `error` set on bad input.
std::optional<AdoptOptions> ParseAdoptProfileArgs(int argc, char** argv, std::string& error);

/// Name of a profile's folder under user/save/0000000000000000 (as the save data factory names it).
std::string SaveFolderName(const Common::UUID& uuid);

/// Works out the moves under `user_save_root` (= <save dir>/user/save/0000000000000000). Never
/// plans to overwrite: a title that already exists in the target is blocked.
AdoptPlan PlanAdopt(const std::filesystem::path& user_save_root, const AdoptOptions& options);

/// Writes a POSIX tar of `directory` (entries prefixed with its folder name) to `tar_path`.
bool WriteTarBackup(const std::filesystem::path& directory, const std::filesystem::path& tar_path,
                    std::string& error);

/// Runs the tool against `save_root` (= <save dir>/user/save), writing the backup into
/// `backup_dir`. Prints the plan and the result to `out`. Returns the process exit code.
int RunAdoptProfile(const AdoptOptions& options, ProfileManager& manager,
                    const std::filesystem::path& save_root, const std::filesystem::path& backup_dir,
                    const Common::Steam::EnvGetter& env, std::ostream& out);

/// Same, with JiNX's configured save and data directories.
int RunAdoptProfile(const AdoptOptions& options, ProfileManager& manager, std::ostream& out);

} // namespace Service::Account
