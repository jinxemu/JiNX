// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include <catch2/catch_test_macros.hpp>

#include "content_finder/content_finder.h"
#include "save_sync/save_sync.h"

namespace fs = std::filesystem;
namespace CF = Jinx::ContentFinder;
namespace SS = Jinx::SaveSync;

namespace {

// Fake save trees in temp folders only; no real saves.

constexpr uint64_t kTitle = 0x0100ABCD12340000ULL;
constexpr char kTitleHex[] = "0100ABCD12340000";
// A profile in both layouts: classic = the 16 bytes reversed, uppercase
constexpr char kRaw[] = "00112233445566778899aabbccddeeff";
constexpr char kClassic[] = "FFEEDDCCBBAA99887766554433221100";
constexpr char kOther[] = "0123456789ABCDEF0123456789ABCDEF";

fs::path TempRoot(const char* name) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() / ("ss-test-" + std::string{name} + "-" + std::to_string(stamp));
    fs::remove_all(dir);
    fs::create_directories(dir);
    return fs::canonical(dir);
}

/// Writes `text` to `path` with a file time `age` before now.
void Write(const fs::path& path, const std::string& text, std::chrono::seconds age) {
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << text;
    fs::last_write_time(path, fs::file_time_type::clock::now() - age);
}

std::string Read(const fs::path& path) {
    std::ifstream f{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{f}, std::istreambuf_iterator<char>{}};
}

/// A save folder with two files, the newest written `age` ago.
void MakeSave(const fs::path& dir, const std::string& tag, std::chrono::seconds age) {
    Write(dir / "progress.bin", "progress-" + tag, age + std::chrono::seconds{60});
    Write(dir / "sub/slot1.bin", "slot-" + tag, age);
}

/// Every file and folder under `dir`: content, size and time. Shows nothing was changed.
std::map<std::string, std::string> Snapshot(const fs::path& dir) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    if (!fs::exists(dir, ec)) {
        return out;
    }
    for (const auto& e : fs::recursive_directory_iterator{dir}) {
        const auto rel = e.path().lexically_relative(dir).generic_string();
        if (e.is_regular_file()) {
            out[rel] = Read(e.path()) + "@" +
                       std::to_string(static_cast<long long>(e.last_write_time().time_since_epoch().count()));
        } else {
            out[rel] = "<dir>";
        }
    }
    return out;
}

int CountLines(const fs::path& file) {
    std::ifstream f{file};
    int n = 0;
    for (std::string line; std::getline(f, line);) {
        n += line.empty() ? 0 : 1;
    }
    return n;
}

std::string MountLine(int id, const fs::path& at, const char* type, const std::string& source) {
    return std::to_string(id) + " 25 8:" + std::to_string(id) + " / " + at.string() +
           " rw,relatime shared:1 - " + type + " " + source + " rw\n";
}

/// Home with JiNX's NAND and Eden's, an EmuDeck SD card (Eden NAND) and a plain USB drive.
struct Tree {
    fs::path root;
    fs::path home;
    fs::path data;     // JiNX's data folder
    fs::path own_nand; // JiNX's NAND
    fs::path sd;
    fs::path usb;
    CF::Env env;

    explicit Tree(const char* name) : root(TempRoot(name)) {
        home = root / "home/deck";
        data = home / ".local/share/JiNX";
        own_nand = data / "nand";
        sd = root / "run/media/deck/SDCARD";
        usb = root / "run/media/deck/USB1";
        fs::create_directories(own_nand);
        fs::create_directories(sd / "Emulation/storage/eden/nand");
        fs::create_directories(sd / "Emulation/roms/switch");
        fs::create_directories(usb / "games");
        env.home = home;
        env.data_home = home / ".local/share";
        env.config_home = home / ".config";
        env.user = "deck";
        env.mount_bases = {root / "run/media/deck", root / "run/media"};
        env.mountinfo = MountLine(1, sd, "ext4", "/dev/mmcblk0p1") + MountLine(2, usb, "exfat", "/dev/sda1");
    }
    ~Tree() {
        std::error_code ec;
        // Undo a read-only test's permissions so the folder can go
        for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, ec);
        }
        fs::remove_all(root, ec);
    }
    std::vector<CF::Drive> Drives() const {
        return CF::FindDrives(env);
    }
    fs::path SdNand() const {
        return sd / "Emulation/storage/eden/nand";
    }
    SS::Options Options(const fs::path& target, const std::string& label) const {
        SS::Options o;
        o.title_id = kTitle;
        o.target = {target, label, {}};
        o.roots = {{own_nand, "internal storage"}, {SdNand(), "SD card"}, {usb / "Emulation/storage/JiNX/nand", "USB1"}};
        o.data_dir = data;
        o.stamp = "20261129T120000Z";
        return o;
    }
};

fs::path Classic(const fs::path& nand, const std::string& profile = kClassic) {
    return nand / "user/save/0000000000000000" / profile / kTitleHex;
}

fs::path Newer(const fs::path& nand) {
    return nand / "user/save/account" / kRaw / kTitleHex / "0";
}

} // namespace

// ---- Discovery ----

