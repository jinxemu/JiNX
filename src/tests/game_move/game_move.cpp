// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <catch2/catch_test_macros.hpp>

#include "game_move/game_move.h"

namespace fs = std::filesystem;
using namespace Jinx::GameMove;
namespace CF = Jinx::ContentFinder;

namespace {

// Placeholder files with made-up title ids only; no real games in tests.

constexpr uint64_t kGame = 0x0100AAAA00010000ull;
constexpr uint64_t kOther = 0x0100BBBB00020000ull;

fs::path TempRoot(const char* name) {
    static int counter = 0;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() / ("gm-test-" + std::string{name} + "-" +
                                                std::to_string(stamp) + "-" +
                                                std::to_string(counter++));
    fs::remove_all(dir);
    fs::create_directories(dir);
    return fs::canonical(dir); // macOS: /var is a link to /private/var
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << text;
}

std::string Read(const fs::path& path) {
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

std::string Big(std::size_t size, char seed) {
    std::string s(size, '\0');
    for (std::size_t i = 0; i < size; ++i) {
        s[i] = static_cast<char>(seed + static_cast<char>(i * 31 % 251));
    }
    return s;
}

/// Every file below `dir` (relative, sorted), dot files included.
std::vector<std::string> Files(const fs::path& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it{dir, ec}, end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory()) {
            out.push_back(it->path().lexically_relative(dir).generic_string());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

struct FakeIds {
    std::map<std::string, std::vector<uint64_t>> ids;
    int calls = 0;
    Identify Get() {
        return [this](const fs::path& p) {
            ++calls;
            const auto it = ids.find(p.filename().string());
            return it == ids.end() ? std::vector<uint64_t>{} : it->second;
        };
    }
};

Options Copying() {
    Options o;
    o.force_copy = true;
    o.chunk = 64;
    return o;
}

} // namespace

TEST_CASE("GameMove: XXH64 matches the reference and streams in any pieces", "[game_move]") {
    const auto once = [](const std::string& s) {
        Xxh64 h;
        h.Update(s.data(), s.size());
        return h.Digest();
    };
    CHECK(once("") == 0xEF46DB3751D8E999ull);
    CHECK(once("abc") == 0x44BC2CF5AD770999ull);
    const std::string data = Big(1000, 'a');
    for (const std::size_t piece : {1u, 3u, 7u, 31u, 32u, 33u, 100u, 999u}) {
        Xxh64 h;
        for (std::size_t at = 0; at < data.size(); at += piece) {
            h.Update(data.data() + at, std::min(piece, data.size() - at));
        }
        CHECK(h.Digest() == once(data));
    }
    CHECK(once(data) != once(data.substr(1)));
}

TEST_CASE("GameMove: title ids from file names", "[game_move]") {
    CHECK(ParseTitleId("0100AAAA00010800") == 0x0100AAAA00010800ull);
    CHECK_FALSE(ParseTitleId("0100AAAA0001080"));
    CHECK_FALSE(ParseTitleId("0100AAAA0001080G"));
    CHECK(NameTitleId("Game [v65536][0100aaaa00010800].nsp") == 0x0100AAAA00010800ull);
    CHECK_FALSE(NameTitleId("Game (Update 1.2).nsp"));
    CHECK(BaseTitleId(0x0100AAAA00011001ull) == kGame);
    CHECK(BaseTitleId(0x0100AAAA00010800ull) == kGame);
    CHECK(IsAddOnTitle(0x0100AAAA00010800ull));
    CHECK(IsAddOnTitle(0x0100AAAA00011001ull));
    CHECK_FALSE(IsAddOnTitle(kGame));
    CHECK_FALSE(IsAddOnTitle(kGame + 1)); // a second program of the game
}

TEST_CASE("GameMove: only files that are clearly the game's update or DLC", "[game_move]") {
    const fs::path root = TempRoot("addons");
    FakeIds fake;
    fake.ids["update.nsp"] = {0x0100AAAA00010800ull};
    fake.ids["dlc.nsp"] = {0x0100AAAA00011001ull, 0x0100AAAA00011002ull};
    fake.ids["other update.nsp"] = {0x0100BBBB00020800ull};
    fake.ids["mixed.nsp"] = {0x0100AAAA00011003ull, 0x0100BBBB00021001ull};
    fake.ids["copy of the game.xci"] = {kGame};
    fake.ids["misnamed [0100BBBB00020800].nsp"] = {0x0100AAAA00010800ull};
    for (const char* name : {"update.nsp", "dlc.nsp", "other update.nsp", "mixed.nsp",
                             "copy of the game.xci", "unknown.nsp", "readme.txt",
                             "misnamed [0100BBBB00020800].nsp",
                             "squeezed [0100AAAA00010800][v1].nsz",
                             "other [0100BBBB00021001].xcz"}) {
        Write(root / "switch" / name, "x");
    }
    const auto candidates = ListContainers({root / "switch", root / "switch"});
    CHECK(candidates.size() == 9); // listed once, readme.txt is no container
    const auto files = AddOnFiles(candidates, kGame, fake.Get());
    std::vector<std::string> names;
    for (const auto& f : files) {
        names.push_back(f.filename().string());
    }
    std::sort(names.begin(), names.end());
    CHECK(names == std::vector<std::string>{"dlc.nsp", "squeezed [0100AAAA00010800][v1].nsz",
                                            "update.nsp"});
    // Files named for another game are not even read
    CHECK(fake.calls == 7);
    fs::remove_all(root);
}

TEST_CASE("GameMove: a folder is the game's own only when nothing else is in it", "[game_move]") {
    const fs::path root = TempRoot("item");
    const fs::path games = root / "Emulation/roms/switch";
    FakeIds fake;
    fake.ids["Game.nsp"] = {kGame};
    fake.ids["Game update.nsp"] = {0x0100AAAA00010800ull};
    fake.ids["Other.nsp"] = {kOther};
    Write(games / "Game/Game.nsp", "g");
    Write(games / "Game/updates/Game update.nsp", "u");
    Write(games / "Mixed/Game.nsp", "g");
    Write(games / "Mixed/Other.nsp", "o");
    Write(games / "Loose.nsp", "g");
    Write(games / "Unknown/Game.nsp", "g");
    Write(games / "Unknown/what.nsp", "?");
    Write(root / "Unpacked Game/exefs/main", "m");
    Write(root / "Unpacked Game/romfs/data.bin", "r");

    auto g = FindGameItem(games / "Game/Game.nsp", kGame, {games}, fake.Get());
    CHECK(g.folder);
    CHECK(g.item == games / "Game");
    // A cover of the user's is not the game's: the folder stays, only the game's files move
    Write(games / "Game/cover.jpg", "c");
    g = FindGameItem(games / "Game/Game.nsp", kGame, {games}, fake.Get());
    CHECK_FALSE(g.folder);
    fs::remove(games / "Game/cover.jpg");
    g = FindGameItem(games / "Mixed/Game.nsp", kGame, {games}, fake.Get());
    CHECK_FALSE(g.folder);
    CHECK(g.item == games / "Mixed/Game.nsp");
    g = FindGameItem(games / "Loose.nsp", kGame, {games}, fake.Get());
    CHECK_FALSE(g.folder); // the games folder itself is never the game's
    g = FindGameItem(games / "Unknown/Game.nsp", kGame, {games}, fake.Get());
    CHECK_FALSE(g.folder); // a file that cannot be told apart keeps the folder in place
    g = FindGameItem(games / "Game/Game.nsp", kGame, {root / "elsewhere"}, fake.Get());
    CHECK_FALSE(g.folder); // not inside a games folder of the Library
    g = FindGameItem(root / "Unpacked Game/exefs/main", kGame, {root}, fake.Get());
    CHECK(g.folder);
    CHECK(g.item == root / "Unpacked Game");
    CHECK(g.refusal == Refusal::None);
    // Outside the games folders an unpacked game cannot move: part of it would not run
    g = FindGameItem(root / "Unpacked Game/exefs/main", kGame, {}, fake.Get());
    CHECK_FALSE(g.folder);
    CHECK(g.refusal == Refusal::SharedFolder);
    fs::remove_all(root);
}

TEST_CASE("GameMove: storages, the standard folder and the choices", "[game_move]") {
    const fs::path root = TempRoot("choices");
    const fs::path home = root / "home";
    const fs::path card = root / "media/card";
    const fs::path usb = root / "media/USB";
    fs::create_directories(home);
    fs::create_directories(card / "emulation/ROMS"); // another case: used as it is
    fs::create_directories(usb);
    const std::vector<CF::Drive> drives{{usb, "USB", "u1"}, {card, "SD card", "c1"}};
    const auto storages = Storages(home, drives);
    REQUIRE(storages.size() == 3);
    CHECK(storages[0].internal);
    CHECK(storages[1].label == "SD card");
    CHECK(storages[2].label == "USB");
    CHECK(StandardFolder(storages[0]) == home / "Emulation/roms/switch");
    CHECK(StandardFolder(storages[1]) == card / "emulation/ROMS/switch");

    // Two cards with one label get their folder's name
    const auto two = Storages(home, {{card, "SD card", "a"}, {usb, "SD card", "b"}});
    CHECK(two[1].label == "SD card (USB)");
    CHECK(two[2].label == "SD card (card)");

    // On internal storage, outside the standard folder
    Write(home / "Downloads/Game.nsp", "g");
    GameItem g{home / "Downloads/Game.nsp", home / "Downloads/Game.nsp", false};
    auto c = Choices(g, storages);
    REQUIRE(c.size() == 3);
    CHECK(c[0].text == "Move to SD card");
    CHECK(c[0].folder == card / "emulation/ROMS/switch");
    CHECK(c[1].text == "Move to USB");
    CHECK(c[2].text == "Move to the standard folder");
    CHECK(c[2].same_storage);
    CHECK(c[2].folder == home / "Emulation/roms/switch");

    // In the standard folder of the card (also a folder per game): no standard folder choice
    Write(card / "emulation/ROMS/switch/Game/Game.nsp", "g");
    g = {card / "emulation/ROMS/switch/Game/Game.nsp", card / "emulation/ROMS/switch/Game", true};
    c = Choices(g, storages);
    REQUIRE(c.size() == 2);
    CHECK(c[0].text == "Move to internal storage");
    CHECK(c[1].text == "Move to USB");

    // ~/Emulation is a link to the card (EmuDeck on the SD card): the game is on the card, and
    // internal storage has no standard folder of its own
    fs::create_directory_symlink(card / "emulation", home / "Emulation");
    g = {home / "Emulation/ROMS/switch/Game/Game.nsp", home / "Emulation/ROMS/switch/Game", true};
    CHECK(StorageIndexOf(g.item, storages) == 1);
    c = Choices(g, storages);
    REQUIRE(c.size() == 1);
    CHECK(c[0].text == "Move to USB");
    fs::remove_all(root);
}

TEST_CASE("GameMove: the plan keeps the layout around the game", "[game_move]") {
    const fs::path root = TempRoot("plan");
    const fs::path src = root / "games";
    const fs::path dest = root / "card/Emulation/roms/switch";
    Write(src / "Game.nsp", Big(500, 'g'));
    Write(src / "updates/Game v2.nsp", Big(20, 'u'));
    Write(src / "dlc/Game dlc.nsp", Big(10, 'd'));
    Write(root / "content/UPDATES/Game v3.nsp", Big(30, 'v'));
    Write(root / "content/misc/Game dlc.nsp", Big(40, 'e')); // a second "Game dlc.nsp"
    Write(dest / "updates/Game v1.nsp", "already there");
    const GameItem g{src / "Game.nsp", src / "Game.nsp", false};
    const Plan plan = MakePlan(g,
                               {src / "updates/Game v2.nsp", src / "dlc/Game dlc.nsp",
                                root / "content/UPDATES/Game v3.nsp",
                                root / "content/misc/Game dlc.nsp", dest / "updates/Game v1.nsp",
                                src / "Game.nsp"},
                               dest);
    REQUIRE(plan.items.size() == 5);
    CHECK(plan.items[0].to == dest / "dlc/Game dlc.nsp");
    CHECK(plan.items[1].to == dest / "updates/Game v2.nsp");
    CHECK(plan.items[2].to == dest / "UPDATES/Game v3.nsp");
    CHECK(plan.items[3].to == dest / "Game dlc.nsp");
    CHECK(plan.items[4].game);
    CHECK(plan.items[4].to == dest / "Game.nsp");
    CHECK(plan.new_game_file == dest / "Game.nsp");
    CHECK(plan.bytes == 600);

    // Its own folder moves as one; files inside it are not listed again
    Write(src / "Own/Game.nsp", "g");
    Write(src / "Own/updates/u.nsp", "u");
    const GameItem own{src / "Own/Game.nsp", src / "Own", true};
    const Plan p2 = MakePlan(own, {src / "Own/updates/u.nsp"}, dest);
    REQUIRE(p2.items.size() == 1);
    CHECK(p2.items[0].folder);
    CHECK(p2.items[0].to == dest / "Own");
    CHECK(p2.new_game_file == dest / "Own/Game.nsp");
    CHECK(p2.bytes == 2);
    fs::remove_all(root);
}

TEST_CASE("GameMove: on one file system everything is renamed", "[game_move]") {
    const fs::path root = TempRoot("rename");
    Write(root / "a/Game.nsp", "game");
    Write(root / "a/updates/u.nsp", "update");
    Write(root / "b/Own/Game.xci", "own");
    Write(root / "b/Own/dlc/d.nsp", "dlc");
    const fs::path dest = root / "dest/Emulation/roms/switch";
    Plan plan = MakePlan({root / "a/Game.nsp", root / "a/Game.nsp", false},
                         {root / "a/updates/u.nsp"}, dest);
    int reports = 0;
    Options o;
    o.progress = [&reports](const Progress&) { ++reports; };
    REQUIRE(Execute(plan, o).ok());
    CHECK(reports > 0);
    CHECK(Read(dest / "Game.nsp") == "game");
    CHECK(Read(dest / "updates/u.nsp") == "update");
    CHECK(Files(root / "a").empty());

    plan = MakePlan({root / "b/Own/Game.xci", root / "b/Own", true}, {}, dest);
    REQUIRE(Execute(plan).ok());
    CHECK(Files(dest / "Own") == std::vector<std::string>{"Game.xci", "dlc/d.nsp"});
    CHECK_FALSE(fs::exists(root / "b/Own"));
    fs::remove_all(root);
}

TEST_CASE("GameMove: across file systems each file is copied, checked, then its source goes",
          "[game_move]") {
    const fs::path root = TempRoot("copy");
    const std::string game = Big(10000, 'g');
    Write(root / "src/Game.nsp", game);
    Write(root / "src/updates/u.nsp", Big(300, 'u'));
    const auto old_time = fs::last_write_time(root / "src/Game.nsp") - std::chrono::hours{48};
    fs::last_write_time(root / "src/Game.nsp", old_time);
    const fs::path dest = root / "card/Emulation/roms/switch";
    const Plan plan = MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false},
                               {root / "src/updates/u.nsp"}, dest);
    // While a file is copied its source is still there; after it, never both
    Options o = Copying();
    bool both = false;
    o.progress = [&](const Progress& p) {
        if (p.item == 1 && fs::exists(root / "src/updates/u.nsp") &&
            fs::exists(dest / "updates/u.nsp")) {
            both = true;
        }
    };
    const Result r = Execute(plan, o);
    REQUIRE(r.ok());
    CHECK_FALSE(both);
    CHECK(Read(dest / "Game.nsp") == game);
    CHECK(Read(dest / "updates/u.nsp") == Big(300, 'u'));
    CHECK(Files(root / "src").empty());
    CHECK(Files(dest) == std::vector<std::string>{"Game.nsp", "updates/u.nsp"}); // no temp files
    CHECK(fs::last_write_time(dest / "Game.nsp") == old_time);

