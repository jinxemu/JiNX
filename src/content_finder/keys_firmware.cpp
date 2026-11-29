// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <system_error>

#include "content_finder/content_finder.h"
#include "content_finder/internal.h"

namespace Jinx::ContentFinder {

namespace {

/// Other emulators that keep a yuzu-style data folder (<data>/<name>/keys, .../nand).
constexpr std::string_view kYuzuLike[] = {"eden", "yuzu", "suyu", "citron", "sudachi", "torzu"};

std::string Trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = s.find_last_not_of(" \t\r");
    return std::string{s.substr(first, last - first + 1)};
}

bool IsHex(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); });
}

std::string ReadSmall(const fs::path& path) {
    constexpr std::size_t kMax = 1024 * 1024; // a prod.keys is a few KiB
    std::ifstream file{path, std::ios::binary};
    std::string out;
    out.resize(kMax);
    file.read(out.data(), static_cast<std::streamsize>(kMax));
    out.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, file.gcount())));
    return out;
}

void AddUnique(std::vector<fs::path>& list, const fs::path& p) {
    if (std::find(list.begin(), list.end(), p) == list.end()) {
        list.push_back(p);
    }
}

/// The Flatpak data folders of other emulators: ~/.var/app/<app>/data/<name> (yuzu-like) and
/// ~/.var/app/<app>/config/Ryujinx.
void FlatpakFolders(const Env& env, std::vector<fs::path>& yuzu_like, std::vector<fs::path>& ryujinx) {
    if (env.home.empty()) {
        return;
    }
    std::error_code ec;
    std::vector<fs::path> apps;
    for (fs::directory_iterator it{env.home / ".var/app", ec}, end; !ec && it != end; it.increment(ec)) {
        apps.push_back(it->path());
    }
    std::sort(apps.begin(), apps.end());
    for (const auto& app : apps) {
        for (const auto name : kYuzuLike) {
            for (auto& p : ResolveCi(app, {"data", name})) {
                AddUnique(yuzu_like, p);
            }
        }
        for (auto& p : ResolveCi(app, {"config", "Ryujinx"})) {
            AddUnique(ryujinx, p);
        }
    }
}

/// The emulator data folders outside Emulation/retrodeck: XDG data and config, then Flatpak.
void DataFolders(const Env& env, std::vector<fs::path>& yuzu_like, std::vector<fs::path>& ryujinx) {
    if (!env.data_home.empty()) {
        for (const auto name : kYuzuLike) {
            for (auto& p : ResolveCi(env.data_home, {name})) {
                AddUnique(yuzu_like, p);
            }
        }
    }
    if (!env.config_home.empty()) {
        for (auto& p : ResolveCi(env.config_home, {"Ryujinx"})) {
            AddUnique(ryujinx, p);
        }
    }
    FlatpakFolders(env, yuzu_like, ryujinx);
}

bool SameFolder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec);
}

} // namespace

namespace {

/// The `name = hex` key lines of a keys file, names lowercase.
std::map<std::string, std::string> KeyLines(std::string_view text) {
    std::map<std::string, std::string> out;
    std::size_t at = 0;
    while (at <= text.size()) {
        const auto nl = text.find('\n', at);
        const std::string_view line =
            text.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at);
        at = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        std::string name = Lower(Trim(line.substr(0, eq)));
        std::string value = Trim(line.substr(eq + 1));
        if (name.empty() || value.size() < 32 || !IsHex(value) ||
            !std::all_of(name.begin(), name.end(),
                         [](unsigned char c) { return std::isalnum(c) || c == '_'; })) {
            continue;
        }
        out.insert_or_assign(std::move(name), std::move(value));
    }
    return out;
}

bool NonZero(const std::map<std::string, std::string>& keys, const char* name) {
    const auto it = keys.find(name);
    return it != keys.end() &&
           std::any_of(it->second.begin(), it->second.end(), [](char c) { return c != '0'; });
}

} // namespace

bool KeysComplete(std::string_view text) {
    const auto keys = KeyLines(text);
    return NonZero(keys, "header_key") &&
           (NonZero(keys, "key_area_key_application_00") || NonZero(keys, "master_key_00"));
}

int CountMasterKeys(std::string_view text) {
    bool any_key = false;
    std::set<std::string> masters;
    std::size_t at = 0;
    while (at <= text.size()) {
        const auto nl = text.find('\n', at);
        const std::string_view line =
            text.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at);
        at = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string name = Lower(Trim(line.substr(0, eq)));
        const std::string value = Trim(line.substr(eq + 1));
        if (name.empty() || value.size() < 32 || !IsHex(value) ||
            !std::all_of(name.begin(), name.end(),
                         [](unsigned char c) { return std::isalnum(c) || c == '_'; })) {
            continue;
        }
        any_key = true;
        constexpr std::string_view kMaster = "master_key_";
        if (name.size() == kMaster.size() + 2 && name.starts_with(kMaster) &&
            IsHex(std::string_view{name}.substr(kMaster.size()))) {
            masters.insert(name);
        }
    }
    return any_key ? static_cast<int>(masters.size()) : -1;
}

