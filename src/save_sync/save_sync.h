// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "content_finder/content_finder.h"

// Portable saves: before a game starts, the newest copy of each of its saves (per profile, in
// any save root: JiNX's NAND, another Eden-family NAND, a card's) is put into the save root the
// game uses (the one on the game's drive). Plain C++20 without Qt or the emulator core.
// Saves are the one thing that cannot be got back, so:
//  - nothing is ever deleted: a replaced copy is first backed up (copied and verified) to
//    <data>/save-backups/<title>/<profile>/<UTC stamp>-<where>/, and then moved aside, not removed,
//    to <root>/.JiNX-sync/replaced/<title>/<profile>/<UTC stamp>/;
//  - sources are only read;
//  - the new copy is written to <root>/.JiNX-sync/tmp-..., verified, and renamed into place, so
//    the game never sees half a save.
namespace Jinx::SaveSync {

namespace fs = std::filesystem;

/// A profile's folder name in the classic layout (user/save/0000000000000000/<this>): 32
/// uppercase hex digits. Device saves (no account) use kDeviceProfile.
inline constexpr char kDeviceProfile[] = "00000000000000000000000000000000";

/// The classic folder name of a profile from its newer-layout name (UUID::RawString: the bytes in
/// order, lowercase); empty when `raw` is not 32 hex digits.
std::string ClassicFromRaw(const std::string& raw);
std::string RawFromClassic(const std::string& classic);

/// user/save/0000000000000000/<profile>/<title>
fs::path ClassicPath(const fs::path& nand, const std::string& profile, uint64_t title_id);
/// user/save/account/<raw uuid>/<title & ~0xFF>/0, or user/save/device/<title & ~0xFF>/0
fs::path NewerPath(const fs::path& nand, const std::string& profile, uint64_t title_id);
/// The folder the emulator uses (SaveDataFactory::GetFullPath): the newer one when it exists.
fs::path EffectivePath(const fs::path& nand, const std::string& profile, uint64_t title_id);

/// The profiles (classic names) with a save folder of `title_id` in `nand`, either layout. Sorted.
std::vector<std::string> ProfilesWithSave(const fs::path& nand, uint64_t title_id);

struct Root {
    fs::path nand;
    std::string label;    ///< "internal storage", "SD card", ...: for backup names and the note
    std::string emulator; ///< "JiNX", "eden", ...: for the list of copies
};

/// Makes `nand` (creating it when needed) and reports whether files can be written there. A
/// read-only card or a folder without write permission is false.
bool PrepareWritable(const fs::path& nand);

struct Options {
    uint64_t title_id = 0;
    Root target;              ///< the root the game will use
    std::vector<Root> roots;  ///< every root to look in (the target may be among them)
    fs::path data_dir;        ///< JiNX's data folder: save-backups/ and save-notes.json
    std::string stamp;        ///< UTC "YYYYMMDDTHHMMSSZ"; empty = now (tests fix it)
};

struct Item {
    enum class Action { Kept, Copied, Failed };
    std::string profile;
    Action action = Action::Kept;
    fs::path from;     ///< the newest copy (Copied, Failed)
    fs::path to;       ///< the target's folder
    fs::path backup;   ///< the verified backup of the replaced copy (empty: there was none)
    fs::path replaced; ///< where the replaced copy was moved aside (empty: there was none)
    std::string error;
};

struct Result {
    std::vector<Item> items;
    int Copied() const;
    int Failed() const;
};

/// Copies time differences up to this are ignored: FAT keeps file times to 2 seconds, so a copy
/// on an SD card can look a moment older than its source.
inline constexpr int kTimeSlackSeconds = 3;

/// For each profile with a save of `title_id` in any root: when the newest copy (latest file
/// write in the folder) is not the target's and is newer, back up the target's copy, then put
/// the newest in its place. Writes a line to <data>/save-notes.json per copy or failure.
Result Sync(const Options& options);

/// The copy of one profile's save the game uses at its next start (after Sync): the newest as
/// Sync picks it, else the target's own. nullopt: there is no save. Writes nothing.
struct InUse {
    fs::path path;
    Root root;
    bool in_target = false;
};
/// With `data_dir`, a pin (ApplyChosen) keeps the target's copy in use.
std::optional<InUse> CopyInUse(uint64_t title_id, const std::string& profile, const Root& target,
                               const std::vector<Root>& roots, const fs::path& data_dir = {});

/// Whether `dir` exists and files can be written in it (nothing is created).
bool IsWritable(const fs::path& dir);

/// The save root a game uses (ContentFinder::SaveRootForGame) and every root a copy may be in.
struct Place {
    Root target;
    std::vector<Root> roots;
    bool on_drive = false;
    bool create = false; ///< the target does not exist yet
};
Place FindPlace(const fs::path& game_file, const fs::path& own_nand,
                const ContentFinder::Env& env, const std::vector<ContentFinder::Drive>& drives);
/// The place with `own_nand` as the target when the drive's root cannot be used. `make` (the
/// game runner): the root is created when missing. Without (the UI): a root not made yet is
/// one the game has not used, so its saves are still in `own_nand`; nothing is created.
Place UsablePlace(Place place, const fs::path& own_nand, bool make);

/// Sets the time of every file in `dir` to now: an imported save is the newest copy, so the
/// next start keeps it rather than an older-looking copy elsewhere.
void MarkNewest(const fs::path& dir);

/// The lines of save-notes.json after byte `from` (only whole lines), and where they end.
struct Note {
    std::string time, title, profile, result, from_where, to_where, from, to, backup, replaced,
        error;
};
struct NotesRead {
    std::vector<Note> notes;
    std::uint64_t end = 0; ///< store as "seen up to"; pass back as `from` next time
};
NotesRead ReadNotes(const fs::path& file, std::uint64_t from);

// ---- A save the user chooses ----

/// A hash of a save folder's file names, sizes and bytes (0: cannot be read).
uint64_t ContentHash(const fs::path& dir);

/// <data>/save-pins.json, one line per pin: the save the user chose for a title and profile on a
/// root. Sync keeps that copy, even when other copies are newer, while its content hash is
/// unchanged; once the game writes to it the pin is dropped and the newest rule applies again.
struct Pin {
    std::string title, profile;
    fs::path root;
    std::string hash, time;
};
std::vector<Pin> ReadPins(const fs::path& data_dir);
bool WritePins(const fs::path& data_dir, const std::vector<Pin>& pins);

/// One copy of a game's save found on the device.
struct Candidate {
    enum class Kind {
        Save,      ///< in a save root, where an emulator uses it
        Replaced,  ///< moved aside by Sync (<root>/.JiNX-sync/replaced/...)
        Backup,    ///< Sync's backup folder (<data>/save-backups/<title>/<profile>/...)
        BackupZip, ///< the save views' backup ZIP (<data>/save-backups/<title> <tag> <date>.zip)
    };
    Kind kind = Kind::Save;
    fs::path path;
    std::string where;    ///< the root's label, or "backup"
    std::string emulator; ///< "JiNX", "eden", ... (empty for backups)
    std::string profile;  ///< classic folder name; for a ZIP the 8 digits its name gives
    std::string profile_name; ///< the user name an emulator's profile file gives it (Eden's), if any
    bool other_profile = false;
    bool in_use = false;  ///< the copy the game uses (CopyInUse)
    std::size_t files = 0; ///< 0 for a ZIP (the front end reads it)
    uint64_t bytes = 0;    ///< for a ZIP: the ZIP's size
    fs::file_time_type newest{}; ///< last file write; for a ZIP: when it was written
    int64_t newest_unix = 0;     ///< the same in seconds since 1970 (UTC), for display
};

/// The profiles an emulator's NAND knows: <nand>/system/save/8000000000000010/su/avators/
/// profiles.dat (the acc service's file: 0x10 bytes, then 8 entries of 0xC8, each a UUID and a
/// 0x20-byte user name at 0x28), as classic save folder name -> user name. Empty when the file
/// is missing or short. Reads only.
std::map<std::string, std::string> ReadProfileNames(const fs::path& nand);

/// Every copy of `title_id`'s save on the device: each save root (every profile, labeled), the
/// copies Sync moved aside, and JiNX's backups. The one in use first, then this profile's, newest
/// first. Copies without files are left out. Reads only.
std::vector<Candidate> ListCopies(uint64_t title_id, const std::string& profile, const Place& place,
                                  const fs::path& data_dir);

struct ChosenResult {
    bool ok = false;
    std::string error;
    fs::path to;       ///< the game's save folder
    fs::path backup;   ///< the verified backup of the save that was there
    fs::path replaced; ///< where that save was moved aside (kept)
};

/// Puts the folder `source` in place as `profile`'s save of `title_id` in `target`, with Sync's
/// safety: the save there is backed up (verified) and moved aside, never removed; `source` is
/// only read. Then marks the files newest and pins them (the chosen save wins over newer copies
/// until the game writes to it).
ChosenResult ApplyChosen(uint64_t title_id, const std::string& profile, const Root& target,
                         const fs::path& source, const fs::path& data_dir,
                         const std::string& stamp = {});

// ---- Deleting chosen copies ----

/// Writes a backup of the save folder `copy` (the front end zips it into the backup folder) and
/// sets `written`. Returns an error text, empty on success.
using BackupCopy = std::function<std::string(const Candidate& copy, fs::path& written)>;

struct DeletedItem {
    fs::path path;
    Candidate::Kind kind = Candidate::Kind::Save;
    std::string where; ///< as listed
    bool ok = false;
    std::string error;
    fs::path backup; ///< the backup made before a save was removed
};

struct DeleteResult {
    std::vector<DeletedItem> items;
    bool in_use_deleted = false;
    std::optional<InUse> next_in_use; ///< what the next start uses after the deletes
    int Removed() const;
    int Failed() const;
};

/// Removes exactly the copies in `checked`, each of which must be one ListCopies lists now for
/// this title and profile (anything else is refused and left alone). A save copy (Save,
/// Replaced) is backed up first through `backup`, and stays when that fails; a backup (Backup
/// folder, BackupZip) is removed for good. Pins pointing at a removed copy are dropped. Nothing
/// else is touched: no pruning of other backups.
DeleteResult DeleteCopies(uint64_t title_id, const std::string& profile, const Place& place,
                          const fs::path& data_dir, const std::vector<fs::path>& checked,
                          const BackupCopy& backup);

/// "<count> copied, <count> failed: ..." for the log.
std::string Describe(const Result& result);

} // namespace Jinx::SaveSync
