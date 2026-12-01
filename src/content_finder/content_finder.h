// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Finds Switch games, keys and firmware where other setups keep them (EmuDeck, RetroDECK, other
// emulators' data folders, any mounted drive), so JiNX can use them in place: nothing is copied
// or moved, and nothing is written. Plain C++20 without Qt or the emulator core, so the core, the
// front ends and `--list-games` all use the same rules, and the tests run anywhere.
// Folder names are matched case-insensitively. Symlinks are followed for the known places, never
// while searching a drive.
namespace Jinx::ContentFinder {

namespace fs = std::filesystem;

/// Where to look. ProcessEnv() fills it from the running process; tests make their own.
struct Env {
    fs::path home;
    fs::path data_home;   ///< $XDG_DATA_HOME, else ~/.local/share
    fs::path config_home; ///< $XDG_CONFIG_HOME, else ~/.config
    std::string user;
    std::string mountinfo; ///< the text of /proc/self/mountinfo
    /// Drives are mounts below one of these (/run/media/<user>, /run/media, /media/<user>,
    /// /media, /mnt).
    std::vector<fs::path> mount_bases;
    /// /dev/disk/by-uuid: a link per file system, named by its UUID (udev, every distro).
    fs::path by_uuid_dir;
};

/// The running process's places. Empty (nothing is found) on systems other than desktop Linux.
Env ProcessEnv();

/// /run/media/<user>, /run/media, /media/<user>, /media and /mnt: the folders desktop
/// automounters (udisks), SteamOS and hand-made fstab entries mount drives in.
std::vector<fs::path> DefaultMountBases(const std::string& user);

struct Mount {
    fs::path root;
    std::string fs_type;
    std::string source;  ///< the device, e.g. /dev/mmcblk0p1
    std::string dev;     ///< major:minor of the file system
    std::string fs_root; ///< the folder of that file system mounted here ("/" for a whole drive)
};

/// The lines of /proc/self/mountinfo (octal escapes like \040 decoded).
std::vector<Mount> ParseMountInfo(std::string_view text);

/// Network and FUSE-over-network file systems, which can block when the server is gone.
bool IsNetworkFs(std::string_view type);

struct Drive {
    fs::path root;
    std::string label; ///< "SD card" for an SD card, else the mount folder's name
    std::string uuid;  ///< the file system's UUID (by_uuid_dir); empty when not known
};

/// Every mounted drive below a mount base, sorted by path. Of the mounts on one folder only the
/// top one counts; automount points (autofs) and network file systems are left out, so nothing
/// here can wait for a server. The same file system mounted twice (a bind mount, an fstab entry
/// next to the automounter's) is one drive, at the first mount base in `mount_bases` order.
/// Reads only the mount table and by_uuid_dir, never the drives.
std::vector<Drive> FindDrives(const Env& env);

/// Whether two drive lists name the same drives (folder, UUID and label): a mount table change
/// that is not about drives (an AppImage or portal mount, a loop device) leaves them equal.
bool SameDrives(const std::vector<Drive>& a, const std::vector<Drive>& b);

/// A name for a folder or file that survives a drive mounted at another folder:
/// "uuid:<UUID>/<path on the drive>" on a drive with a known UUID, else the absolute path.
std::string StableId(const fs::path& path, const std::vector<Drive>& drives);

/// The path a StableId names with the drives mounted now; nullopt when its drive is not here.
/// An absolute path (internal storage, or an older entry) is returned as it is.
std::optional<fs::path> ResolveStableId(std::string_view id, const std::vector<Drive>& drives);

/// "SD card, Emulation/bios/eden/keys", "<drive>, <path>" or "internal storage, ~/<path>":
/// where a found thing is, for status lines.
std::string DescribeLocation(const fs::path& path, const Env& env, const std::vector<Drive>& drives);

/// Every existing folder `base`/parts[0]/parts[1]/..., each name matched case-insensitively
/// (so "Switch" and "switch" both match "switch"). Sorted by path.
std::vector<fs::path> ResolveCi(const fs::path& base, const std::vector<std::string_view>& parts);

/// For comparing folders: the path with symlinks resolved, as far as it exists.
std::string FolderKey(const fs::path& path);

// ---- Games ----

struct AutoFolder {
    fs::path path;
    std::string where; ///< "SD card", a drive's name or "internal storage"
    bool deep = true;  ///< also the folders inside it (EmuDeck users keep a folder per game)
};

/// The game folders of the known layouts, internal and on every drive, and of a bounded
/// search of each drive: any folder with .nsp/.xci/.nsz/.xcz files directly in it, whatever its
/// name, and folders called switch, nsp, xci, switch-content, updates, update, dlc or dlcs with
/// them in it or one folder down, at most `max_depth` levels below the drive's root; hidden and
/// system folders are skipped. Nested and duplicate folders are collapsed. When a game has more
/// than one update in these folders, the newest one is used.
std::vector<AutoFolder> FindGameFolders(const Env& env, const std::vector<Drive>& drives,
                                        int max_depth = 6);

struct ScanDir {
    std::string path;
    bool deep = false;
    bool automatic = false;
};

/// The folders to scan: the user's own (`manual`, in their order, built-in entries such as SDMC
/// passed through) and the found ones that are not hidden. A folder is scanned once: one equal
/// to an earlier one, or inside a deep-scanned one, is left out (also a user's folder inside a
/// found one; it stays in the user's list).
std::vector<ScanDir> MergeScanDirs(const std::vector<ScanDir>& manual,
                                   const std::vector<AutoFolder>& found,
                                   const std::set<std::string>& hidden);

// ---- Keys ----

/// The number of distinct master_key_XX entries in a prod.keys text; -1 when the text holds no
/// `name = hex` key line at all (not a keys file).
int CountMasterKeys(std::string_view text);

struct KeySet {
    fs::path dir;
    fs::path prod_keys;
    fs::path title_keys; ///< empty when the folder has none
    int master_keys = 0;
    bool complete = false; ///< KeysComplete: games can be opened with it
};

/// Whether a prod.keys text can open games: a non-zero header_key, and a non-zero
/// key_area_key_application_00 or master_key_00 (what the core needs before deriving the rest).
bool KeysComplete(std::string_view text);

/// Every folder in a known place with a prod.keys that parses as keys: complete sets first, then
/// the most master keys (newest firmware), then in place order: internal before drives.
std::vector<KeySet> FindKeySets(const Env& env, const std::vector<Drive>& drives);

/// The keys JiNX loads in place of its own: none when JiNX's own keys folder has a prod.keys
/// that parses (the user's own keys win), else the best complete set found outside that folder.
std::optional<KeySet> ChooseKeys(const Env& env, const std::vector<Drive>& drives,
                                 const fs::path& own_keys_dir);

// ---- Firmware ----

struct FirmwareFound {
    std::vector<fs::path> dirs; ///< folders of registered NCAs (at least ten), in place order
    std::vector<fs::path> zips; ///< firmware ZIPs, which are not used (unpacking duplicates)
};

/// Firmware in the known places: <Emulation>/bios/<emulator>/firmware, EmuDeck's
/// <Emulation>/storage/<emulator>/nand/system/Contents/registered, RetroDECK's
/// bios/switch/firmware, other emulators' nand/system/Contents/registered and Ryujinx's
/// bis/system/Contents/registered. `own_registered` (JiNX's NAND) is left out.
FirmwareFound FindFirmware(const Env& env, const std::vector<Drive>& drives,
                           const fs::path& own_registered);

/// Whether found firmware in `dir` may be used while the game `game_file` runs: it is on internal
/// storage, or on the game's own drive (taking that out ends the game anyway). Firmware on
/// another drive is not: pulling that card mid-game would break applets and system archives.
bool FirmwareSafeWhilePlaying(const fs::path& dir, const fs::path& game_file,
                              const std::vector<Drive>& drives);

// ---- Saves ----

/// A NAND folder that holds (or can hold) user saves in the yuzu layout (user/save/...): JiNX's
/// own, another Eden-family emulator's (Eden, yuzu, suyu, citron, sudachi, torzu) at home, in
/// EmuDeck's Emulation/storage or in a Flatpak, and the ones on each drive.
struct SaveRoot {
    fs::path nand;
    std::string emulator;  ///< "JiNX", "eden", "yuzu", ... (lowercase folder name for others)
    std::string where;     ///< "internal storage" or the drive's label
    fs::path drive_root;   ///< the drive it is on (symlinks resolved); empty on internal storage
    std::string drive_uuid;
    bool own = false;      ///< JiNX's own NAND on internal storage
};

/// JiNX's own NAND on a drive, created there when the drive has no Eden-family NAND.
inline constexpr std::string_view kOwnDriveNand[] = {"Emulation", "storage", "JiNX", "nand"};

/// Every save root: `own_nand` first (also when it holds no saves yet), then the other internal
/// ones, then each drive's <drive>/Emulation/storage/<emulator>/nand (EmuDeck) and JiNX's own
/// <drive>/Emulation/storage/JiNX/nand. A folder reached twice (~/Emulation is often a link to
/// the card) counts once; its drive is the one it really is on. Nothing is written.
std::vector<SaveRoot> FindSaveRoots(const Env& env, const std::vector<Drive>& drives,
                                    const fs::path& own_nand);

struct SaveTarget {
    fs::path nand;
    std::string emulator;
    std::string where;
    bool on_drive = false;
    bool create = false; ///< JiNX's own NAND on the game's drive, not there yet
};

/// Where the saves of the game `game_file` live (the game's saves stay with the game): the
/// game's drive's Eden-family NAND (Eden first) when it has one, else JiNX's own NAND on that
/// drive (create = true when it does not exist yet); `own_nand` for a game on internal storage.
SaveTarget SaveRootForGame(const fs::path& game_file, const std::vector<SaveRoot>& roots,
                           const std::vector<Drive>& drives, const fs::path& own_nand);

} // namespace Jinx::ContentFinder