    // A folder, file by file
    Write(root / "src2/Own/Game.nsp", Big(700, 'o'));
    Write(root / "src2/Own/updates/u.nsp", Big(70, 'p'));
    fs::create_directories(root / "src2/Own/empty");
    const Plan p2 = MakePlan({root / "src2/Own/Game.nsp", root / "src2/Own", true}, {}, dest);
    REQUIRE(Execute(p2, Copying()).ok());
    CHECK(Read(dest / "Own/Game.nsp") == Big(700, 'o'));
    CHECK(Read(dest / "Own/updates/u.nsp") == Big(70, 'p'));
    CHECK(fs::is_directory(dest / "Own/empty"));
    CHECK_FALSE(fs::exists(root / "src2/Own"));
    fs::remove_all(root);
}

TEST_CASE("GameMove: a failure puts everything back and leaves no partial file", "[game_move]") {
    for (const char* step : {"write", "fsync", "verify", "rename", "remove", "mkdir", "dirsync"}) {
        const fs::path root = TempRoot("fail");
        Write(root / "src/Game.nsp", Big(5000, 'g'));
        Write(root / "src/updates/u.nsp", Big(300, 'u'));
        Write(root / "src/Own/Game.xci", Big(400, 'x'));
        Write(root / "src/Own/dlc/d.nsp", Big(40, 'd'));
        const auto before = Files(root / "src");
        const fs::path dest = root / "card/Emulation/roms/switch";
        fs::create_directories(root / "card");
        // The game (the last item) fails, after the update was moved
        Plan plan = MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false},
                             {root / "src/updates/u.nsp"}, dest);
        Options o = Copying();
        const std::string s{step};
        o.fail = [s, &root, dest](std::string_view at, const fs::path& path) {
            if (s == "mkdir") {
                return at == "mkdir" && path.filename() == "updates";
            }
            if (s == "dirsync") { // the folder the game was just placed in
                return at == "dirsync" && path == dest && fs::exists(dest / "Game.nsp");
            }
            return at == s && path == root / "src/Game.nsp";
        };
        Result r = Execute(plan, o);
        CHECK(r.error == (s == "remove" ? Error::NotWritable : Error::Io));
        CHECK(r.stranded.empty());
        CHECK(Files(root / "src") == before);
        CHECK(Read(root / "src/updates/u.nsp") == Big(300, 'u'));
        CHECK(Files(root / "card").empty());
        CHECK_FALSE(fs::exists(root / "card/Emulation")); // the folders made for it are gone

        // A folder that fails half way
        plan = MakePlan({root / "src/Own/Game.xci", root / "src/Own", true}, {}, dest);
        o.fail = [s, &root](std::string_view at, const fs::path& path) {
            return at == s && path == root / "src/Own/dlc/d.nsp";
        };
        if (s != "mkdir" && s != "dirsync") {
            r = Execute(plan, o);
            CHECK_FALSE(r.ok());
            CHECK(Files(root / "src") == before);
            CHECK(Read(root / "src/Own/Game.xci") == Big(400, 'x'));
            CHECK_FALSE(fs::exists(root / "card/Emulation"));
        }
        // The same on one file system: a rename that fails
        if (s == "rename") {
            Options same;
            same.fail = [&root](std::string_view at, const fs::path& p) {
                return at == "rename" && p == root / "src/Game.nsp";
            };
            r = Execute(MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false},
                                 {root / "src/updates/u.nsp"}, dest),
                        same);
            CHECK(r.error == Error::Io);
            CHECK(Files(root / "src") == before);
            CHECK_FALSE(fs::exists(root / "card/Emulation"));
        }
        fs::remove_all(root);
    }
}