TEST_CASE("SaveRoots: internal, EmuDeck card and plain card", "[save_sync]") {
    Tree t{"roots"};
    fs::create_directories(t.env.data_home / "eden/nand/user/save");
    fs::create_directories(t.home / ".var/app/org.example.Yuzu/data/yuzu/nand");
    const auto drives = t.Drives();
    REQUIRE(drives.size() == 2);
    const auto roots = CF::FindSaveRoots(t.env, drives, t.own_nand);
    REQUIRE(roots.size() == 4);
    CHECK(roots[0].nand == t.own_nand);
    CHECK(roots[0].own);
    CHECK(roots[0].emulator == "JiNX");
    CHECK(roots[1].emulator == "eden");
    CHECK(roots[1].where == "internal storage");
    CHECK(roots[2].emulator == "yuzu");
    CHECK(roots[3].nand == t.SdNand());
    CHECK(roots[3].where == "SD card");
    CHECK(roots[3].drive_root == t.sd);

    // D1/D3: the game's saves go with the game
    const auto on_sd = CF::SaveRootForGame(t.sd / "Emulation/roms/switch/Game.nsp", roots, drives, t.own_nand);
    CHECK(on_sd.nand == t.SdNand());
    CHECK(on_sd.on_drive);
    CHECK_FALSE(on_sd.create);
    const auto on_usb = CF::SaveRootForGame(t.usb / "games/Game.xci", roots, drives, t.own_nand);
    CHECK(on_usb.nand == t.usb / "Emulation/storage/JiNX/nand");
    CHECK(on_usb.create);
    CHECK(on_usb.where == "USB1");
    const auto internal = CF::SaveRootForGame(t.home / "Games/Game.nsp", roots, drives, t.own_nand);
    CHECK(internal.nand == t.own_nand);
    CHECK_FALSE(internal.on_drive);

    // Once JiNX's own NAND is on the plain card it is found and used
    fs::create_directories(t.usb / "Emulation/storage/JiNX/nand");
    const auto again = CF::FindSaveRoots(t.env, drives, t.own_nand);
    REQUIRE(again.size() == 5);
    const auto on_usb2 = CF::SaveRootForGame(t.usb / "games/Game.xci", again, drives, t.own_nand);
    CHECK(on_usb2.nand == t.usb / "Emulation/storage/JiNX/nand");
    CHECK_FALSE(on_usb2.create);
}

TEST_CASE("SaveRoots: Eden before JiNX's own NAND on a card; a home link to the card counts once", "[save_sync]") {
    Tree t{"roots-link"};
    fs::create_directories(t.sd / "Emulation/storage/JiNX/nand");
    fs::create_directories(t.sd / "Emulation/storage/yuzu/nand");
    fs::create_directory_symlink(t.sd / "Emulation", t.home / "Emulation"); // EmuDeck on the card
    const auto drives = t.Drives();
    const auto roots = CF::FindSaveRoots(t.env, drives, t.own_nand);
    // own, eden + yuzu (through the link, but on the card), JiNX on the card
    REQUIRE(roots.size() == 4);
    CHECK(roots[1].drive_root == t.sd);
    CHECK(roots[1].where == "SD card");
    CHECK_FALSE(roots[1].own);
    // A game reached through the home link is on the card too
    const auto target = CF::SaveRootForGame(t.home / "Emulation/roms/switch/Game.nsp", roots, drives, t.own_nand);
    CHECK(target.on_drive);
    CHECK(fs::equivalent(target.nand, t.SdNand()));
}

// ---- Layouts ----

TEST_CASE("SaveSync: profile names in both layouts", "[save_sync]") {
    CHECK(SS::ClassicFromRaw(kRaw) == kClassic);
    CHECK(SS::RawFromClassic(kClassic) == kRaw);
    CHECK(SS::ClassicFromRaw("xyz").empty());
    Tree t{"layouts"};
    MakeSave(Classic(t.own_nand), "a", std::chrono::hours{1});
    MakeSave(Newer(t.SdNand()), "b", std::chrono::hours{1});
    MakeSave(t.SdNand() / "user/save/device" / kTitleHex / "0", "d", std::chrono::hours{1});
    MakeSave(Classic(t.SdNand(), kOther), "o", std::chrono::hours{1});
    CHECK(SS::ProfilesWithSave(t.own_nand, kTitle) == std::vector<std::string>{kClassic});
    CHECK(SS::ProfilesWithSave(t.SdNand(), kTitle) ==
          (std::vector<std::string>{SS::kDeviceProfile, kOther, kClassic}));
    CHECK(SS::ProfilesWithSave(t.SdNand(), kTitle + 0x1000).empty());
    // The newer layout wins where it exists, as in the emulator
    CHECK(SS::EffectivePath(t.SdNand(), kClassic, kTitle) == Newer(t.SdNand()));
    CHECK(SS::EffectivePath(t.own_nand, kClassic, kTitle) == Classic(t.own_nand));
    CHECK(SS::EffectivePath(t.usb, kClassic, kTitle) == Classic(t.usb));
}

// ---- Sync ----

