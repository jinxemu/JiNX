// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "content_finder/content_finder.h"

namespace fs = std::filesystem;
using namespace Jinx::ContentFinder;

namespace {

// Placeholder paths and fake key text only; no real keys, firmware or games in tests.

fs::path TempRoot(const char* name) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() / ("cf-test-" + std::string{name} + "-" + std::to_string(stamp));
    fs::remove_all(dir);
    fs::create_directories(dir);
    return fs::canonical(dir); // macOS: /var is a link to /private/var
}

void Touch(const fs::path& path, const std::string& text = "x") {
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << text;
}

std::string MountLine(int id, const fs::path& at, const char* type, const std::string& source) {
    return std::to_string(id) + " 25 8:" + std::to_string(id) + " / " + at.string() +
           " rw,relatime shared:1 - " + type + " " + source + " rw\n";
}

/// A home folder and two drives, the SD card and a USB drive, mounted under a fake /run/media.
struct Tree {
    fs::path root;
    fs::path home;
    fs::path sd;
    fs::path usb;
    Env env;

    explicit Tree(const char* name) : root(TempRoot(name)) {
        home = root / "home/deck";
        sd = root / "run/media/deck/SDCARD";
        usb = root / "run/media/deck/USB1";
        fs::create_directories(home);
        fs::create_directories(sd);
        fs::create_directories(usb);
        env.home = home;
        env.data_home = home / ".local/share";
        env.config_home = home / ".config";
        env.user = "deck";
        env.mount_bases = {root / "run/media/deck", root / "run/media", root / "media", root / "mnt"};
        env.mountinfo = MountLine(1, sd, "ext4", "/dev/mmcblk0p1") +
                        MountLine(2, usb, "exfat", "/dev/sda1");
    }
    ~Tree() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    std::vector<Drive> Drives() const {
        return FindDrives(env);
    }
};

/// A prod.keys text with `masters` master keys (fake values).
std::string Keys(int masters) {
    std::string out = "header_key = " + std::string(64, 'a') + "\n";
    for (int i = 0; i < masters; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "master_key_%02x", i);
        out += std::string{name} + " = " + std::string(32, 'b') + "\n";
    }
    return out;
}

std::set<std::string> Paths(const std::vector<AutoFolder>& folders) {
    std::set<std::string> out;
    for (const auto& f : folders) {
        out.insert(f.path.generic_string());
    }
    return out;
}

/// Every file and folder under `dir` with its size and time: to show nothing was written.
std::map<std::string, std::string> Snapshot(const fs::path& dir) {
    std::map<std::string, std::string> out;
    for (const auto& e : fs::recursive_directory_iterator{dir}) {
        std::error_code ec;
        const auto size = e.is_regular_file(ec) ? e.file_size(ec) : 0;
        out[e.path().string()] = std::to_string(size) + "@" +
                                 std::to_string(static_cast<long long>(e.last_write_time(ec).time_since_epoch().count()));
    }
    return out;
}

} // namespace

TEST_CASE("ContentFinder: drives come from the mount table", "[content_finder]") {
    Tree t{"drives"};
    const fs::path spaced = t.root / "run/media/deck/My Drive";
    fs::create_directories(spaced);
    t.env.mountinfo += "40 25 8:9 / " + (t.root / "run/media/deck/My\\040Drive").string() +
                       " rw - ext4 /dev/sdb1 rw\n";
    t.env.mountinfo += MountLine(3, t.root / "run/media/deck/NAS", "cifs", "//server/share");
    t.env.mountinfo += MountLine(4, t.root / "srv/data", "ext4", "/dev/sdc1");
    t.env.mountinfo += MountLine(5, t.root / "run/media/deck", "tmpfs", "tmpfs"); // a base itself
    const auto drives = t.Drives();
    REQUIRE(drives.size() == 3);
    std::map<std::string, std::string> labels;
    for (const auto& d : drives) {
        labels[d.root.string()] = d.label;
    }
    CHECK(labels[t.sd.string()] == "SD card");
    CHECK(labels[t.usb.string()] == "USB1");
    CHECK(labels[spaced.string()] == "My Drive");
    CHECK(DescribeLocation(t.sd / "Emulation/bios/eden/keys", t.env, drives) ==
          "SD card, Emulation/bios/eden/keys");
    CHECK(DescribeLocation(t.home / "Emulation/bios/eden/keys", t.env, drives) ==
          "internal storage, ~/Emulation/bios/eden/keys");
    CHECK(IsNetworkFs("fuse.sshfs"));
    CHECK_FALSE(IsNetworkFs("exfat"));
}

