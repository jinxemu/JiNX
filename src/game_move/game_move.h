// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "content_finder/content_finder.h"

// Game settings > Move: a game, with its update and DLC files, to another storage (internal
// storage, the SD card, another drive) or into the standard folder of the storage it is on.
// Plain C++20 without Qt or the emulator core, so the rules and the move itself are unit-tested
// anywhere. Reading a container's title ids needs the core: callers pass it in (Identify).
// The move never leaves two copies of a file behind: a copied file's source goes as soon as the
// copy is verified, and a failure or a cancel puts everything moved so far back.
namespace Jinx::GameMove {

namespace fs = std::filesystem;

// ---- Which files belong to a title ----

/// The title id every program, update and DLC of one game shares (the core's GetBaseTitleID).
constexpr uint64_t BaseTitleId(uint64_t id) {
    return id & ~uint64_t{0x1FFF};
}

/// An update (base | 0x800) or a DLC (base + 0x1000 + n), not a program.
constexpr bool IsAddOnTitle(uint64_t id) {
    return (id & 0x1FFF) >= 0x800;
}

/// .nsp, .xci, .nsz or .xcz, in any case.
bool IsContainer(const fs::path& path);

/// 16 hex digits; nullopt for anything else.
std::optional<uint64_t> ParseTitleId(std::string_view hex);

/// The title id a file name gives in brackets, as dumping tools name files
/// ("Game [0100ABCD12340800][v65536].nsp"); nullopt when it gives none.
std::optional<uint64_t> NameTitleId(std::string_view file_name);

/// The title ids of a container's content (what the emulator files it under); empty when it
/// cannot be read (no keys, NSZ / XCZ, a broken file).
using Identify = std::function<std::vector<uint64_t>(const fs::path&)>;

/// The title ids of `file`: what `identify` reads, else the one its name gives, else none.
std::vector<uint64_t> TitleIdsOf(const fs::path& file, const Identify& identify);

/// Every container below `dirs` (recursive; symlinks are not followed), each once, sorted.
std::vector<fs::path> ListContainers(const std::vector<fs::path>& dirs,
                                     const std::atomic_bool* cancel = nullptr);

/// The update and DLC files of `title_id` among `candidates`: containers whose every title id is
/// an update or a DLC of that game. A file whose name names another game is not even read; one
/// whose ids are not known is left out (never a file that is not clearly this game's). Another
/// copy of the game itself is not an add-on and is left out too.
std::vector<fs::path> AddOnFiles(const std::vector<fs::path>& candidates, uint64_t title_id,
                                 const Identify& identify);

// ---- The game, and where it can go ----

/// Why a game cannot be moved.
enum class Refusal {
    None,
    Link,         ///< the game's file is a symlink (moving it would move the link, not the game)
    SharedFolder, ///< an unpacked game whose folder holds other things too
};

struct GameItem {
    fs::path file;       ///< the game's file, in its real folder (symlinked folders resolved)
    fs::path item;       ///< what moves for the game: `file`, or the game's own folder
    bool folder = false; ///< `item` is the game's own folder, moved as one
    Refusal refusal = Refusal::None;
};

/// What moves for the game. Its folder moves as one only when it is the game's own: strictly
/// inside one of the Library's game folders (`scan_roots`), never a games folder itself, a folder
/// holding one, or one of `never` (home, drive roots, standard folders) or a folder above them;
/// and everything in it is the game's: its containers (its updates and DLC too) and an unpacked
/// game's exefs and romfs right inside it. Any other file (a cover or a note too: the user's,
/// not the game's), a symlink, a FIFO or device, a file that cannot be told apart, or another
/// game's folder layout keeps the folder in place; then only the game's file moves. An unpacked game (exefs/main) is its folder or nothing (SharedFolder).
GameItem FindGameItem(const fs::path& game_file, uint64_t title_id,
                      const std::vector<fs::path>& scan_roots, const Identify& identify,
                      const std::vector<fs::path>& never = {});

struct Storage {
    std::string label;     ///< "internal storage", "SD card" or the drive's name
    fs::path root;         ///< the home folder on internal storage, else the drive's root
    bool internal = false;
};

/// Internal storage (when `home` is known) first, then SD cards, then the other drives by
/// label. Two drives with the same label get their folder's name after it.
std::vector<Storage> Storages(const fs::path& home,
                              const std::vector<ContentFinder::Drive>& drives);

/// <root>/Emulation/roms/switch, the EmuDeck layout; a folder that exists in another case
/// ("emulation/ROMS/Switch") is used as it is.
fs::path StandardFolder(const Storage& storage);

/// The storage that holds `path` (symlinks resolved, so ~/Emulation linked to the card is on
/// the card): the drive with the longest root, else internal storage. -1 when none fits.
int StorageIndexOf(const fs::path& path, const std::vector<Storage>& storages);

struct Choice {
    std::string text;          ///< "Move to SD card", "Move to the standard folder"
    std::size_t storage = 0;   ///< index into the storages
    bool same_storage = false; ///< into the standard folder of the storage the game is on
    fs::path folder;           ///< where the game goes
};

/// "Move to internal storage" / "Move to SD card" / "Move to <drive>" for every storage the game
/// is not on, then "Move to the standard folder" when the game is outside it on its own storage.
/// A storage whose standard folder is on another storage (a link) is left out.
std::vector<Choice> Choices(const GameItem& game, const std::vector<Storage>& storages);

// ---- The plan ----

struct Item {
    fs::path from;
    fs::path to;
    bool folder = false;
    bool game = false;    ///< the game's file or folder
    bool replace = false; ///< the user chose Replace for a file already there
    uint64_t bytes = 0;
};

struct Plan {
    std::vector<Item> items; ///< add-ons first (smallest first), the game last
    fs::path folder;         ///< where everything goes
    fs::path new_game_file;
    uint64_t bytes = 0;
};

/// The moves for `game` and its add-on files into `folder`. The layout around the game stays:
/// an add-on file below the game's folder keeps its path from there (updates/, dlc/ stay
/// subfolders); one elsewhere keeps its folder when that is called update(s), dlc or aoc, else
/// goes next to the game. Files already in `folder` and files inside the game's own folder (they
/// move with it) are not listed. Two files that would get the same name get "name (2)".
Plan MakePlan(const GameItem& game, const std::vector<fs::path>& add_ons, const fs::path& folder);

/// The items whose target already exists.
std::vector<std::size_t> Clashes(const Plan& plan);

enum class ClashChoice { Replace, KeepBoth };

/// Keep both: clashing items get a free name ("name (2).nsp", "Folder (2)"); new_game_file
/// follows. Replace: clashing files replace what is there; the old file is deleted only after
/// the new one is in place and checked, and only once the whole move is done. A folder is never
/// replaced (it may hold other things): it always gets a free name.
void ResolveClashes(Plan& plan, ClashChoice choice);

/// The bytes the destination needs free for `bytes` to be copied: a margin of 1% and at least
/// 256 MiB stays free.
uint64_t SpaceNeeded(uint64_t bytes);

/// Paths (and paths inside folders) of `paths` that another process has open, from
/// <proc>/<pid>/fd. The process `self_pid` is left out; processes that cannot be looked into are
/// skipped. Empty where there is no such folder.
std::vector<fs::path> OpenElsewhere(const std::vector<fs::path>& paths, const fs::path& proc,
                                    int self_pid);

/// `path` after the moves: the target of a moved file, or the same place inside a moved folder;
/// nullopt when no move touches it.
std::optional<fs::path> MovedPath(const fs::path& path,
                                  const std::vector<std::pair<fs::path, fs::path>>& moves);

// ---- The move ----

/// XXH64 of a stream, to check that a copy reads back as the source did.
class Xxh64 {
public:
    explicit Xxh64(uint64_t seed = 0);
    void Update(const void* data, std::size_t size);
    uint64_t Digest() const;

private:
    uint64_t v[4];
    uint64_t total = 0;
    unsigned char buffer[32];
    std::size_t buffered = 0;
    uint64_t seed_;
};

struct Progress {
    uint64_t done = 0;  ///< bytes copied (renames count as nothing)
    uint64_t total = 0; ///< bytes to copy
    std::size_t item = 0;
    std::size_t items = 0;
    fs::path file;
    bool undoing = false; ///< putting things back after a failure or a cancel
};

struct Options {
    const std::atomic_bool* cancel = nullptr;
    std::function<void(const Progress&)> progress;
    /// Tests: copy even on one file system.
    bool force_copy = false;
    /// Tests: true makes that step fail for that path ("write", "fsync", "verify", "rename",
    /// "remove", "mkdir", "dirsync"; "dirsync-unsupported" makes a folder fsync return EINVAL; "exdev"
    /// makes a rename fail as across file systems).
    std::function<bool(std::string_view step, const fs::path& path)> fail;
    /// Where the move journal goes (written before every step, removed at the end); none when
    /// empty. RecoverJournal finishes or undoes a move that a crash or a kill cut short. A
    /// journal already there (another move's) stops the move: Error::JournalExists.
    fs::path journal;
    /// The drives mounted now (ContentFinder::FindDrives): the journal names the ones the move
    /// touches, by root and file system UUID.
    std::vector<ContentFinder::Drive> drives;
    /// Free bytes of the file system of a folder; fs::space by default (tests set it).
    std::function<std::optional<uint64_t>(const fs::path&)> free_space;
    std::size_t chunk = std::size_t{4} << 20;
};

enum class Error {
    None,
    Cancelled,
    Missing,     ///< a source is gone
    NotWritable, ///< a source folder cannot be changed (the source could not be removed)
    Symlink,     ///< a source is a symlink, or a game folder holds one
    NotRegular,  ///< a source is a FIFO, socket or device, or a game folder holds one
    NoSpace,     ///< not enough free space (needed / available)
    Exists,      ///< a target exists and was not to be replaced
    Io,          ///< a read, write, check or rename failed (detail says which)
    JournalExists, ///< another move's journal is there: recover it first
};

struct Result {
    Error error = Error::None;
    fs::path path;      ///< the file it is about
    std::string detail; ///< the system's words ("No space left on device")
    uint64_t needed = 0;
    uint64_t available = 0;
    /// After a failure: files that could not be put back. Each is complete at its new place.
    std::vector<fs::path> stranded;
    /// After a failure: files at a target that are not this move's copy, so they were kept.
    std::vector<fs::path> leftovers;