TEST_CASE("SaveSync: the newest copy goes to the game's root; sources unchanged", "[save_sync]") {
    Tree t{"newest"};
    MakeSave(Classic(t.own_nand), "internal-new", std::chrono::minutes{5});
    MakeSave(Classic(t.SdNand()), "card-old", std::chrono::hours{48});
    const auto source_before = Snapshot(t.own_nand);
    const auto card_old = Snapshot(Classic(t.SdNand()));

    const auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    REQUIRE(result.items.size() == 1);
    CHECK(result.Copied() == 1);
    CHECK(result.Failed() == 0);
    const auto& item = result.items[0];
    CHECK(item.profile == kClassic);
    CHECK(item.from == Classic(t.own_nand));
    CHECK(item.to == Classic(t.SdNand()));
    // The target's copy is the newest, file times kept
    CHECK(Snapshot(Classic(t.SdNand())) == Snapshot(Classic(t.own_nand)));
    // The source is exactly as it was
    CHECK(Snapshot(t.own_nand) == source_before);
    // The replaced copy: backed up, and kept aside on the card
    REQUIRE_FALSE(item.backup.empty());
    CHECK(item.backup == t.data / "save-backups" / kTitleHex / kClassic / "20261129T120000Z-SD_card");
    CHECK(Snapshot(item.backup) == card_old);
    REQUIRE_FALSE(item.replaced.empty());
    CHECK(Snapshot(item.replaced) == card_old);
    CHECK(CountLines(t.data / "save-notes.json") == 1);
    CHECK(Read(t.data / "save-notes.json").find("\"result\":\"copied\"") != std::string::npos);
}

TEST_CASE("SaveSync: nothing is ever deleted; a second run does nothing", "[save_sync]") {
    Tree t{"nodelete"};
    MakeSave(Classic(t.own_nand), "internal", std::chrono::hours{3});
    MakeSave(Newer(t.SdNand()), "card", std::chrono::hours{30});
    MakeSave(Classic(t.usb / "Emulation/storage/JiNX/nand"), "usb-newest", std::chrono::minutes{1});
    MakeSave(Classic(t.own_nand, kOther), "other-profile", std::chrono::hours{1});
    const auto internal_before = Snapshot(t.own_nand);
    const auto usb_before = Snapshot(t.usb);
    const auto card_save_before = Snapshot(Newer(t.SdNand()));

    const auto first = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(first.Copied() == 2); // both profiles
    CHECK(first.Failed() == 0);
    // Every source unchanged
    CHECK(Snapshot(t.own_nand) == internal_before);
    CHECK(Snapshot(t.usb) == usb_before);
    // The card's newer-layout folder took the USB copy (the emulator uses that one)
    CHECK(Snapshot(Newer(t.SdNand())) == Snapshot(Classic(t.usb / "Emulation/storage/JiNX/nand")));
    CHECK(Snapshot(Classic(t.SdNand(), kOther)) == Snapshot(Classic(t.own_nand, kOther)));
    // The card's old save still exists, in full, twice
    for (const auto& item : first.items) {
        if (item.profile == kClassic) {
            CHECK(Snapshot(item.backup) == card_save_before);
            CHECK(Snapshot(item.replaced) == card_save_before);
        } else {
            CHECK(item.backup.empty()); // there was nothing to replace
            CHECK(item.replaced.empty());
        }
    }

    // Idempotent: nothing changes anywhere, no new note
    const auto everything = Snapshot(t.root);
    const auto second = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(second.Copied() == 0);
    CHECK(second.Failed() == 0);
    CHECK(second.items.size() == 2);
    CHECK(Snapshot(t.root) == everything);
    CHECK(CountLines(t.data / "save-notes.json") == 2);
}

TEST_CASE("SaveSync: the target's own newer copy stays; small time differences are ignored", "[save_sync]") {
    Tree t{"keep"};
    MakeSave(Classic(t.SdNand()), "card-newest", std::chrono::minutes{2});
    MakeSave(Classic(t.own_nand), "internal-old", std::chrono::hours{5});
    auto everything = Snapshot(t.root);
    auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(result.Copied() == 0);
    CHECK(Snapshot(t.root) == everything);

    // A copy on FAT keeps times to 2 seconds: one second "newer" elsewhere is the same save
    fs::last_write_time(Classic(t.own_nand) / "sub/slot1.bin",
                        fs::last_write_time(Classic(t.SdNand()) / "sub/slot1.bin") + std::chrono::seconds{1});
    everything = Snapshot(t.root);
    result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(result.Copied() == 0);
    CHECK(Snapshot(t.root) == everything);
    CHECK_FALSE(fs::exists(t.data / "save-notes.json"));
}

TEST_CASE("SaveSync: the game moved back to internal storage takes the card's newer save", "[save_sync]") {
    Tree t{"to-internal"};
    MakeSave(Classic(t.own_nand), "internal-old", std::chrono::hours{20});
    MakeSave(Newer(t.SdNand()), "card-new", std::chrono::minutes{3});
    const auto card_before = Snapshot(t.sd);
    const auto internal_old = Snapshot(Classic(t.own_nand));
    const auto result = SS::Sync(t.Options(t.own_nand, "internal storage"));
    REQUIRE(result.Copied() == 1);
    CHECK(Snapshot(t.sd) == card_before);
    CHECK(Snapshot(Classic(t.own_nand)) == Snapshot(Newer(t.SdNand())));
    CHECK(Snapshot(result.items[0].backup) == internal_old);
    CHECK(result.items[0].backup.filename() == "20261129T120000Z-internal_storage");
}

TEST_CASE("SaveSync: device saves and an empty target", "[save_sync]") {
    Tree t{"device"};
    const fs::path device_src = t.own_nand / "user/save/0000000000000000" / SS::kDeviceProfile / kTitleHex;
    MakeSave(device_src, "device", std::chrono::minutes{10});
    fs::create_directories(t.SdNand() / "user/save/device" / kTitleHex / "0"); // empty: no progress
    const auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    REQUIRE(result.items.size() == 1);
    CHECK(result.items[0].profile == SS::kDeviceProfile);
    CHECK(result.Copied() == 1);
    CHECK(Snapshot(t.SdNand() / "user/save/device" / kTitleHex / "0") == Snapshot(device_src));
}