TEST_CASE("GameMove: cancel between and within files puts everything back", "[game_move]") {
    for (const int at_report : {1, 3, 20}) {
        const fs::path root = TempRoot("cancel");
        Write(root / "src/Game.nsp", Big(4000, 'g'));
        Write(root / "src/updates/u.nsp", Big(200, 'u'));
        const auto before = Files(root / "src");
        const fs::path dest = root / "card/switch";
        const Plan plan = MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false},
                                   {root / "src/updates/u.nsp"}, dest);
        std::atomic_bool cancel{false};
        Options o = Copying();
        o.cancel = &cancel;
        int reports = 0;
        bool undone = false;
        o.progress = [&](const Progress& p) {
            undone = undone || p.undoing;
            if (++reports == at_report) {
                cancel = true;
            }
        };
        const Result r = Execute(plan, o);
        CHECK(r.error == Error::Cancelled);
        CHECK(undone);
        CHECK(Files(root / "src") == before);
        CHECK(Read(root / "src/Game.nsp") == Big(4000, 'g'));
        CHECK_FALSE(fs::exists(dest));
        fs::remove_all(root);
    }
}

TEST_CASE("GameMove: not enough space or a missing file changes nothing", "[game_move]") {
    const fs::path root = TempRoot("space");
    Write(root / "src/Game.nsp", Big(1000, 'g'));
    const fs::path dest = root / "card/switch";
    const Plan plan = MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false}, {}, dest);
    Options o = Copying();
    o.free_space = [](const fs::path&) { return std::optional<uint64_t>{(uint64_t{256} << 20)}; };
    Result r = Execute(plan, o);
    CHECK(r.error == Error::NoSpace);
    CHECK(r.needed == SpaceNeeded(1000));
    CHECK(r.available == (uint64_t{256} << 20));
    CHECK(fs::exists(root / "src/Game.nsp"));
    CHECK_FALSE(fs::exists(root / "card/switch"));
    o.free_space = [](const fs::path&) { return std::optional<uint64_t>{uint64_t{1} << 30}; };
    REQUIRE(Execute(plan, o).ok());

    r = Execute(plan, o); // the source is gone now
    CHECK(r.error == Error::Missing);
    CHECK(SpaceNeeded(uint64_t{100} << 30) == (uint64_t{100} << 30) + (uint64_t{1} << 30));
    fs::remove_all(root);
}