TEST_CASE("ContentFinder: game folders at home and on drives", "[content_finder]") {
    Tree t{"games"};
    // Home: EmuDeck (a folder per game), RetroDECK with a capital S, ~/Games/SWITCH
    Touch(t.home / "Emulation/roms/switch/Game A/game-a.nsp");
    Touch(t.home / "retrodeck/roms/Switch/game-b.xci");
    Touch(t.home / "Games/SWITCH/game-c.nsp");
    // SD card: EmuDeck layout; USB: roms/Switch, and a search hit two levels down
    Touch(t.sd / "Emulation/roms/switch/game-d.nsp");
    Touch(t.usb / "roms/Switch/game-e.nsp");
    Touch(t.usb / "backup/NSP/game-f.nsz");
    Touch(t.usb / "a/b/switch/game-g.xci");    // depth 3: found
    Touch(t.usb / "a/b/c/switch/game-h.xci");  // depth 4: found
    Touch(t.usb / "1/2/3/4/5/6/switch/game-l.xci"); // depth 7: too deep
    // Any folder name: an update kept in "unused updates" on the card
    Touch(t.sd / "unused updates/game-update.nsp");
    Touch(t.usb / "docs/notes/readme.txt"); // a folder without Switch files
    Touch(t.usb / ".hidden/switch/game-i.nsp"); // hidden: skipped
    Touch(t.usb / "System Volume Information/switch/game-j.nsp");
    Touch(t.usb / "docs/switch/readme.txt"); // a switch folder without games
    // Nested: USB/roms/Switch/nsp is inside a found folder
    Touch(t.usb / "roms/Switch/nsp/game-k.nsp");

    const auto found = FindGameFolders(t.env, t.Drives());
    const auto paths = Paths(found);
    const std::set<std::string> want = {
        (t.home / "Emulation/roms/switch").generic_string(),
        (t.home / "retrodeck/roms/Switch").generic_string(),
        (t.home / "Games/SWITCH").generic_string(),
        (t.sd / "Emulation/roms/switch").generic_string(),
        (t.usb / "roms/Switch").generic_string(),
        (t.usb / "backup/NSP").generic_string(),
        (t.usb / "a/b/switch").generic_string(),
        (t.usb / "a/b/c/switch").generic_string(),
        (t.sd / "unused updates").generic_string(),
    };
    CHECK(paths == want);
    for (const auto& f : found) {
        CHECK(f.deep);
        if (f.path.generic_string().starts_with(t.sd.generic_string())) {
            CHECK(f.where == "SD card");
        } else if (f.path.generic_string().starts_with(t.usb.generic_string())) {
            CHECK(f.where == "USB1");
        } else {
            CHECK(f.where == "internal storage");
        }
    }

    // The card is out: its folders are gone, nothing else changes
    t.env.mountinfo = MountLine(2, t.usb, "exfat", "/dev/sda1");
    const auto without = Paths(FindGameFolders(t.env, t.Drives()));
    CHECK(without.size() == want.size() - 2);
    CHECK_FALSE(without.contains((t.sd / "Emulation/roms/switch").generic_string()));
}

TEST_CASE("ContentFinder: updates and DLC kept apart from the games are found", "[content_finder]") {
    Tree t{"updates"};
    Touch(t.sd / "Emulation/roms/switch/game.xci");
    // The layout on the Retroid Pocket Duo's card: updates and DLC in their own folders
    Touch(t.sd / "Emulation/storage/switch-content/updates/game-update.nsp");
    Touch(t.sd / "Emulation/storage/switch-content/dlc/game-dlc.nsp");
    // Elsewhere, by name: a USB drive with updates/ and DLC/ next to each other
    Touch(t.usb / "Switch backups/Updates/u.nsp");
    Touch(t.usb / "Switch backups/DLC/d.nsp");
    Touch(t.usb / "photos/updates/readme.txt"); // an updates folder without Switch files
    const auto paths = Paths(FindGameFolders(t.env, t.Drives()));
    const std::set<std::string> want = {
        (t.sd / "Emulation/roms/switch").generic_string(),
        (t.sd / "Emulation/storage/switch-content").generic_string(),
        (t.usb / "Switch backups/Updates").generic_string(),
        (t.usb / "Switch backups/DLC").generic_string(),
    };
    CHECK(paths == want);
}