TEST_CASE("SaveSync: a copy holding a link is never used", "[save_sync]") {
    Tree t{"link"};
    MakeSave(Classic(t.own_nand), "internal", std::chrono::minutes{1});
    fs::create_symlink(t.root, Classic(t.own_nand) / "escape");
    const auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(result.Copied() == 0);
    CHECK_FALSE(fs::exists(Classic(t.SdNand())));
}

TEST_CASE("SaveSync: a read-only target is not writable; nothing is written there", "[save_sync]") {
#if !defined(_WIN32)
    if (::geteuid() == 0) {
        return; // root writes anywhere
    }
#endif
    Tree t{"readonly"};
    CHECK(SS::PrepareWritable(t.usb / "Emulation/storage/JiNX/nand"));
    MakeSave(Classic(t.SdNand()), "card-old", std::chrono::hours{9});
    MakeSave(Classic(t.own_nand), "internal-new", std::chrono::minutes{1});
    const auto card_before = Snapshot(t.sd);
    fs::permissions(t.SdNand(), fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    fs::perm_options::remove);
    CHECK_FALSE(SS::PrepareWritable(t.SdNand()));
    CHECK_FALSE(SS::PrepareWritable(t.SdNand() / "new"));
    // Even when called anyway, a failed step leaves the save in place and says so
    const auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(result.Failed() == 1);
    CHECK(result.Copied() == 0);
    CHECK(Snapshot(t.sd) == card_before);
    CHECK(Read(t.data / "save-notes.json").find("\"result\":\"failed\"") != std::string::npos);
    fs::permissions(t.SdNand(), fs::perms::owner_write, fs::perm_options::add);
}

// ---- For the touch UI ----

TEST_CASE("SaveSync: the copy in use is the one the next start uses; nothing is written", "[save_sync]") {
    Tree t{"inuse"};
    const SS::Root card{t.SdNand(), "SD card"};
    const std::vector<SS::Root> roots{{t.own_nand, "internal storage"}, card};
    CHECK_FALSE(SS::CopyInUse(kTitle, kClassic, card, roots).has_value());
    MakeSave(Classic(t.own_nand), "internal-new", std::chrono::minutes{5});
    MakeSave(Newer(t.SdNand()), "card-old", std::chrono::hours{5});
    const auto everything = Snapshot(t.root);
    auto in_use = SS::CopyInUse(kTitle, kClassic, card, roots);
    REQUIRE(in_use.has_value());
    CHECK(in_use->path == Classic(t.own_nand));
    CHECK_FALSE(in_use->in_target);
    CHECK(in_use->root.label == "internal storage");
    CHECK(Snapshot(t.root) == everything);

    // After a sync it is the target's, the same answer Sync acts on
    SS::Sync(t.Options(t.SdNand(), "SD card"));
    in_use = SS::CopyInUse(kTitle, kClassic, card, roots);
    REQUIRE(in_use.has_value());
    CHECK(in_use->path == Newer(t.SdNand()));
    CHECK(in_use->in_target);
    // Another profile has none
    CHECK_FALSE(SS::CopyInUse(kTitle, kOther, card, roots).has_value());
}

TEST_CASE("SaveSync: an imported save marked newest wins over a newer-looking copy", "[save_sync]") {
    Tree t{"marknewest"};
    MakeSave(Classic(t.own_nand), "internal", std::chrono::minutes{10});
    MakeSave(Classic(t.SdNand()), "imported", std::chrono::hours{200}); // old file times from a ZIP
    SS::MarkNewest(Classic(t.SdNand()));
    const auto everything = Snapshot(t.root);
    const auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(result.Copied() == 0);
    CHECK(Snapshot(t.root) == everything);
}

TEST_CASE("SaveSync: the UI's place falls back to JiNX's NAND without creating anything", "[save_sync]") {
    Tree t{"place"};
    const auto drives = t.Drives();
    // Plain USB drive: JiNX's root there does not exist yet, so the saves are still internal
    auto place = SS::FindPlace(t.usb / "games/Game.xci", t.own_nand, t.env, drives);
    CHECK(place.on_drive);
    CHECK(place.create);
    const auto ui = SS::UsablePlace(place, t.own_nand, false);
    CHECK(ui.target.nand == t.own_nand);
    CHECK_FALSE(fs::exists(t.usb / "Emulation"));
    // The runner makes it
    const auto runner = SS::UsablePlace(place, t.own_nand, true);
    CHECK(runner.target.nand == t.usb / "Emulation/storage/JiNX/nand");
    CHECK(fs::is_directory(runner.target.nand));
    // The EmuDeck card: its Eden NAND, every root listed
    place = SS::UsablePlace(SS::FindPlace(t.sd / "Emulation/roms/switch/Game.nsp", t.own_nand, t.env, drives),
                            t.own_nand, false);
    CHECK(place.target.nand == t.SdNand());
    CHECK(place.target.label == "SD card");
    CHECK(place.roots.size() == 3); // JiNX, the card's Eden and the USB root made above
    // Internal game: JiNX's NAND
    place = SS::UsablePlace(SS::FindPlace(t.home / "Game.nsp", t.own_nand, t.env, drives), t.own_nand, false);
    CHECK(place.target.nand == t.own_nand);
    CHECK_FALSE(place.on_drive);
}

