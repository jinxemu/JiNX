// SPDX-FileCopyrightText: Copyright 2026 JiNX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <functional>

#include <QString>
#include <QStringList>

namespace JinxUi::ContentInstall {

/// What is on disk now. Cheap: it reads a few directories and does not start the emulator core.
struct DataState {
    bool keys_present = false;   ///< prod.keys exists and the key manager can derive its keys
    bool prod_keys = false;
    bool title_keys = false;
    bool retail_bin = false;
    bool any_keys = false;         ///< any of the three key files exists
    bool keys_shared = false;    ///< the keys are outside JiNX's own folder (a symlink, e.g. Eden's)
    bool firmware_present = false; ///< at least one .nca in <NAND>/system/Contents/registered
    bool firmware_shared = false;  ///< the NAND is outside JiNX's own folder (e.g. Eden's)
    QString keys_where;            ///< the real folder the keys live in
    QString keys_external;         ///< keys read in place from elsewhere (no prod.keys of our own)
    QString nand_where;            ///< the real folder the registered firmware lives in
};

/// `ask_core` false: JiNX's own folders only. The key manager is not asked (its first use looks
/// for keys on every drive), so keys_external stays empty and keys_present means a prod.keys of
/// our own; for the UI thread before the first Library scan.
DataState Inspect(bool ask_core = true);

/// Keys and firmware that already sit on this device in a place other setups use (an EmuDeck
/// "Emulation" folder, Eden's or yuzu's data folder), best first. Empty lists = nothing found.
struct FoundSources {
    QStringList keys_files;     ///< paths of prod.keys files
    QStringList firmware_dirs;  ///< folders with .nca files
};

/// The content finder's places (src/content_finder, the same the core reads keys and firmware
/// from in place): ~/Emulation, RetroDECK and each mounted drive's Emulation folder, then other
/// emulators' data folders. Keys: the most master keys first. A prod.keys must hold key lines and
/// a firmware folder at least ten .nca files. Folders JiNX already uses are skipped.
/// It touches the disk: call it from a worker thread.
FoundSources FindExistingSources();

struct Outcome {
    bool ok = false;
    bool cancelled = false;
    QString title;
    QString message;
    QString version; ///< firmware display version after a good install
};

/// Called with a fraction 0..1, a line of text and whether Cancel is still safe; returns true when
/// the user (or a quit request) asked to stop. It is only honored while can_cancel is true. Calls
/// come from the worker thread.
using ProgressFn = std::function<bool(double fraction, const QString& text, bool can_cancel)>;

/// Puts back a firmware folder that an interrupted install left half swapped, and removes its
/// leftovers. Call before any install, when nothing else touches the NAND (at start).
void RecoverInterrupted();

/// Copies prod.keys (plus title.keys and key_retail.bin from the same folder) into the keys folder
/// with FirmwareManager::InstallKeys, the call the Qt Widgets front end uses. The picked file must
/// be called prod.keys. Writes through a symlinked keys folder; it never replaces the folder. The
/// old key files are backed up first and put back if anything fails. The caller asks the user first.
Outcome InstallKeys(const QString& prod_keys_path);

/// Replaces <NAND>/system/Contents/registered with the .nca files of a firmware ZIP or folder.
/// The new files are copied to a staging folder beside the real registered folder first; the old
/// firmware is only swapped out (two renames) once the copy is complete, and put back if the
/// check afterwards fails. Runs on the calling thread (a worker); the caller asks the user first.
Outcome InstallFirmware(const QString& source, bool is_zip, const ProgressFn& progress);

/// Deletes the installed firmware (the registered folder's contents). The folder stays.
Outcome RemoveFirmware();

} // namespace JinxUi::ContentInstall