TEST_CASE("ContentFinder: a link to the card is one folder", "[content_finder]") {
    Tree t{"link"};
    Touch(t.sd / "Emulation/roms/switch/game.nsp");
    fs::create_directory_symlink(t.sd / "Emulation", t.home / "Emulation");
    const auto found = FindGameFolders(t.env, t.Drives());
    REQUIRE(found.size() == 1);
    CHECK(found[0].where == "SD card");
}

TEST_CASE("ContentFinder: scan folders are merged without duplicates", "[content_finder]") {
    Tree t{"merge"};
    const fs::path emu = t.home / "Emulation/roms/switch";
    const fs::path usb = t.usb / "roms/switch";
    const fs::path sd = t.sd / "switch";
    fs::create_directories(emu / "Game A");
    fs::create_directories(usb);
    fs::create_directories(sd);
    fs::create_directories(t.home / "Games");
    const std::vector<AutoFolder> found = {{emu, "internal storage", true},
                                           {usb, "USB1", true},
                                           {sd, "SD card", true}};
    const std::vector<ScanDir> manual = {
        {"SDMC", false, false},
        {(emu / "Game A").string(), false, false}, // inside a found folder: scanned through it
        {usb.string(), false, false},              // equal to a found deep one: the user's, deep
        {t.home.string() + "/Games", true, false},
    };
    const auto merged = MergeScanDirs(manual, found, {sd.generic_string()});
    std::vector<std::string> got;
    for (const auto& d : merged) {
        got.push_back(d.path + (d.automatic ? " auto" : "") + (d.deep ? " deep" : ""));
    }
    const std::vector<std::string> want = {"SDMC", usb.string() + " deep", t.home.string() + "/Games deep",
                                           emu.generic_string() + " auto deep"};
    CHECK(got == want);

    // A found folder inside a deep folder of the user's is not scanned twice
    const auto inner = MergeScanDirs({{t.home.string(), true, false}}, found, {});
    REQUIRE(inner.size() == 3);
    CHECK(inner[0].path == t.home.string());
    CHECK(inner[1].path == usb.generic_string());
}

TEST_CASE("ContentFinder: master keys are counted", "[content_finder]") {
    CHECK(CountMasterKeys(Keys(0)) == 0);
    CHECK(CountMasterKeys(Keys(19)) == 19);
    CHECK(CountMasterKeys("master_key_00 = " + std::string(32, 'c') + "\r\nmaster_key_00 = " +
                          std::string(32, 'c')) == 1);
    CHECK(CountMasterKeys("not a keys file\n") == -1);
    CHECK(CountMasterKeys("master_key_00 = zz\n") == -1);
    CHECK(CountMasterKeys("") == -1);
}

TEST_CASE("ContentFinder: only the top mount counts; automounts and network shares never",
          "[content_finder]") {
    Tree t{"automount"};
    const fs::path nas = t.root / "mnt/nas";
    const fs::path later = t.root / "mnt/later";
    // An fstab share with x-systemd.automount: autofs first, the NFS mount on top of it
    t.env.mountinfo += MountLine(6, nas, "autofs", "systemd-1");
    t.env.mountinfo += MountLine(7, nas, "nfs4", "server:/export");
    // An automount point not mounted yet
    t.env.mountinfo += MountLine(8, later, "autofs", "systemd-1");
    // A folder named "-" is a mount point, not the separator
    t.env.mountinfo += "50 25 8:50 / " + (t.root / "media/-").string() + " rw shared:1 - ext4 /dev/sdd1 rw\n";
    const auto drives = t.Drives();
    std::vector<fs::path> roots;
    for (const auto& d : drives) {
        roots.push_back(d.root);
    }
    CHECK(roots == std::vector<fs::path>{t.root / "media/-", t.sd, t.usb});
    const auto mounts = ParseMountInfo("50 25 8:50 / /media/- rw shared:1 - ext4 /dev/sdd1 rw\n");
    REQUIRE(mounts.size() == 1);
    CHECK(mounts[0].root == "/media/-");
    CHECK(mounts[0].fs_type == "ext4");
    CHECK(mounts[0].dev == "8:50");
}