TEST_CASE("SaveSync: notes are read once, whole lines only", "[save_sync]") {
    Tree t{"notes"};
    const fs::path file = t.data / "save-notes.json";
    CHECK(SS::ReadNotes(file, 0).notes.empty());
    MakeSave(Classic(t.own_nand), "internal-new", std::chrono::minutes{5});
    MakeSave(Classic(t.SdNand()), "card \"old\"", std::chrono::hours{5});
    SS::Sync(t.Options(t.SdNand(), "SD card"));
    auto read = SS::ReadNotes(file, 0);
    REQUIRE(read.notes.size() == 1);
    const auto& n = read.notes[0];
    CHECK(n.title == kTitleHex);
    CHECK(n.profile == kClassic);
    CHECK(n.result == "copied");
    CHECK(n.from_where == "internal storage");
    CHECK(n.to_where == "SD card");
    CHECK(n.backup.find("save-backups") != std::string::npos);
    CHECK(read.end == fs::file_size(file));
    // Seen: nothing new
    CHECK(SS::ReadNotes(file, read.end).notes.empty());
    // A line being written is left for later; escapes come back as written
    { std::ofstream{file, std::ios::app} << "{\"title\":\"0100000000000001\",\"result\":\"failed\",\"error\":\"a \\\"b\\\" \\\\ c\"}\n{\"title\":\"01"; }
    const auto more = SS::ReadNotes(file, read.end);
    REQUIRE(more.notes.size() == 1);
    CHECK(more.notes[0].result == "failed");
    CHECK(more.notes[0].error == "a \"b\" \\ c");
    CHECK(more.end < fs::file_size(file));
    // A file started again (shorter than seen) is read from the start
    { std::ofstream{file, std::ios::trunc} << "{\"title\":\"0100000000000002\",\"result\":\"copied\"}\n"; }
    const auto again = SS::ReadNotes(file, more.end);
    REQUIRE(again.notes.size() == 1);
    CHECK(again.notes[0].title == "0100000000000002");
}

// ---- Choosing a save ----