TEST_CASE("GameMove: a source that cannot be removed is not copied", "[game_move]") {
    const fs::path root = TempRoot("readonly");
    Write(root / "src/Game.nsp", "g");
    ::chmod((root / "src").c_str(), 0555);
    const Plan plan = MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false}, {},
                               root / "card/switch");
    const Result r = Execute(plan, Copying());
    ::chmod((root / "src").c_str(), 0755);
    if (::geteuid() != 0) { // root may write anyway
        CHECK(r.error == Error::NotWritable);
        CHECK(fs::exists(root / "src/Game.nsp"));
        CHECK_FALSE(fs::exists(root / "card/switch"));
    }
    fs::remove_all(root);
}

TEST_CASE("GameMove: a name already at the destination is asked about", "[game_move]") {
    const fs::path root = TempRoot("clash");
    const fs::path dest = root / "card/switch";
    const auto setup = [&] {
        fs::remove_all(root / "src");
        Write(root / "src/Game.nsp", "new game");
        Write(root / "src/updates/u.nsp", "new update");
        fs::remove_all(dest);
        Write(dest / "Game.nsp", "old game");
        Write(dest / "updates/u.nsp", "old update");
        return MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false},
                        {root / "src/updates/u.nsp"}, dest);
    };
    Plan plan = setup();
    CHECK(Clashes(plan).size() == 2);
    // Never overwritten without a choice
    Result r = Execute(plan, Copying());
    CHECK(r.error == Error::Exists);
    CHECK(Read(dest / "Game.nsp") == "old game");
    CHECK(fs::exists(root / "src/Game.nsp"));

    ResolveClashes(plan, ClashChoice::KeepBoth);
    CHECK(Clashes(plan).empty());
    CHECK(plan.new_game_file == dest / "Game (2).nsp");
    REQUIRE(Execute(plan, Copying()).ok());
    CHECK(Read(dest / "Game.nsp") == "old game");
    CHECK(Read(dest / "Game (2).nsp") == "new game");
    CHECK(Read(dest / "updates/u (2).nsp") == "new update");

    plan = setup();
    ResolveClashes(plan, ClashChoice::Replace);
    REQUIRE(Execute(plan, Copying()).ok());
    CHECK(Read(dest / "Game.nsp") == "new game");
    CHECK(Read(dest / "updates/u.nsp") == "new update");
    CHECK(Files(dest) == std::vector<std::string>{"Game.nsp", "updates/u.nsp"}); // nothing aside

    // Replace, then a failure: the replaced files come back
    plan = setup();
    ResolveClashes(plan, ClashChoice::Replace);
    Options o = Copying();
    o.fail = [&root](std::string_view at, const fs::path& p) {
        return at == "verify" && p == root / "src/Game.nsp";
    };
    CHECK(Execute(plan, o).error == Error::Io);
    CHECK(Read(dest / "Game.nsp") == "old game");
    CHECK(Read(dest / "updates/u.nsp") == "old update");
    CHECK(Read(root / "src/updates/u.nsp") == "new update");
    CHECK(Files(dest) == std::vector<std::string>{"Game.nsp", "updates/u.nsp"});

    // Replace: the old file leaves only once the new one is checked, and comes back on a failure
    // after that
    for (const char* step : {"aside", "rename", "remove"}) {
        plan = setup();
        ResolveClashes(plan, ClashChoice::Replace);
        bool old_gone_early = false;
        o.progress = [&](const Progress& p) {
            if (!p.undoing && p.file == root / "src/Game.nsp" && !fs::exists(dest / "Game.nsp")) {
                old_gone_early = true;
            }
        };
        const std::string st{step};
        o.fail = [&root, st](std::string_view at, const fs::path& p) {
            return at == st && (p == root / "src/Game.nsp" || p == root / "card/switch/Game.nsp");
        };
        CHECK_FALSE(Execute(plan, o).ok());
        CHECK_FALSE(old_gone_early);
        CHECK(Read(dest / "Game.nsp") == "old game");
        CHECK(Read(dest / "updates/u.nsp") == "old update");
        CHECK(Read(root / "src/Game.nsp") == "new game");
        CHECK(Files(dest) == std::vector<std::string>{"Game.nsp", "updates/u.nsp"});
    }

    // A folder: Keep both
    Write(root / "src/Own/Game.nsp", "own");
    Write(dest / "Own/Game.nsp", "old own");
    plan = MakePlan({root / "src/Own/Game.nsp", root / "src/Own", true}, {}, dest);
    ResolveClashes(plan, ClashChoice::KeepBoth);
    CHECK(plan.new_game_file == dest / "Own (2)/Game.nsp");
    REQUIRE(Execute(plan).ok());
    CHECK(Read(dest / "Own (2)/Game.nsp") == "own");
    CHECK(Read(dest / "Own/Game.nsp") == "old own");
    fs::remove_all(root);
}