std::vector<KeySet> FindKeySets(const Env& env, const std::vector<Drive>& drives) {
    std::vector<fs::path> dirs;
    const auto add = [&dirs](const fs::path& base, const std::vector<std::string_view>& parts) {
        for (auto& p : ResolveCi(base, parts)) {
            AddUnique(dirs, p);
        }
    };
    for (const auto& root : PlaceRoots(env, drives)) {
        for (const auto emu : {"eden", "yuzu", "citron", "ryujinx", "switch"}) {
            add(root, {"Emulation", "bios", emu, "keys"});
        }
        for (const auto emu : {"eden", "yuzu", "switch"}) {
            add(root, {"Emulation", "bios", emu}); // EmuDeck variants keep the files right here
        }
        add(root, {"retrodeck", "bios", "switch", "keys"});
        add(root, {"retrodeck", "bios", "switch"});
    }
    std::vector<fs::path> yuzu_like;
    std::vector<fs::path> ryujinx;
    DataFolders(env, yuzu_like, ryujinx);
    for (const auto& d : yuzu_like) {
        add(d, {"keys"});
    }
    for (const auto& d : ryujinx) {
        add(d, {"system"});
    }

    std::vector<KeySet> out;
    for (const auto& dir : dirs) {
        const fs::path prod = dir / "prod.keys";
        if (!IsFile(prod)) {
            continue;
        }
        const std::string text = ReadSmall(prod);
        const int masters = CountMasterKeys(text);
        if (masters < 0) {
            continue; // not a keys file
        }
        const fs::path title = dir / "title.keys";
        out.push_back(
            KeySet{dir, prod, IsFile(title) ? title : fs::path{}, masters, KeysComplete(text)});
    }
    // The same folder reached twice (a symlink) counts once
    std::vector<KeySet> unique;
    for (auto& k : out) {
        if (std::none_of(unique.begin(), unique.end(),
                         [&](const KeySet& u) { return SameFolder(u.dir, k.dir); })) {
            unique.push_back(std::move(k));
        }
    }
    // A set that can open games first, then the newest firmware
    std::stable_sort(unique.begin(), unique.end(), [](const KeySet& a, const KeySet& b) {
        return a.complete != b.complete ? a.complete : a.master_keys > b.master_keys;
    });
    return unique;
}

std::optional<KeySet> ChooseKeys(const Env& env, const std::vector<Drive>& drives,
                                 const fs::path& own_keys_dir) {
    const fs::path own = own_keys_dir / "prod.keys";
    if (IsFile(own) && CountMasterKeys(ReadSmall(own)) >= 0) {
        return std::nullopt;
    }
    // Only a complete set: a partial one (master keys without header_key, or all zeros) would
    // make every game fail to open while good keys are on the device
    for (auto& set : FindKeySets(env, drives)) {
        if (set.complete && !SameFolder(set.dir, own_keys_dir)) {
            return std::move(set);
        }
    }
    return std::nullopt;
}

bool FirmwareSafeWhilePlaying(const fs::path& dir, const fs::path& game_file,
                              const std::vector<Drive>& drives) {
    const auto drive_of = [&drives](const fs::path& path) -> const Drive* {
        const fs::path p = path.lexically_normal();
        const Drive* best = nullptr;
        for (const auto& d : drives) {
            if ((p == d.root || IsUnder(p, d.root)) &&
                (!best || d.root.string().size() > best->root.string().size())) {
                best = &d;
            }
        }
        return best;
    };
    const Drive* firmware_drive = drive_of(dir);
    return firmware_drive == nullptr || firmware_drive == drive_of(game_file);
}

FirmwareFound FindFirmware(const Env& env, const std::vector<Drive>& drives,
                           const fs::path& own_registered) {
    std::vector<fs::path> dirs;
    const auto add = [&dirs](const fs::path& base, const std::vector<std::string_view>& parts) {
        for (auto& p : ResolveCi(base, parts)) {
            AddUnique(dirs, p);
        }
    };
    for (const auto& root : PlaceRoots(env, drives)) {
        for (const auto emu : {"eden", "yuzu", "citron", "ryujinx", "switch"}) {
            add(root, {"Emulation", "bios", emu, "firmware"});
        }
        add(root, {"retrodeck", "bios", "switch", "firmware"});
        for (const auto emu : {"eden", "yuzu"}) {
            add(root, {"Emulation", "storage", emu, "nand", "system", "Contents", "registered"});
        }
    }
    std::vector<fs::path> yuzu_like;
    std::vector<fs::path> ryujinx;
    DataFolders(env, yuzu_like, ryujinx);
    for (const auto& d : yuzu_like) {
        add(d, {"nand", "system", "Contents", "registered"});
    }
    for (const auto& d : ryujinx) {
        add(d, {"bis", "system", "Contents", "registered"});
    }

    FirmwareFound out;
    for (const auto& dir : dirs) {
        if (!own_registered.empty() && SameFolder(dir, own_registered)) {
            continue;
        }
        // Registered NCAs are files, or folders of parts (Ryujinx: <id>.nca/00)
        int ncas = 0;
        std::error_code ec;
        for (fs::directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
            const std::string ext = Lower(it->path().extension().string());
            if (ext == ".nca" && (IsFile(it->path()) || IsFile(it->path() / "00"))) {
                ++ncas;
            } else if (ext == ".zip" && IsFile(it->path())) {
                AddUnique(out.zips, it->path());
            }
        }
        constexpr int kMinNca = 10; // a firmware is hundreds; a handful is a stray folder
        if (ncas >= kMinNca && std::none_of(out.dirs.begin(), out.dirs.end(), [&](const fs::path& d) {
                return SameFolder(d, dir);
            })) {
            out.dirs.push_back(dir);
        }
    }
    std::sort(out.zips.begin(), out.zips.end());
    return out;
}

} // namespace Jinx::ContentFinder
