// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <system_error>

#include "content_finder/content_finder.h"
#include "content_finder/internal.h"

namespace Jinx::ContentFinder {

namespace {

bool IsGameFile(const fs::path& path) {
    const std::string ext = Lower(path.extension().string());
    return ext == ".nsp" || ext == ".xci" || ext == ".nsz" || ext == ".xcz";
}

/// Game files directly in `dir` or in a folder right inside it (a folder per game).
bool HoldsGames(const fs::path& dir) {
    std::error_code ec;
    for (fs::directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
        if (IsGameFile(it->path()) && IsFile(it->path())) {
            return true;
        }
        if (it->is_directory(ec) && !it->is_symlink(ec)) {
            std::error_code ec2;
            for (fs::directory_iterator sub{it->path(), ec2}; !ec2 && sub != end;
                 sub.increment(ec2)) {
                if (IsGameFile(sub->path()) && IsFile(sub->path())) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool SkippedInSearch(const std::string& name) {
    if (name.empty() || name[0] == '.' || name[0] == '$') {
        return true; // hidden, and Windows' $RECYCLE.BIN and the like
    }
    static const char* const system[] = {"system volume information", "lost+found", "lost.dir",
                                         "android", "steamapps", "windows", "program files",
                                         "program files (x86)", "proc", "sys", "dev", "boot",
                                         "efi", "recovery"};
    const std::string lower = Lower(name);
    return std::any_of(std::begin(system), std::end(system),
                       [&](const char* s) { return lower == s; });
}

/// Folder names a search takes when Switch files are in them: game folders, and the folders
/// updates and DLC are often kept in apart from the games (Emulation/storage/switch-content/
/// updates and dlc on some cards). An update or DLC file in a scanned folder is used for its game.
bool IsSwitchFolderName(const std::string& lower) {
    static const char* const names[] = {"switch", "nsp", "xci", "switch-content",
                                        "updates", "update", "dlc", "dlcs"};
    return std::any_of(std::begin(names), std::end(names),
                       [&](const char* n) { return lower == n; });
}

/// Switch files directly in `dir` (not in its subfolders).
bool HoldsGamesDirectly(const fs::path& dir) {
    std::error_code ec;
    for (fs::directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
        if (IsGameFile(it->path()) && IsFile(it->path())) {
            return true;
        }
    }
    return false;
}

/// Folders with Switch files in them, at most `depth` levels below `dir`: any folder that holds
/// them directly, whatever its name (a card may keep updates in "unused updates" or the like),
/// and a folder with a Switch folder name that holds them directly or one folder down.
/// Symlinks are not followed, so a link loop cannot trap the search.
void Search(const fs::path& dir, int depth, std::vector<fs::path>& out) {
    if (depth <= 0) {
        return;
    }
    std::error_code ec;
    std::vector<fs::path> subdirs;
    for (fs::directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (!it->is_directory(ec2) || it->is_symlink(ec2)) {
            continue;
        }
        if (!SkippedInSearch(it->path().filename().string())) {
            subdirs.push_back(it->path());
        }
    }
    std::sort(subdirs.begin(), subdirs.end());
    for (const auto& sub : subdirs) {
        const std::string name = Lower(sub.filename().string());
        if ((IsSwitchFolderName(name) && HoldsGames(sub)) || HoldsGamesDirectly(sub)) {
            out.push_back(sub);
            continue; // scanned with its subfolders anyway
        }
        Search(sub, depth - 1, out);
    }
}

} // namespace

std::vector<AutoFolder> FindGameFolders(const Env& env, const std::vector<Drive>& drives,
                                        int max_depth) {
    std::vector<fs::path> found;
    const auto add = [&found](const fs::path& base, const std::vector<std::string_view>& parts) {
        for (auto& p : ResolveCi(base, parts)) {
            found.push_back(std::move(p));
        }
    };
    if (!env.home.empty()) {
        add(env.home, {"Emulation", "roms", "switch"}); // EmuDeck
        add(env.home, {"retrodeck", "roms", "switch"}); // RetroDECK
        add(env.home, {"Games", "switch"});
        add(env.home, {"Emulation", "storage", "switch-content"}); // updates and DLC apart
    }
    for (const auto& d : drives) {
        add(d.root, {"Emulation", "roms", "switch"});
        add(d.root, {"retrodeck", "roms", "switch"});
        add(d.root, {"roms", "switch"});
        add(d.root, {"switch"});
        add(d.root, {"Emulation", "storage", "switch-content"});
        Search(d.root, max_depth, found);
    }

    // Nested and duplicate folders (also through symlinks: ~/Emulation is often a link to the
    // card) are scanned once, from the outer folder
    std::vector<std::string> keys;
    keys.reserve(found.size());
    for (const auto& p : found) {
        keys.push_back(FolderKey(p));
    }
    std::vector<AutoFolder> out;
    for (std::size_t i = 0; i < found.size(); ++i) {
        bool covered = false;
        for (std::size_t j = 0; j < found.size() && !covered; ++j) {
            if (i == j) {
                continue;
            }
            covered = (keys[i] == keys[j] && j < i) || IsUnder(fs::path{keys[i]}, fs::path{keys[j]});
        }
        if (!covered) {
            out.push_back(AutoFolder{found[i].lexically_normal(), WhereOf(fs::path{keys[i]}, drives),
                                     true});
        }
    }
    return out;
}

std::vector<ScanDir> MergeScanDirs(const std::vector<ScanDir>& manual,
                                   const std::vector<AutoFolder>& found,
                                   const std::set<std::string>& hidden) {
    struct Item {
        ScanDir dir;
        std::string key; ///< empty for built-in entries (SDMC, UserNAND, SysNAND)
    };
    std::vector<Item> all;
    for (const auto& m : manual) {
        const bool built_in = m.path.empty() || fs::path{m.path}.is_relative();
        all.push_back(Item{m, built_in ? std::string{} : FolderKey(m.path)});
    }
    for (const auto& f : found) {
        const std::string key = FolderKey(f.path);
        if (hidden.contains(f.path.lexically_normal().generic_string()) || hidden.contains(key)) {
            continue;
        }
        all.push_back(Item{ScanDir{f.path.generic_string(), f.deep, true}, key});
    }
    std::vector<ScanDir> out;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Item& a = all[i];
        bool covered = false;
        for (std::size_t j = 0; j < all.size() && !covered && !a.key.empty(); ++j) {
            const Item& b = all[j];
            if (i == j || b.key.empty()) {
                continue;
            }
            covered = (a.key == b.key && j < i) || (b.dir.deep && IsUnder(fs::path{a.key}, fs::path{b.key}));
        }
        if (!covered) {
            out.push_back(a.dir);
            // A later copy of the same folder that is scanned deep (a found EmuDeck folder with
            // a folder per game) makes this one deep too
            for (std::size_t j = i + 1; j < all.size() && !a.key.empty(); ++j) {
                out.back().deep = out.back().deep || (all[j].key == a.key && all[j].dir.deep);
            }
        }
    }
    return out;
}

} // namespace Jinx::ContentFinder