TEST_CASE("ContentFinder: mounts that are not drives leave the drive list the same",
          "[content_finder]") {
    Tree t{"same"};
    const auto before = t.Drives();
    // An AppImage's FUSE mount under /tmp, a portal, a loop device: none is a drive
    t.env.mountinfo += MountLine(70, t.root / "tmp/.mount_JiNXab", "fuse.JiNX.AppImage", "JiNX.AppImage");
    t.env.mountinfo += MountLine(71, t.root / "run/user/1000/doc", "fuse.portal", "portal");
    t.env.mountinfo += MountLine(72, t.root / "srv/loop", "squashfs", "/dev/loop3");
    CHECK(SameDrives(before, t.Drives()));
    t.env.mountinfo += MountLine(73, t.root / "run/media/deck/USB2", "exfat", "/dev/sdb1");
    CHECK_FALSE(SameDrives(before, t.Drives()));
}

TEST_CASE("ContentFinder: one card mounted twice is one drive", "[content_finder]") {
    Tree t{"bind"};
    // The SD card's file system again at /mnt/sd (fstab or a bind mount): same major:minor
    t.env.mountinfo += "60 25 8:1 / " + (t.root / "mnt/sd").string() +
                       " rw shared:1 - ext4 /dev/mmcblk0p1 rw\n";
    // A folder of it bound elsewhere is another place, not the same drive
    t.env.mountinfo += "61 25 8:1 /games " + (t.root / "mnt/games").string() +
                       " rw shared:1 - ext4 /dev/mmcblk0p1 rw\n";
    const auto drives = t.Drives();
    std::vector<fs::path> roots;
    for (const auto& d : drives) {
        roots.push_back(d.root);
    }
    CHECK(roots == std::vector<fs::path>{t.root / "mnt/games", t.sd, t.usb});
}

TEST_CASE("ContentFinder: a folder on a drive keeps its id when the drive moves",
          "[content_finder]") {
    Tree t{"uuid"};
    // udev's links: /dev/disk/by-uuid/<UUID> -> ../../mmcblk0p1
    const fs::path dev = t.root / "dev";
    Touch(dev / "mmcblk0p1");
    Touch(dev / "sda1");
    fs::create_directories(dev / "disk/by-uuid");
    fs::create_symlink("../../mmcblk0p1", dev / "disk/by-uuid/1234-ABCD");
    fs::create_symlink("../../sda1", dev / "disk/by-uuid/5678-EF01");
    t.env.by_uuid_dir = dev / "disk/by-uuid";
    t.env.mountinfo = MountLine(1, t.sd, "ext4", (dev / "mmcblk0p1").string()) +
                      MountLine(2, t.usb, "exfat", (dev / "sda1").string());
    auto drives = t.Drives();
    REQUIRE(drives.size() == 2);
    CHECK(drives[0].uuid == "1234-ABCD");

    const fs::path game = t.sd / "Emulation/roms/switch/game.nsp";
    const std::string id = StableId(game, drives);
    CHECK(id == "uuid:1234-ABCD/Emulation/roms/switch/game.nsp");
    CHECK(StableId(t.sd, drives) == "uuid:1234-ABCD/");
    CHECK(StableId(t.home / "Games", drives) == (t.home / "Games").generic_string());

    // Pulled without unmounting and mounted again as SDCARD1: the same id finds it there
    const fs::path sd1 = t.root / "run/media/deck/SDCARD1";
    t.env.mountinfo = MountLine(1, sd1, "ext4", (dev / "mmcblk0p1").string()) +
                      MountLine(2, t.usb, "exfat", (dev / "sda1").string());
    drives = t.Drives();
    CHECK(ResolveStableId(id, drives) == sd1 / "Emulation/roms/switch/game.nsp");
    CHECK(ResolveStableId("uuid:1234-ABCD/", drives) == sd1);
    // Card out: not here; an absolute path stays as it is
    t.env.mountinfo = MountLine(2, t.usb, "exfat", (dev / "sda1").string());
    CHECK_FALSE(ResolveStableId(id, t.Drives()).has_value());
    CHECK(ResolveStableId((t.home / "Games").string(), t.Drives()) == t.home / "Games");
}