TEST_CASE("GameMove: files another process has open", "[game_move]") {
    const fs::path root = TempRoot("proc");
    Write(root / "games/Game.nsp", "g");
    Write(root / "games/Own/Game.xci", "x");
    fs::create_directories(root / "proc/100/fd");
    fs::create_directories(root / "proc/200/fd");
    fs::create_directories(root / "proc/self");
    fs::create_symlink(root / "games/Game.nsp", root / "proc/100/fd/5");
    fs::create_symlink(root / "games/Own/Game.xci", root / "proc/200/fd/7");
    fs::create_symlink("pipe:[1234]", root / "proc/200/fd/8");
    CHECK(OpenElsewhere({root / "games/Game.nsp"}, root / "proc", 1) ==
          std::vector<fs::path>{root / "games/Game.nsp"});
    CHECK(OpenElsewhere({root / "games/Game.nsp"}, root / "proc", 100).empty()); // ourselves
    CHECK(OpenElsewhere({root / "games/Own"}, root / "proc", 1) ==
          std::vector<fs::path>{root / "games/Own"});
    CHECK(OpenElsewhere({root / "games/Other.nsp"}, root / "proc", 1).empty());
    CHECK(OpenElsewhere({root / "games/Game.nsp"}, root / "no-proc", 1).empty());
    fs::remove_all(root);
}

TEST_CASE("GameMove: stored paths follow the move", "[game_move]") {
    const std::vector<std::pair<fs::path, fs::path>> moves{
        {"/home/u/Games/Game.nsp", "/card/Emulation/roms/switch/Game.nsp"},
        {"/home/u/Games/Own", "/card/Emulation/roms/switch/Own"}};
    CHECK(MovedPath("/home/u/Games/Game.nsp", moves) ==
          fs::path{"/card/Emulation/roms/switch/Game.nsp"});
    CHECK(MovedPath("/home/u/Games/./Own/sub/x.nsp", moves) ==
          fs::path{"/card/Emulation/roms/switch/Own/sub/x.nsp"});
    CHECK(MovedPath("/home/u/Games/Own", moves) == fs::path{"/card/Emulation/roms/switch/Own"});
    CHECK_FALSE(MovedPath("/home/u/Games/Owner.nsp", moves));
    CHECK_FALSE(MovedPath("/home/u/Games", moves));
}

// ---- The review's cases (REVIEW-3), and the fixes for them ----

TEST_CASE("GameMove: a personal folder is never the game's own", "[game_move]") {
    const fs::path root = TempRoot("rv1");
    FakeIds fake;
    fake.ids["Game.nsp"] = {kGame};
    Write(root / "home/Downloads/Game.nsp", "g");
    Write(root / "home/Downloads/tax-return.pdf", "private");
    Write(root / "home/Downloads/OtherGame/exefs/main", "other unpacked game");
    Write(root / "home/Downloads/homebrew.nro", "nro");
    auto g = FindGameItem(root / "home/Downloads/Game.nsp", kGame, {root / "home"}, fake.Get());
    CHECK_FALSE(g.folder);
    CHECK(g.item == root / "home/Downloads/Game.nsp");
    // Nested games folders: a games folder itself is never the game's folder
    Write(root / "card/Emulation/roms/switch/Game.nsp", "g");
    Write(root / "card/Emulation/roms/switch/notes.txt", "n");
    g = FindGameItem(root / "card/Emulation/roms/switch/Game.nsp", kGame,
                     {root / "card/Emulation/roms", root / "card/Emulation/roms/switch"},
                     fake.Get());
    CHECK_FALSE(g.folder);
    fs::remove_all(root);
}

