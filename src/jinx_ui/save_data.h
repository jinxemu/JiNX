// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>

#include <QString>
#include <QStringList>

#include "common/common_types.h"
#include "common/uuid.h"
#include "zip_helper.h"

// Save data and user data on disk (spec 2.9, 2.3 and section 4 fixes 1 and 2). Pure file work, no
// dialogs: the Saves singleton asks the user and runs these on a worker thread.
//
// Every save call takes the user it is about (fix 2: never "user 0"). A ZIP holds one folder per
// game, named by its program id (16 hex digits), like Eden's Android app writes and reads them.
namespace JinxUi::SaveData {

struct Outcome {
    bool ok = false;
    bool cancelled = false;
    QString title;
    QString message;
    QString backup; ///< the backup ZIP that was written, if any
};

/// <save dir>/user/save/0000000000000000/<user> (every game's saves of one user).
std::filesystem::path UserRoot(const Common::UUID& user);
/// The folder the emulator opens for this game's account save (SaveDataFactory::GetFullPath):
/// the newer user/save/account/... place when it exists, else the classic one under UserRoot.
std::filesystem::path GamePath(u64 program_id, const Common::UUID& user);

/// Size of every file under `dir` in bytes (0 when it is missing).
u64 DirSize(const std::filesystem::path& dir);
/// True when the game has a save folder with at least one file.
bool HasSave(u64 program_id, const Common::UUID& user);
/// True when the game's save in use is the newer account folder and an older classic one with
/// files is still there (deleting the newer one makes the game use the older one).
bool HasOlderSave(u64 program_id, const Common::UUID& user);
/// Puts back what an import, delete or user data import left when JiNX was killed in the middle
/// (a moved-aside save goes back, or into the backups when its place is taken). Call once at
/// start, before any save action.
void RecoverInterrupted();
/// Number of game folders of a user (both save locations) and their size.
struct Summary {
    int games = 0;
    u64 bytes = 0;
};
Summary UserSummary(const Common::UUID& user);

/// <data>/save-backups, where a save goes before an import or a delete replaces it, as
/// "<program id> <first 8 digits of the profile's save folder> <date>.zip"; the five newest per
/// game and profile are kept.
std::filesystem::path BackupDir();
/// <data>/user-data-backups, where the config folder goes before a user data import.
std::filesystem::path UserDataBackupDir();
/// "2026-11-03 14-05-09": sorts by time and is valid in every file system.
QString DateStamp();
/// A file name made safe for any file system (game titles may hold '/' or ':').
QString SafeFileName(const QString& name);

/// What a save ZIP holds: the program ids (16 hex digits, upper case) of its game folders.
/// Returns an error text, empty on success.
QString Inspect(const QString& zip_path, QStringList& program_ids, u64& bytes);

using Progress = Zip::Progress;

Outcome ExportGame(u64 program_id, const Common::UUID& user, const QString& zip_path,
                   const Progress& progress);
Outcome ExportUser(const Common::UUID& user, const QString& zip_path, const Progress& progress);

/// Fix 1. The game's folder in the ZIP is unpacked to a temporary folder beside the save and
/// checked; only then is the current save zipped to BackupDir() and the two folders swapped
/// (renames). On any failure before the swap the current save is untouched; a failed swap is
/// rolled back. The five newest backups per game are kept.
Outcome ImportGame(u64 program_id, const Common::UUID& user, const QString& zip_path,
                   const Progress& progress);
/// The same for every game folder in the ZIP, one game after the other.
Outcome ImportUser(const Common::UUID& user, const QString& zip_path, const Progress& progress);
/// Zips the save to BackupDir() first, then deletes it. Nothing is deleted when the backup fails.
Outcome DeleteGame(u64 program_id, const Common::UUID& user, const Progress& progress);

/// A ZIP of the config folder (settings, per-game settings, input profiles).
Outcome ExportUserData(const QString& zip_path, const Progress& progress);
/// Backs the config folder up to UserDataBackupDir(), unpacks the ZIP to a temporary folder,
/// checks it holds qt-config.ini, then swaps the folders. Refuses a config folder that is a
/// symlink (shared with another emulator).
Outcome ImportUserData(const QString& zip_path, const Progress& progress);

/// Developer check (`JiNX-ui --check-settings --roundtrip`): export, import, backup and
/// rollback on a scratch user. Returns the problems found.
QStringList SelfCheck();

} // namespace JinxUi::SaveData