TEST_CASE("ContentFinder: keys are used in place, the best set wins", "[content_finder]") {
    Tree t{"keys"};
    const fs::path own = t.home / ".local/share/JiNX/keys";
    fs::create_directories(own);

    // None
    CHECK_FALSE(ChooseKeys(t.env, t.Drives(), own).has_value());

    // Some: internal Emulation, prod.keys only (no title.keys)
    Touch(t.home / "Emulation/bios/yuzu/prod.keys", Keys(10));
    auto chosen = ChooseKeys(t.env, t.Drives(), own);
    REQUIRE(chosen.has_value());
    CHECK(chosen->dir == t.home / "Emulation/bios/yuzu");
    CHECK(chosen->title_keys.empty());
    CHECK(chosen->master_keys == 10);

    // More master keys on the card win; fewer elsewhere are ignored; a broken file is skipped
    Touch(t.sd / "Emulation/bios/eden/keys/prod.keys", Keys(19));
    Touch(t.sd / "Emulation/bios/eden/keys/title.keys", "0100 = " + std::string(32, 'd') + "\n");
    Touch(t.usb / "retrodeck/bios/switch/keys/prod.keys", Keys(5));
    Touch(t.home / ".local/share/suyu/keys/prod.keys", "<html>not keys</html>");
    Touch(t.home / ".config/Ryujinx/system/prod.keys", Keys(12));
    Touch(t.home / ".var/app/org.example.Citron/data/citron/keys/prod.keys", Keys(8));
    const auto sets = FindKeySets(t.env, t.Drives());
    std::vector<int> counts;
    for (const auto& s : sets) {
        counts.push_back(s.master_keys);
    }
    CHECK(counts == std::vector<int>{19, 12, 10, 8, 5});
    chosen = ChooseKeys(t.env, t.Drives(), own);
    REQUIRE(chosen.has_value());
    CHECK(chosen->dir == t.sd / "Emulation/bios/eden/keys");
    CHECK(chosen->title_keys == t.sd / "Emulation/bios/eden/keys/title.keys");
    CHECK(DescribeLocation(chosen->dir, t.env, t.Drives()) == "SD card, Emulation/bios/eden/keys");

    // The card is out: the next set is used
    t.env.mountinfo = MountLine(2, t.usb, "exfat", "/dev/sda1");
    chosen = ChooseKeys(t.env, t.Drives(), own);
    REQUIRE(chosen.has_value());
    CHECK(chosen->dir == t.home / ".config/Ryujinx/system");

    // The user's own keys win, even with fewer master keys; a broken own file does not
    Touch(own / "prod.keys", "garbage");
    CHECK(ChooseKeys(t.env, t.Drives(), own).has_value());
    Touch(own / "prod.keys", Keys(3));
    CHECK_FALSE(ChooseKeys(t.env, t.Drives(), own).has_value());
}

TEST_CASE("ContentFinder: a partial keys file never beats a complete one", "[content_finder]") {
    Tree t{"partial"};
    const fs::path own = t.home / ".local/share/JiNX/keys";
    fs::create_directories(own);
    // Only master keys, all zeros, no header_key: more master keys, but no game opens with it
    std::string partial;
    for (int i = 0; i < 4; ++i) {
        partial += "master_key_0" + std::to_string(i) + " = " + std::string(32, '0') + "\n";
    }
    Touch(t.sd / "Emulation/bios/eden/keys/prod.keys", partial);
    CHECK_FALSE(KeysComplete(partial));
    CHECK_FALSE(ChooseKeys(t.env, t.Drives(), own).has_value());
    Touch(t.usb / "Emulation/bios/eden/keys/prod.keys", Keys(1));
    CHECK(KeysComplete(Keys(1)));
    const auto sets = FindKeySets(t.env, t.Drives());
    REQUIRE(sets.size() == 2);
    CHECK(sets[0].complete);
    CHECK(sets[0].dir == t.usb / "Emulation/bios/eden/keys");
    const auto chosen = ChooseKeys(t.env, t.Drives(), own);
    REQUIRE(chosen.has_value());
    CHECK(chosen->dir == t.usb / "Emulation/bios/eden/keys");
    // header_key alone is not enough either
    CHECK_FALSE(KeysComplete("header_key = " + std::string(64, 'a') + "\n"));
    CHECK(KeysComplete("header_key = " + std::string(64, 'a') +
                       "\nkey_area_key_application_00 = " + std::string(32, 'c') + "\n"));
}