TEST_CASE("GameMove: a game's folder holds only the game and its add-ons",
          "[game_move]") {
    const fs::path root = TempRoot("own");
    const fs::path games = root / "card";
    FakeIds fake;
    fake.ids["Game.nsp"] = {kGame};
    fake.ids["u.nsp"] = {0x0100AAAA00010800ull};
    const auto own = [&](const fs::path& dir, const std::vector<fs::path>& never = {}) {
        return FindGameItem(dir / "Game.nsp", kGame, {games}, fake.Get(), never).folder;
    };
    const auto fresh = [&](const char* name) {
        const fs::path dir = games / name;
        Write(dir / "Game.nsp", "g");
        Write(dir / "updates/u.nsp", "u");
        return dir;
    };
    CHECK(own(fresh("plain")));
    fs::path d = fresh("nro");
    Write(d / "tool.nro", "x");
    CHECK_FALSE(own(d));
    d = fresh("other unpacked");
    Write(d / "Other/exefs/main", "x");
    CHECK_FALSE(own(d));
    d = fresh("exefs in a container game's folder");
    Write(d / "exefs/main", "x");
    CHECK_FALSE(own(d));
    d = fresh("a cover");
    Write(d / "cover.png", "c");
    CHECK_FALSE(own(d));
    d = fresh("a note");
    Write(d / "readme.txt", "r");
    CHECK_FALSE(own(d));
    d = fresh("a link inside");
    fs::create_symlink(root / "elsewhere", d / "link");
    CHECK_FALSE(own(d));
    d = fresh("a fifo inside");
    REQUIRE(::mkfifo((d / "pipe").c_str(), 0600) == 0);
    CHECK_FALSE(own(d));
    d = fresh("home");
    CHECK_FALSE(own(d, {d}));                // home, a drive root, a standard folder
    CHECK_FALSE(own(d, {d / "updates"}));    // ... or a folder above one
    CHECK(own(d, {games / "Emulation/roms/switch"}));
    fs::remove_all(root);
}

TEST_CASE("GameMove: a folder is never replaced, only kept both", "[game_move]") {
    const fs::path root = TempRoot("rv2");
    const fs::path dest = root / "card/switch";
    Write(root / "src/Games/Game.nsp", "new");
    Write(dest / "Games/Other.nsp", "OTHER GAME");
    Plan plan = MakePlan({root / "src/Games/Game.nsp", root / "src/Games", true}, {}, dest);
    ResolveClashes(plan, ClashChoice::Replace);
    CHECK_FALSE(plan.items[0].replace);
    CHECK(plan.new_game_file == dest / "Games (2)/Game.nsp");
    REQUIRE(Execute(plan, Copying()).ok());
    CHECK(Read(dest / "Games/Other.nsp") == "OTHER GAME");
    CHECK(Read(dest / "Games (2)/Game.nsp") == "new");
    // Even a plan that asks for it does not replace a folder
    Write(root / "src/Games/Game.nsp", "again");
    plan = MakePlan({root / "src/Games/Game.nsp", root / "src/Games", true}, {}, dest);
    plan.items[0].replace = true;
    CHECK(Execute(plan, Copying()).error == Error::Exists);
    CHECK(Read(dest / "Games/Other.nsp") == "OTHER GAME");
    CHECK(Read(root / "src/Games/Game.nsp") == "again");
    fs::remove_all(root);
}

TEST_CASE("GameMove: links are never moved; linked folders are judged where they lead",
          "[game_move]") {
    const fs::path root = TempRoot("rv3");
    Write(root / "data/Game.nsp", "real data");
    fs::create_directories(root / "src");
    fs::create_symlink("../data/Game.nsp", root / "src/Game.nsp");
    const fs::path dest = root / "card/Emulation/roms/switch";
    // The game is a link: refused, nothing changes
    FakeIds fake;
    const auto g = FindGameItem(root / "src/Game.nsp", kGame, {root / "src"}, fake.Get());
    CHECK(g.refusal == Refusal::Link);
    Plan plan = MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false}, {}, dest);
    CHECK(Execute(plan, Copying()).error == Error::Symlink);
    CHECK(fs::is_symlink(root / "src/Game.nsp"));
    CHECK(Read(root / "data/Game.nsp") == "real data");
    CHECK_FALSE(fs::exists(root / "card/Emulation"));
    // A folder holding a link or a FIFO is refused too
    Write(root / "own/Game.nsp", "g");
    fs::create_symlink(root / "data", root / "own/link");
    plan = MakePlan({root / "own/Game.nsp", root / "own", true}, {}, dest);
    CHECK(Execute(plan, Copying()).error == Error::Symlink);
    fs::remove(root / "own/link");
    REQUIRE(::mkfifo((root / "own/pipe").c_str(), 0600) == 0);
    CHECK(Execute(plan, Copying()).error == Error::NotRegular);
    CHECK(Read(root / "own/Game.nsp") == "g");
    // A game reached through a linked folder moves from its real place
    fs::create_directory_symlink(root / "data", root / "linked");
    const auto real = FindGameItem(root / "linked/Game.nsp", kGame, {}, fake.Get());
    CHECK(real.refusal == Refusal::None);
    CHECK(real.file == root / "data/Game.nsp");
    plan = MakePlan(real, {}, dest);
    REQUIRE(Execute(plan, Copying()).ok());
    CHECK(Read(dest / "Game.nsp") == "real data");
    CHECK_FALSE(fs::exists(root / "data/Game.nsp"));
    fs::remove_all(root);
}

TEST_CASE("GameMove: MovedPath matches whole names only", "[game_move]") {
    std::vector<std::pair<fs::path, fs::path>> m{{"/a/b", "/x/b"}};
    CHECK_FALSE(MovedPath("/a/bc", m).has_value());
    CHECK(MovedPath("/a/b/c", m) == fs::path{"/x/b/c"});
    CHECK_FALSE(MovedPath("/a/b/../bc", m).has_value());
}

TEST_CASE("GameMove: a rename across a bind mount (EXDEV) copies instead", "[game_move]") {
    const fs::path root = TempRoot("exdev");
    Write(root / "src/Game.nsp", Big(900, 'g'));
    Write(root / "src/Own/Game.xci", Big(90, 'x'));
    const fs::path dest = root / "dest";
    Options o;
    o.fail = [](std::string_view at, const fs::path&) { return at == "exdev"; };
    REQUIRE(Execute(MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false}, {}, dest), o)
                .ok());
    REQUIRE(Execute(MakePlan({root / "src/Own/Game.xci", root / "src/Own", true}, {}, dest), o)
                .ok());
    CHECK(Read(dest / "Game.nsp") == Big(900, 'g'));
    CHECK(Read(dest / "Own/Game.xci") == Big(90, 'x'));
    CHECK(Files(root / "src").empty());
    CHECK(Files(dest) == std::vector<std::string>{"Game.nsp", "Own/Game.xci"});
    fs::remove_all(root);
}

