// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <system_error>

#include "content_finder/content_finder.h"
#include "content_finder/internal.h"

namespace Jinx::ContentFinder {

namespace {

/// Emulators whose NAND has JiNX's save layout, in the order a drive's NAND is chosen (Eden
/// first: EmuDeck sets it up today).
constexpr std::string_view kEdenFamily[] = {"eden", "yuzu", "suyu", "citron", "sudachi", "torzu"};

/// The drive `path` is on, symlinks resolved; nullptr for internal storage.
const Drive* DriveOf(const fs::path& path, const std::vector<Drive>& drives) {
    const fs::path real{FolderKey(path)};
    const Drive* best = nullptr;
    for (const auto& d : drives) {
        const fs::path root{FolderKey(d.root)};
        if ((real == root || IsUnder(real, root)) &&
            (!best || d.root.string().size() > best->root.string().size())) {
            best = &d;
        }
    }
    return best;
}

bool SameFolder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) || FolderKey(a) == FolderKey(b);
}

} // namespace

std::vector<SaveRoot> FindSaveRoots(const Env& env, const std::vector<Drive>& drives,
                                    const fs::path& own_nand) {
    std::vector<SaveRoot> out;
    const auto push = [&](const fs::path& nand, std::string emulator, bool own) {
        if (std::any_of(out.begin(), out.end(),
                        [&](const SaveRoot& r) { return SameFolder(r.nand, nand); })) {
            return;
        }
        SaveRoot root{nand, std::move(emulator), "internal storage", {}, {}, own};
        if (const Drive* d = DriveOf(nand, drives)) {
            root.where = d->label;
            root.drive_root = d->root;
            root.drive_uuid = d->uuid;
            root.own = false; // a NAND linked onto a card goes with the card
        }
        out.push_back(std::move(root));
    };
    const auto add = [&](const fs::path& base, const std::vector<std::string_view>& parts,
                         std::string_view emulator) {
        for (const auto& p : ResolveCi(base, parts)) {
            push(p, std::string{emulator}, false);
        }
    };

    if (!own_nand.empty()) {
        push(own_nand, "JiNX", true);
    }
    // Internal: EmuDeck's storage, the XDG data folders, then Flatpaks
    if (!env.home.empty()) {
        for (const auto emu : kEdenFamily) {
            add(env.home, {"Emulation", "storage", emu, "nand"}, emu);
        }
    }
    if (!env.data_home.empty()) {
        for (const auto emu : kEdenFamily) {
            add(env.data_home, {emu, "nand"}, emu);
        }
    }
    if (!env.home.empty()) {
        std::error_code ec;
        std::vector<fs::path> apps;
        for (fs::directory_iterator it{env.home / ".var/app", ec}, end; !ec && it != end;
             it.increment(ec)) {
            apps.push_back(it->path());
        }
        std::sort(apps.begin(), apps.end());
        for (const auto& app : apps) {
            for (const auto emu : kEdenFamily) {
                add(app, {"data", emu, "nand"}, emu);
            }
        }
    }
    // Each drive: EmuDeck's NANDs, then JiNX's own
    for (const auto& d : drives) {
        for (const auto emu : kEdenFamily) {
            add(d.root, {"Emulation", "storage", emu, "nand"}, emu);
        }
        add(d.root, {std::begin(kOwnDriveNand), std::end(kOwnDriveNand)}, "JiNX");
    }
    return out;
}

SaveTarget SaveRootForGame(const fs::path& game_file, const std::vector<SaveRoot>& roots,
                           const std::vector<Drive>& drives, const fs::path& own_nand) {
    const Drive* drive = game_file.empty() ? nullptr : DriveOf(game_file, drives);
    if (drive == nullptr) {
        return SaveTarget{own_nand, "JiNX", "internal storage", false, false};
    }
    const auto on_drive = [&](const SaveRoot& r) {
        return !r.drive_root.empty() && SameFolder(r.drive_root, drive->root);
    };
    // The drive's Eden-family NAND in place (Eden first), so Eden and JiNX share the saves
    for (const auto emu : kEdenFamily) {
        for (const auto& r : roots) {
            if (on_drive(r) && r.emulator == emu) {
                return SaveTarget{r.nand, r.emulator, drive->label, true, false};
            }
        }
    }
    for (const auto& r : roots) {
        if (on_drive(r) && r.emulator == "JiNX") {
            return SaveTarget{r.nand, r.emulator, drive->label, true, false};
        }
    }
    fs::path nand = drive->root;
    for (const auto part : kOwnDriveNand) {
        nand /= fs::path{std::string{part}};
    }
    return SaveTarget{nand, "JiNX", drive->label, true, true};
}

} // namespace Jinx::ContentFinder