    bool ok() const {
        return error == Error::None;
    }
};

/// Whether `a` and the nearest existing folder of `b` (links followed) are on one file system.
/// A rename can still fail with EXDEV (bind mounts); the move then copies.
bool SameFileSystem(const fs::path& a, const fs::path& b);

/// Renames without ever replacing: renameat2(RENAME_NOREPLACE) on Linux, renamex_np(RENAME_EXCL)
/// on macOS, else link + unlink for a file; EEXIST when `to` exists. 0 or -1 with errno.
int RenameNoReplace(const fs::path& from, const fs::path& to);

/// Moves everything in `plan`. On one file system a rename; across file systems each file is
/// copied under a temporary name, synced, read back and checked (size and XXH64), renamed into
/// place, and only then its source is deleted. Replaced files are set aside until the end. On a
/// failure or a cancel the partial file is deleted and every file moved so far goes back, so the
/// source is as it was. Folders this created are removed again when empty.
Result Execute(const Plan& plan, const Options& options = {});

struct MissingStorage {
    std::string label; ///< "SD card", a drive's name
    fs::path root;     ///< where it was mounted
    std::string uuid;  ///< its file system UUID, empty when not known
};

struct Recovery {
    bool found = false;    ///< a journal was there
    bool finished = false; ///< the move had completed; only its leftovers were removed
    /// A drive the move touched is out, or another one is in its place: nothing was touched and
    /// the journal stays, for the next try once `missing` is back.
    bool pending = false;
    std::vector<MissingStorage> missing;
    Result result; ///< stranded files (not put back) and leftovers (kept, not this move's)