namespace {

SS::Place PlaceOf(const Tree& t, const fs::path& target, const std::string& label, const std::string& emu) {
    SS::Place p;
    p.target = {target, label, emu};
    p.roots = {{t.own_nand, "internal storage", "JiNX"}, {t.SdNand(), "SD card", "eden"},
               {t.usb / "Emulation/storage/JiNX/nand", "USB1", "JiNX"}};
    return p;
}

const SS::Candidate* FindCandidate(const std::vector<SS::Candidate>& list, const fs::path& path) {
    for (const auto& c : list) {
        if (c.path == path) {
            return &c;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("SaveSync: every copy of a save is listed; listing writes nothing", "[save_sync]") {
    Tree t{"list"};
    MakeSave(Classic(t.own_nand), "internal", std::chrono::hours{30});
    MakeSave(Newer(t.SdNand()), "card", std::chrono::hours{40});
    MakeSave(Classic(t.SdNand(), kOther), "eden-profile", std::chrono::hours{2}); // EmuDeck's Eden
    MakeSave(Classic(t.SdNand(), kOther) / "../0100000000000001", "another-game", std::chrono::hours{1});
    // A sync makes a backup folder and a moved-aside copy of the card's save
    REQUIRE(SS::Sync(t.Options(t.SdNand(), "SD card")).Copied() == 1);
    // A save view's backup ZIP of this game and profile, and one of another game
    Write(t.data / "save-backups" / (std::string{kTitleHex} + " FFEEDDCC 2026-11-01 10-00-00.zip"), "zip", std::chrono::hours{100});
    Write(t.data / "save-backups/0100000000000001 FFEEDDCC 2026-11-01 10-00-00.zip", "zip", std::chrono::hours{100});
    fs::create_directories(t.SdNand() / "user/save/0000000000000000" / kClassic / "empty-not-a-title");

    const auto before = Snapshot(t.root);
    const auto list = SS::ListCopies(kTitle, kClassic, PlaceOf(t, t.SdNand(), "SD card", "eden"), t.data);
    CHECK(Snapshot(t.root) == before);

    // In use first: the card's copy (just synced from internal storage)
    REQUIRE(list.size() >= 6);
    CHECK(list[0].in_use);
    CHECK(list[0].path == Newer(t.SdNand()));
    CHECK(list[0].where == "SD card");
    CHECK(list[0].emulator == "eden");
    CHECK(list[0].files == 2);
    const auto now_unix = std::chrono::duration_cast<std::chrono::seconds>(
                              std::chrono::system_clock::now().time_since_epoch()).count();
    // The internal copy synced in: its newest file was written 30 hours ago (times kept)
    CHECK(std::llabs(now_unix - 30 * 3600 - list[0].newest_unix) < 120);
    CHECK(std::count_if(list.begin(), list.end(), [](const SS::Candidate& c) { return c.in_use; }) == 1);

    const auto* internal = FindCandidate(list, Classic(t.own_nand));
    REQUIRE(internal != nullptr);
    CHECK(internal->kind == SS::Candidate::Kind::Save);
    CHECK(internal->where == "internal storage");
    CHECK_FALSE(internal->other_profile);
    CHECK(internal->bytes == std::string{"progress-internal"}.size() + std::string{"slot-internal"}.size());

    const auto* eden = FindCandidate(list, Classic(t.SdNand(), kOther));
    REQUIRE(eden != nullptr);
    CHECK(eden->other_profile);
    CHECK(eden->profile == kOther);
    CHECK(eden->emulator == "eden");

    int replaced = 0;
    int backups = 0;
    int zips = 0;
    for (const auto& c : list) {
        replaced += c.kind == SS::Candidate::Kind::Replaced ? 1 : 0;
        backups += c.kind == SS::Candidate::Kind::Backup ? 1 : 0;
        if (c.kind == SS::Candidate::Kind::BackupZip) {
            ++zips;
            CHECK(c.path.filename().string().starts_with(kTitleHex));
            CHECK_FALSE(c.other_profile);
            CHECK(c.where == "backup");
        }
        CHECK(c.path.string().find("0100000000000001") == std::string::npos); // other game
    }
    CHECK(replaced == 1); // the card's own old save, moved aside
    CHECK(backups == 1);
    CHECK(zips == 1);
    // This profile's copies come before other profiles'
    bool seen_other = false;
    for (const auto& c : list) {
        CHECK_FALSE(seen_other && !c.other_profile);
        seen_other = seen_other || c.other_profile;
    }
}

TEST_CASE("SaveSync: a chosen save wins, even when older, until the game writes to it", "[save_sync]") {
    Tree t{"chosen"};
    MakeSave(Classic(t.SdNand()), "card-current", std::chrono::minutes{30});
    MakeSave(Classic(t.SdNand(), kOther), "eden-old", std::chrono::hours{300}); // Eden profile's
    MakeSave(Classic(t.own_nand), "internal-newer", std::chrono::minutes{10});
    const auto eden_before = Snapshot(Classic(t.SdNand(), kOther));
    const auto internal_before = Snapshot(t.own_nand);
    const auto card_current = Snapshot(Classic(t.SdNand()));
    const SS::Root card{t.SdNand(), "SD card", "eden"};

    // Bring the Eden profile's (old) progress over to this profile
    const auto applied = SS::ApplyChosen(kTitle, kClassic, card, Classic(t.SdNand(), kOther), t.data, "20261129T130000Z");
    REQUIRE(applied.ok);
    CHECK(applied.to == Classic(t.SdNand()));
    CHECK(Read(Classic(t.SdNand()) / "sub/slot1.bin") == "slot-eden-old");
    // The source is untouched; the replaced save is backed up and kept aside
    CHECK(Snapshot(Classic(t.SdNand(), kOther)) == eden_before);
    CHECK(Snapshot(applied.backup) == card_current);
    CHECK(Snapshot(applied.replaced) == card_current);
    REQUIRE(SS::ReadPins(t.data).size() == 1);
    CHECK(SS::ReadPins(t.data)[0].profile == kClassic);

    // The internal copy gets played later on another device: newer by its times, but the pin
    // keeps the chosen one; twice
    fs::last_write_time(Classic(t.own_nand) / "sub/slot1.bin",
                        fs::file_time_type::clock::now() + std::chrono::minutes{10});
    const auto internal_now = Snapshot(t.own_nand);
    auto everything = Snapshot(t.root);
    for (int run = 0; run < 2; ++run) {
        const auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
        CHECK(result.Copied() == 0);
        CHECK(result.Failed() == 0);
    }
    CHECK(Snapshot(t.root) == everything);
    CHECK_FALSE(fs::exists(t.data / "save-notes.json"));
    CHECK(Snapshot(t.own_nand) == internal_now);
    CHECK(internal_now.size() == internal_before.size());
    auto in_use = SS::CopyInUse(kTitle, kClassic, card, {{t.own_nand, "internal storage", "JiNX"}}, t.data);
    REQUIRE(in_use.has_value());
    CHECK(in_use->path == Classic(t.SdNand()));
    // Without the pin (no data folder given) the newer internal copy would be the one
    in_use = SS::CopyInUse(kTitle, kClassic, card, {{t.own_nand, "internal storage", "JiNX"}});
    REQUIRE(in_use.has_value());
    CHECK(in_use->path == Classic(t.own_nand));

    // The game writes to the chosen save: the pin goes, nothing else does
    Write(Classic(t.SdNand()) / "sub/slot1.bin", "slot-played", std::chrono::seconds{0});
    // (played after the other device's session above)
    fs::last_write_time(Classic(t.SdNand()) / "sub/slot1.bin",
                        fs::file_time_type::clock::now() + std::chrono::minutes{15});
    auto result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(result.Copied() == 0); // just played: it is the newest anyway
    CHECK(SS::ReadPins(t.data).empty());
    CHECK(Read(Classic(t.SdNand()) / "sub/slot1.bin") == "slot-played");
    // From now on newer progress elsewhere comes back as usual
    MakeSave(Classic(t.own_nand), "internal-later", std::chrono::seconds{0});
    fs::last_write_time(Classic(t.own_nand) / "sub/slot1.bin",
                        fs::file_time_type::clock::now() + std::chrono::minutes{20});
    result = SS::Sync(t.Options(t.SdNand(), "SD card"));
    CHECK(result.Copied() == 1);
    CHECK(Read(Classic(t.SdNand()) / "sub/slot1.bin") == "slot-internal-later");
}

TEST_CASE("SaveSync: choosing a backup or a moved-aside copy; the copy in use is refused", "[save_sync]") {
    Tree t{"chosen-backup"};
    MakeSave(Classic(t.SdNand()), "card-old", std::chrono::hours{50});
    MakeSave(Classic(t.own_nand), "internal-new", std::chrono::minutes{5});
    const auto first = SS::Sync(t.Options(t.SdNand(), "SD card"));
    REQUIRE(first.Copied() == 1);
    const fs::path aside = first.items[0].replaced;
    const fs::path backup = first.items[0].backup;
    const auto aside_before = Snapshot(aside);
    const auto backup_before = Snapshot(backup);
    const SS::Root card{t.SdNand(), "SD card", "eden"};

    const auto refused = SS::ApplyChosen(kTitle, kClassic, card, Classic(t.SdNand()), t.data);
    CHECK_FALSE(refused.ok);
    CHECK(SS::ReadPins(t.data).empty());

    // The old save, moved aside in the same root, back in use (the newer one is kept in turn)
    const auto applied = SS::ApplyChosen(kTitle, kClassic, card, aside, t.data, "20261129T140000Z");
    REQUIRE(applied.ok);
    CHECK(Read(Classic(t.SdNand()) / "progress.bin") == "progress-card-old");
    CHECK(Snapshot(aside) == aside_before);
    CHECK(Snapshot(backup) == backup_before);
    CHECK(Read(applied.replaced / "progress.bin") == "progress-internal-new");
    // Its files are marked newest; the pin holds against the internal copy
    CHECK(SS::Sync(t.Options(t.SdNand(), "SD card")).Copied() == 0);
    CHECK(Read(Classic(t.SdNand()) / "progress.bin") == "progress-card-old");
    // Choosing again for the same profile keeps one pin
    REQUIRE(SS::ApplyChosen(kTitle, kClassic, card, backup, t.data, "20261129T150000Z").ok);
    CHECK(SS::ReadPins(t.data).size() == 1);
    CHECK(Snapshot(backup) == backup_before);
}

TEST_CASE("SaveSync: other profiles are named from an emulator's profiles.dat", "[save_sync]") {
    const fs::path dir = fs::temp_directory_path() / ("ss-names-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path nand = dir / "nand";
    fs::create_directories(nand / "system/save/8000000000000010/su/avators");
    std::string data(0x650, '\0');
    // Entry 0: UUID bytes 0x00..0x0F, name "Deck"; entry 1 empty (all zero, skipped)
    for (int b = 0; b < 16; ++b) {
        data[0x10 + b] = static_cast<char>(b);
    }
    const std::string name = "Deck";
    data.replace(0x10 + 0x28, name.size(), name);
    {
        std::ofstream out(nand / "system/save/8000000000000010/su/avators/profiles.dat", std::ios::binary);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    const auto names = Jinx::SaveSync::ReadProfileNames(nand);
    REQUIRE(names.size() == 1);
    CHECK(names.begin()->first == "0F0E0D0C0B0A09080706050403020100");
    CHECK(names.begin()->second == "Deck");
    CHECK(Jinx::SaveSync::ReadProfileNames(dir / "missing").empty());
    fs::remove_all(dir);
}

// ---- Deleting chosen copies ----

namespace {

/// A test backup: a copy of the folder under <data>/test-backups (the front end zips instead).
SS::BackupCopy CopyBackup(const fs::path& data, int* calls = nullptr) {
    return [data, calls](const SS::Candidate& c, fs::path& written) -> std::string {
        if (calls) {
            ++*calls;
        }
        written = data / "test-backups" / std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        fs::create_directories(written.parent_path());
        fs::copy(c.path, written, fs::copy_options::recursive);
        return {};
    };
}

} // namespace

TEST_CASE("SaveSync: only the checked copies go; saves are backed up first, backups are not", "[save_sync]") {
    Tree t{"delete"};
    MakeSave(Classic(t.SdNand()), "card", std::chrono::hours{30});
    MakeSave(Classic(t.SdNand(), kOther), "eden-profile", std::chrono::hours{2});
    MakeSave(Classic(t.own_nand), "internal-new", std::chrono::hours{1}); // newer: synced in
    REQUIRE(SS::Sync(t.Options(t.SdNand(), "SD card")).Copied() == 1);
    Write(t.data / "save-backups" / (std::string{kTitleHex} + " FFEEDDCC 2026-11-01 10-00-00.zip"), "zip", std::chrono::hours{100});
    const auto place = PlaceOf(t, t.SdNand(), "SD card", "eden");
    const auto list = SS::ListCopies(kTitle, kClassic, place, t.data);
    const SS::Candidate* in_use = nullptr;
    const SS::Candidate* replaced = nullptr;
    const SS::Candidate* backup_dir = nullptr;
    const SS::Candidate* zip = nullptr;
    for (const auto& c : list) {
        if (c.in_use) in_use = &c;
        if (c.kind == SS::Candidate::Kind::Replaced) replaced = &c;
        if (c.kind == SS::Candidate::Kind::Backup) backup_dir = &c;
        if (c.kind == SS::Candidate::Kind::BackupZip) zip = &c;
    }
    REQUIRE(in_use != nullptr);
    REQUIRE(replaced != nullptr);
    REQUIRE(backup_dir != nullptr);
    REQUIRE(zip != nullptr);
    const fs::path in_use_path = in_use->path;
    const auto in_use_before = Snapshot(in_use_path);
    const auto eden_before = Snapshot(Classic(t.SdNand(), kOther));
    const auto internal_before = Snapshot(t.own_nand);

    int backups = 0;
    const auto result = SS::DeleteCopies(kTitle, kClassic, place, t.data,
                                         {in_use_path, replaced->path, backup_dir->path, zip->path,
                                          in_use_path /* twice */},
                                         CopyBackup(t.data, &backups));
    CHECK(result.Removed() == 4);
    CHECK(result.Failed() == 0);
    CHECK(backups == 2); // the two save copies, not the backups
    CHECK(result.in_use_deleted);
    for (const auto& item : result.items) {
        const bool save = item.kind == SS::Candidate::Kind::Save || item.kind == SS::Candidate::Kind::Replaced;
        CHECK(save != item.backup.empty());
        CHECK_FALSE(fs::exists(item.path));
    }
    // The in-use save's backup holds it in full
    for (const auto& item : result.items) {
        if (item.path == in_use_path) {
            // (the test backup does not keep file times: compare names and contents)
            auto a = Snapshot(item.backup);
            auto b = in_use_before;
            for (auto* m : {&a, &b}) {
                for (auto& [k, v] : *m) {
                    v = v.substr(0, v.rfind('@'));
                }
            }
            CHECK(a == b);
        }
    }
    // Unchecked copies are untouched; the next start uses the newest remaining one
    CHECK(Snapshot(Classic(t.SdNand(), kOther)) == eden_before);
    CHECK(Snapshot(t.own_nand) == internal_before);
    REQUIRE(result.next_in_use.has_value());
    CHECK(result.next_in_use->path == Classic(t.own_nand));
}

TEST_CASE("SaveSync: a path not listed is refused; a failed backup keeps the save", "[save_sync]") {
    Tree t{"delete-refuse"};
    MakeSave(Classic(t.SdNand()), "card", std::chrono::hours{3});
    MakeSave(Classic(t.own_nand), "internal", std::chrono::hours{5});
    MakeSave(t.SdNand() / "user/save/0000000000000000" / kClassic / "0100000000000001", "other-game", std::chrono::hours{1});
    const auto place = PlaceOf(t, t.SdNand(), "SD card", "eden");
    const auto everything = Snapshot(t.root);

    // Another game's save, a whole save root, a folder that is not there: all refused
    const auto refused = SS::DeleteCopies(kTitle, kClassic, place, t.data,
                                          {t.SdNand() / "user/save/0000000000000000" / kClassic / "0100000000000001",
                                           t.SdNand(), t.root / "nothing"},
                                          CopyBackup(t.data));
    CHECK(refused.Removed() == 0);
    CHECK(refused.Failed() == 3);
    CHECK(Snapshot(t.root) == everything);

    // The backup fails for one save: that one stays, the other goes (partial result reported)
    int calls = 0;
    const auto failing = [&calls](const SS::Candidate& c, fs::path& written) -> std::string {
        ++calls;
        if (c.where == "SD card") {
            return "disk full";
        }
        written = c.path.parent_path() / "../../../../../backup-ok";
        fs::create_directories(written);
        return {};
    };
    const auto partial = SS::DeleteCopies(kTitle, kClassic, place, t.data,
                                          {Classic(t.SdNand()), Classic(t.own_nand)}, failing);
    CHECK(calls == 2);
    CHECK(partial.Removed() == 1);
    CHECK(partial.Failed() == 1);
    CHECK(fs::exists(Classic(t.SdNand())));
    CHECK_FALSE(fs::exists(Classic(t.own_nand)));
    for (const auto& item : partial.items) {
        if (!item.ok) {
            CHECK(item.error.find("disk full") != std::string::npos);
        }
    }
    // A backup that says it worked but wrote nothing does not count
    const auto liar = [](const SS::Candidate&, fs::path& written) -> std::string {
        written = "/nonexistent/backup";
        return {};
    };
    const auto lied = SS::DeleteCopies(kTitle, kClassic, place, t.data, {Classic(t.SdNand())}, liar);
    CHECK(lied.Removed() == 0);
    CHECK(fs::exists(Classic(t.SdNand())));
}

TEST_CASE("SaveSync: deleting a chosen (pinned) save drops its pin", "[save_sync]") {
    Tree t{"delete-pin"};
    MakeSave(Classic(t.SdNand()), "card", std::chrono::hours{3});
    MakeSave(Classic(t.SdNand(), kOther), "eden", std::chrono::hours{300});
    const SS::Root card{t.SdNand(), "SD card", "eden"};
    REQUIRE(SS::ApplyChosen(kTitle, kClassic, card, Classic(t.SdNand(), kOther), t.data).ok);
    REQUIRE(SS::ReadPins(t.data).size() == 1);
    const auto place = PlaceOf(t, t.SdNand(), "SD card", "eden");
    const auto result = SS::DeleteCopies(kTitle, kClassic, place, t.data, {Classic(t.SdNand())}, CopyBackup(t.data));
    CHECK(result.Removed() == 1);
    CHECK(result.in_use_deleted);
    CHECK(SS::ReadPins(t.data).empty());
    // Deleting a backup leaves a pin on the save in place alone
    REQUIRE(SS::ApplyChosen(kTitle, kClassic, card, Classic(t.SdNand(), kOther), t.data).ok);
    const auto backups = SS::ListCopies(kTitle, kClassic, place, t.data);
    std::vector<fs::path> backup_paths;
    for (const auto& c : backups) {
        if (c.kind == SS::Candidate::Kind::Backup) backup_paths.push_back(c.path);
    }
    REQUIRE_FALSE(backup_paths.empty());
    CHECK(SS::DeleteCopies(kTitle, kClassic, place, t.data, backup_paths, CopyBackup(t.data)).Removed() ==
          static_cast<int>(backup_paths.size()));
    CHECK(SS::ReadPins(t.data).size() == 1);
}