TEST_CASE("GameMove: renames never replace", "[game_move]") {
    const fs::path root = TempRoot("noreplace");
    Write(root / "a.nsp", "a");
    Write(root / "b.nsp", "b");
    fs::create_directories(root / "da/x");
    fs::create_directories(root / "db");
    CHECK(RenameNoReplace(root / "a.nsp", root / "b.nsp") == -1);
    CHECK(errno == EEXIST);
    CHECK(Read(root / "b.nsp") == "b");
    CHECK(RenameNoReplace(root / "da", root / "db") == -1);
    CHECK(fs::exists(root / "da/x"));
    CHECK(RenameNoReplace(root / "a.nsp", root / "c.nsp") == 0);
    CHECK(Read(root / "c.nsp") == "a");
    CHECK_FALSE(fs::exists(root / "a.nsp"));
    fs::remove_all(root);
}

namespace {

struct Killed {};

std::string JournalRecord(char kind, const std::vector<fs::path>& p) {
    std::string out(1, kind);
    for (std::size_t i = 0; i < 4; ++i) {
        const std::string text = i < p.size() ? p[i].string() : std::string{};
        out += ' ' + std::to_string(text.size()) + ':' + text;
    }
    return out + '\n';
}

} // namespace

TEST_CASE("GameMove: a move cut short is put back from its journal", "[game_move]") {
    for (const bool copy : {true, false}) {
        for (const int at_report : {2, 5, 12, 30}) {
            const fs::path root = TempRoot("journal");
            Write(root / "src/Game.nsp", Big(3000, 'g'));
            Write(root / "src/updates/u.nsp", Big(500, 'u'));
            Write(root / "src/dlc/d.nsp", Big(100, 'd'));
            const auto before = Files(root / "src");
            const fs::path dest = root / "card/Emulation/roms/switch";
            const fs::path journal = root / "state/move-journal";
            const Plan plan = MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false},
                                       {root / "src/updates/u.nsp", root / "src/dlc/d.nsp"}, dest);
            Options o = copy ? Copying() : Options{};
            o.journal = journal;
            int reports = 0;
            o.progress = [&](const Progress&) {
                if (++reports == at_report) {
                    throw Killed{}; // the process dies here
                }
            };
            bool killed = false;
            try {
                (void)Execute(plan, o);
            } catch (const Killed&) {
                killed = true;
            }
            CHECK((killed || (!copy && at_report > 2))); // cut short where it was meant to be
            if (killed) {
                CHECK(fs::exists(journal));
                const Recovery r = RecoverJournal(journal);
                CHECK(r.found);
                CHECK_FALSE(r.finished);
                CHECK(r.result.stranded.empty());
            }
            CHECK_FALSE(fs::exists(journal));
            if (killed) {
                CHECK(Files(root / "src") == before);
                CHECK(Read(root / "src/Game.nsp") == Big(3000, 'g'));
                CHECK(Read(root / "src/updates/u.nsp") == Big(500, 'u'));
                CHECK_FALSE(fs::exists(root / "card/Emulation"));
            }
            CHECK_FALSE(RecoverJournal(journal).found);
            fs::remove_all(root);
        }
    }
}

TEST_CASE("GameMove: a move that had finished is completed from its journal", "[game_move]") {
    const fs::path root = TempRoot("journal-done");
    const fs::path journal = root / "move-journal";
    Write(root / "dest/Game.nsp", "new");
    Write(root / "dest/.Game.nsp.jinx-old", "old");
    Write(root / "dest/.u.nsp.jinx-part", "partial");
    std::string text = "JINX-MOVE 1\n";
    text += JournalRecord('c', {root / "src/Game.nsp", root / "dest/Game.nsp",
                                root / "dest/.Game.nsp.jinx-part", root / "dest/.Game.nsp.jinx-old"});
    text += JournalRecord('c', {root / "src/u.nsp", root / "dest/u.nsp", root / "dest/.u.nsp.jinx-part"});
    text += JournalRecord('d', {});
    Write(journal, text);
    const Recovery r = RecoverJournal(journal);
    CHECK(r.found);
    CHECK(r.finished);
    CHECK(Files(root / "dest") == std::vector<std::string>{"Game.nsp"});
    CHECK_FALSE(fs::exists(journal));

    // A journal cut in the middle of a record: the steps before it are put back
    Write(root / "src2/Game.nsp", "g");
    fs::create_directories(root / "dest2");
    REQUIRE(RenameNoReplace(root / "src2/Game.nsp", root / "dest2/Game.nsp") == 0);
    text = "JINX-MOVE 1\n" + JournalRecord('n', {root / "src2/Game.nsp", root / "dest2/Game.nsp"});
    text += "c 12:/half/writ";
    Write(journal, text);
    CHECK(RecoverJournal(journal).found);
    CHECK(Read(root / "src2/Game.nsp") == "g");
    CHECK_FALSE(fs::exists(root / "dest2/Game.nsp"));
    // Something else at that path is left alone
    Write(journal, "not a journal");
    CHECK_FALSE(RecoverJournal(journal).found);
    CHECK(fs::exists(journal));
    fs::remove_all(root);
}