TEST_CASE("ContentFinder: firmware folders in place, ZIPs listed", "[content_finder]") {
    Tree t{"firmware"};
    const fs::path own = t.home / ".local/share/JiNX/nand/system/Contents/registered";
    for (int i = 0; i < 12; ++i) {
        Touch(t.sd / ("Emulation/bios/eden/firmware/" + std::to_string(i) + ".nca"));
        Touch(own / (std::to_string(i) + ".nca"));
        Touch(t.home / (".config/Ryujinx/bis/system/Contents/registered/" + std::to_string(i) +
                        ".nca/00"));
    }
    for (int i = 0; i < 10; ++i) {
        Touch(t.usb / ("Emulation/storage/eden/nand/system/Contents/registered/" +
                       std::to_string(i) + ".nca"));
    }
    for (int i = 0; i < 3; ++i) {
        Touch(t.usb / ("Emulation/bios/yuzu/firmware/" + std::to_string(i) + ".nca"));
    }
    Touch(t.usb / "Emulation/bios/yuzu/firmware/Firmware 19.0.1.zip");
    // JiNX's own NAND reached as a yuzu-like data folder is left out
    fs::create_directories(t.home / ".local/share");
    fs::create_directory_symlink(t.home / ".local/share/JiNX", t.home / ".local/share/yuzu");

    const auto found = FindFirmware(t.env, t.Drives(), own);
    CHECK(found.dirs ==
          std::vector<fs::path>{t.sd / "Emulation/bios/eden/firmware",
                                t.usb / "Emulation/storage/eden/nand/system/Contents/registered",
                                t.home / ".config/Ryujinx/bis/system/Contents/registered"});
    CHECK(found.zips ==
          std::vector<fs::path>{t.usb / "Emulation/bios/yuzu/firmware/Firmware 19.0.1.zip"});
}

TEST_CASE("ContentFinder: firmware while a game runs only from a drive that cannot go away",
          "[content_finder]") {
    Tree t{"playing"};
    const auto drives = t.Drives();
    const fs::path internal_fw = t.home / "Emulation/bios/eden/firmware";
    const fs::path sd_fw = t.sd / "Emulation/bios/eden/firmware";
    const fs::path usb_fw = t.usb / "Emulation/bios/eden/firmware";
    // The game on the SD card: internal firmware and the card's own are safe, the USB drive's not
    const fs::path sd_game = t.sd / "Emulation/roms/switch/game.nsp";
    CHECK(FirmwareSafeWhilePlaying(internal_fw, sd_game, drives));
    CHECK(FirmwareSafeWhilePlaying(sd_fw, sd_game, drives));
    CHECK_FALSE(FirmwareSafeWhilePlaying(usb_fw, sd_game, drives));
    // The game on internal storage: no card's firmware
    const fs::path home_game = t.home / "Games/game.nsp";
    CHECK(FirmwareSafeWhilePlaying(internal_fw, home_game, drives));
    CHECK_FALSE(FirmwareSafeWhilePlaying(sd_fw, home_game, drives));
}

TEST_CASE("ContentFinder: finding writes nothing", "[content_finder]") {
    Tree t{"readonly"};
    Touch(t.sd / "Emulation/roms/switch/game.nsp");
    Touch(t.sd / "Emulation/bios/eden/keys/prod.keys", Keys(4));
    for (int i = 0; i < 10; ++i) {
        Touch(t.sd / ("Emulation/bios/eden/firmware/" + std::to_string(i) + ".nca"));
    }
    const auto before = Snapshot(t.root);
    (void)FindGameFolders(t.env, t.Drives());
    (void)ChooseKeys(t.env, t.Drives(), t.home / ".local/share/JiNX/keys");
    (void)FindFirmware(t.env, t.Drives(), {});
    CHECK(Snapshot(t.root) == before);
}