    /// Nothing is left to do or to tell.
    bool complete() const {
        return !pending && result.stranded.empty() && result.leftovers.empty();
    }
};

/// A journal left by a move that did not end (a crash, a kill, a power cut): a move that had
/// completed is finished (the replaced files and temporary files go); any other is put back
/// file by file as far as it went, judged by what is on disk. The journal is removed then.
/// First every drive the journal names must be mounted at its place with its UUID (`drives`,
/// FindDrives); when one is not, nothing is touched and the journal stays (pending).
Recovery RecoverJournal(const fs::path& journal,
                        const std::vector<ContentFinder::Drive>& drives = {});

/// The sources and targets a journal's steps name (for the lock a recovery holds).
std::vector<fs::path> JournalPaths(const fs::path& journal);

// ---- The move lock ----

/// <$XDG_DATA_HOME or ~/.local/share>/JiNX/game-move: the move journal ("journal") and the move
/// lock ("lock") live here together, so every JiNX process of the user finds both. Empty when
/// there is no home.
fs::path DefaultMoveDir();

/// flock(LOCK_EX) on the move lock file, held for a whole move or recovery. One holder at a
/// time; the kernel drops it when the process dies, so a crash never leaves it held.
class MoveFlock {
public:
    explicit MoveFlock(fs::path file);
    ~MoveFlock();
    MoveFlock(const MoveFlock&) = delete;
    MoveFlock& operator=(const MoveFlock&) = delete;

    /// False when another process (or another MoveFlock) holds it.
    bool TryLock();
    void Unlock();

private:
    fs::path file;
    int fd = -1;
};

/// Whether any process holds the move lock now.
bool MoveFlockHeld(const fs::path& lock_file);

/// What the game runner reads while a move or recovery runs: which game and which files.
struct MoveLock {
    std::string title_id;        ///< 16 hex digits, empty when not known
    std::vector<fs::path> paths; ///< the files and folders being moved, and their targets
};

/// The info file: $XDG_RUNTIME_DIR/JiNX/move.lock, else <TMPDIR or /tmp>/run-<uid>/JiNX/move.lock.
fs::path DefaultLockPath();

/// Writes the info file (whole, never half), for the holder of the move lock.
bool WriteLockInfo(const fs::path& info, const MoveLock& lock);

/// The info, when the move lock (`lock_file`) is held; nullopt when no move or recovery runs,
/// whatever an old info file says.
std::optional<MoveLock> ReadLock(const fs::path& info, const fs::path& lock_file);

void RemoveLockInfo(const fs::path& info);

/// The info is about this game: the same title (base id) or `file` is one of its paths or
/// inside one.
bool LockBlocks(const MoveLock& lock, std::string_view title_id, const fs::path& file);

} // namespace Jinx::GameMove