TEST_CASE("GameMove: the move lock is one holder's, and dies with it", "[game_move]") {
    const fs::path root = TempRoot("lock");
    const fs::path lock_file = root / "data/JiNX/game-move/lock";
    const fs::path info = root / "run/JiNX/move.lock";
    MoveLock lock_info;
    lock_info.title_id = "0100AAAA00010000";
    lock_info.paths = {root / "games/Own", root / "card/switch/Own"};
    CHECK_FALSE(MoveFlockHeld(lock_file));
    {
        MoveFlock a{lock_file};
        MoveFlock b{lock_file};
        REQUIRE(a.TryLock());
        CHECK_FALSE(b.TryLock()); // one move or recovery at a time
        CHECK(MoveFlockHeld(lock_file));
        REQUIRE(WriteLockInfo(info, lock_info));
        const auto held = ReadLock(info, lock_file);
        REQUIRE(held.has_value());
        CHECK(held->title_id == lock_info.title_id);
        CHECK(held->paths.size() == 2);
        CHECK(LockBlocks(*held, "0100AAAA00010800", {}));          // same game (its update's id)
        CHECK(LockBlocks(*held, "", root / "games/Own/Game.nsp")); // a file being moved
        CHECK(LockBlocks(*held, "", root / "card/switch/Own/Game.nsp"));
        CHECK_FALSE(LockBlocks(*held, "0100BBBB00020000", root / "games/Other.nsp"));
        CHECK_FALSE(LockBlocks(*held, "", root / "games/Owner.nsp"));
    }
    // Released: an info file left behind means nothing
    CHECK_FALSE(MoveFlockHeld(lock_file));
    CHECK_FALSE(ReadLock(info, lock_file).has_value());

    // A process that dies holding it (a crash) leaves it free; while it lives it is held
    int ready[2];
    int go[2];
    REQUIRE(::pipe(ready) == 0);
    REQUIRE(::pipe(go) == 0);
    const pid_t child = ::fork();
    if (child == 0) {
        MoveFlock c{lock_file};
        const char ok = c.TryLock() ? 'y' : 'n';
        (void)!::write(ready[1], &ok, 1);
        char wait;
        (void)!::read(go[0], &wait, 1);
        ::_exit(0); // no unlock: the kernel drops it
    }
    char ok = 0;
    REQUIRE(::read(ready[0], &ok, 1) == 1);
    CHECK(ok == 'y');
    CHECK(MoveFlockHeld(lock_file));
    MoveFlock d{lock_file};
    CHECK_FALSE(d.TryLock());
    (void)!::write(go[1], "x", 1);
    ::waitpid(child, nullptr, 0);
    CHECK(d.TryLock());
    for (const int fd : {ready[0], ready[1], go[0], go[1]}) {
        ::close(fd);
    }
    fs::remove_all(root);
}

TEST_CASE("GameMove: a folder fsync that is not supported is no failure", "[game_move]") {
    const fs::path root = TempRoot("dirsync");
    Write(root / "src/Game.nsp", Big(700, 'g'));
    const fs::path dest = root / "fuse/switch";
    Options o = Copying();
    o.fail = [](std::string_view at, const fs::path&) { return at == "dirsync-unsupported"; };
    REQUIRE(Execute(MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false}, {}, dest), o)
                .ok());
    CHECK(Read(dest / "Game.nsp") == Big(700, 'g'));
    CHECK_FALSE(fs::exists(root / "src/Game.nsp"));
    fs::remove_all(root);
}

TEST_CASE("GameMove: a journal already there stops a move and is not overwritten", "[game_move]") {
    const fs::path root = TempRoot("journal-there");
    const fs::path journal = root / "state/journal";
    Write(journal, "JINX-MOVE 1\n" + JournalRecord('n', {root / "a", root / "b"}));
    const std::string before = Read(journal);
    Write(root / "src/Game.nsp", "g");
    Options o;
    o.journal = journal;
    const Result r =
        Execute(MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false}, {}, root / "dest"), o);
    CHECK(r.error == Error::JournalExists);
    CHECK(Read(journal) == before);
    CHECK(Read(root / "src/Game.nsp") == "g");
    CHECK_FALSE(fs::exists(root / "dest"));
    CHECK(JournalPaths(journal) == std::vector<fs::path>{root / "a", root / "b"});
    fs::remove_all(root);
}

TEST_CASE("GameMove: recovery waits for the card the move used", "[game_move]") {
    const fs::path root = TempRoot("journal-card");
    const fs::path card = root / "media/card";
    fs::create_directories(card);
    Write(root / "src/Game.nsp", Big(3000, 'g'));
    Write(root / "src/updates/u.nsp", Big(500, 'u'));
    const fs::path dest = card / "Emulation/roms/switch";
    const fs::path journal = root / "state/journal";
    const CF::Drive sd{card, "SD card", "1234-ABCD"};
    Options o = Copying();
    o.journal = journal;
    o.drives = {sd};
    int reports = 0;
    o.progress = [&](const Progress&) {
        if (++reports == 20) {
            throw Killed{}; // in the game's copy, after the update was moved
        }
    };
    bool killed = false;
    try {
        (void)Execute(MakePlan({root / "src/Game.nsp", root / "src/Game.nsp", false},
                               {root / "src/updates/u.nsp"}, dest),
                      o);
    } catch (const Killed&) {
        killed = true;
    }
    REQUIRE(killed);
    REQUIRE(fs::exists(dest / "updates/u.nsp"));
    REQUIRE_FALSE(fs::exists(root / "src/updates/u.nsp"));
    const auto on_disk = Files(root);

    // The card is out: nothing is touched, the journal stays, and it says which card
    Recovery r = RecoverJournal(journal, {});
    CHECK(r.found);
    CHECK(r.pending);
    CHECK_FALSE(r.complete());
    REQUIRE(r.missing.size() == 1);
    CHECK(r.missing[0].label == "SD card");
    CHECK(r.missing[0].uuid == "1234-ABCD");
    CHECK(Files(root) == on_disk);
    // Another card at the same place: the same
    r = RecoverJournal(journal, {{card, "SD card", "9999-0000"}});
    CHECK(r.pending);
    CHECK(Files(root) == on_disk);
    // The card is back: the move is put back
    r = RecoverJournal(journal, {sd});
    CHECK(r.found);
    CHECK_FALSE(r.pending);
    CHECK(r.complete());
    CHECK(Read(root / "src/updates/u.nsp") == Big(500, 'u'));
    CHECK(Read(root / "src/Game.nsp") == Big(3000, 'g'));
    CHECK_FALSE(fs::exists(dest / "updates/u.nsp"));
    CHECK_FALSE(fs::exists(journal));
    fs::remove_all(root);
}

TEST_CASE("GameMove: a differing file at a target is kept and told", "[game_move]") {
    const fs::path root = TempRoot("leftover");
    const fs::path journal = root / "journal";
    Write(root / "src/Game.nsp", "the game");
    Write(root / "dest/Game.nsp", "something else");
    Write(journal, "JINX-MOVE 1\n" + JournalRecord('c', {root / "src/Game.nsp", root / "dest/Game.nsp",
                                                          root / "dest/.Game.nsp.jinx-part"}));
    const Recovery r = RecoverJournal(journal);
    CHECK(r.found);
    CHECK_FALSE(r.complete());
    CHECK(r.result.leftovers == std::vector<fs::path>{root / "dest/Game.nsp"});
    CHECK(Read(root / "dest/Game.nsp") == "something else");
    CHECK(Read(root / "src/Game.nsp") == "the game");
    fs::remove_all(root);
}
