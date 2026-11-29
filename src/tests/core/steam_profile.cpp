// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Integration tests with a fake NAND and a fake Steam install in a temp folder.

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "common/fs/path_util.h"
#include "common/settings.h"
#include "common/stb.h"
#include "common/steam_account.h"
#include "core/hle/service/acc/profile_adopt.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/acc/steam_profile.h"

namespace fs = std::filesystem;
using namespace Service::Account;

namespace {

constexpr u64 IdA = 76561198000000001ULL;
constexpr u64 IdB = 76561198000000002ULL;
constexpr u64 IdC = 76561198000000003ULL;

struct FakeDevice {
    fs::path root;
    fs::path home;
    fs::path nand;
    fs::path steam;

    FakeDevice() {
        root = fs::temp_directory_path() /
               ("JiNX-profile-test-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::remove_all(root);
        home = root / "home";
        nand = root / "nand";
        steam = home / ".local" / "share" / "Steam";
        fs::create_directories(nand);
        fs::create_directories(steam / "config" / "avatarcache");
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, nand);
        Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, nand);
        Settings::values.current_user = 0;
    }
    ~FakeDevice() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    void Accounts(const std::vector<std::tuple<u64, std::string, std::string>>& users) const {
        std::string vdf = "\"users\"\n{\n";
        for (const auto& [id, account, persona] : users) {
            vdf += "\t\"" + std::to_string(id) + "\"\n\t{\n\t\t\"AccountName\"\t\t\"" + account +
                   "\"\n\t\t\"PersonaName\"\t\t\"" + persona +
                   "\"\n\t\t\"MostRecent\"\t\t\"1\"\n\t}\n";
        }
        vdf += "}\n";
        std::ofstream(steam / "config" / "loginusers.vdf") << vdf;
    }

    Common::Steam::EnvGetter Env(std::string account) const {
        std::map<std::string, std::string> vars{{"HOME", home.string()}};
        if (!account.empty()) {
            vars["SteamAppUser"] = account;
        }
        return [vars](const char* name) -> std::optional<std::string> {
            const auto it = vars.find(name);
            return it == vars.end() ? std::nullopt : std::optional<std::string>{it->second};
        };
    }

    void Avatar(u64 id) const {
        std::vector<u8> rgba(32 * 32 * 4, 0x80);
        std::vector<u8> png;
        stbi_write_png_to_func(
            [](void* ctx, void* data, int len) {
                auto* out = static_cast<std::vector<u8>*>(ctx);
                out->insert(out->end(), static_cast<u8*>(data), static_cast<u8*>(data) + len);
            },
            &png, 32, 32, 4, rgba.data(), 32 * 4);
        std::ofstream(steam / "config" / "avatarcache" / (std::to_string(id) + ".png"),
                      std::ios::binary)
            .write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    }

    fs::path UserSaves() const {
        return nand / "user" / "save" / "0000000000000000";
    }

    void Save(const std::string& folder, const std::string& title, const std::string& content) const {
        const auto dir = UserSaves() / folder / title;
        fs::create_directories(dir);
        std::ofstream(dir / "save.bin") << content;
    }
};

std::string Name(const ProfileManager& manager, const Common::UUID& uuid) {
    ProfileBase base{};
    REQUIRE(manager.GetProfileBase(uuid, base));
    return std::string(reinterpret_cast<const char*>(base.username.data()),
                       strnlen(reinterpret_cast<const char*>(base.username.data()),
                               base.username.size()));
}

std::string ReadAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

TEST_CASE("SteamProfile: every launch ensures and selects the account's profile", "[core][steam]") {
    FakeDevice dev;
    dev.Accounts({{IdA, "player_a", "Alpha"}, {IdB, "player_b", "Bravo"}});
    dev.Avatar(IdA);

    ProfileManager manager; // creates the default "Eden" user on an empty NAND
    REQUIRE(manager.GetUserCount() == 1);
    const auto eden = *manager.GetUser(0);
    const auto uuid_a = Common::Steam::ProfileUuidForSteamId(IdA);

    // First launch from account A: created and selected.
    REQUIRE(ApplyLaunchAccount(manager, dev.Env("player_a")) == uuid_a);
    REQUIRE(manager.GetUserCount() == 2);
    REQUIRE(Name(manager, uuid_a) == "Alpha");
    REQUIRE(manager.GetUser(Settings::values.current_user.GetValue()) == uuid_a);
    REQUIRE(manager.GetLastOpenedUser() == uuid_a);
    const auto open = manager.GetOpenUsers();
    REQUIRE(open[0] == uuid_a);
    REQUIRE(open[1].IsInvalid());

    // Avatar converted to a 256x256 JPEG where the acc service reads it.
    const auto jpg = ReadAll(ProfileImagePath(uuid_a));
    REQUIRE_FALSE(jpg.empty());
    int w = 0, h = 0, c = 0;
    REQUIRE(stbi_info_from_memory(reinterpret_cast<const u8*>(jpg.data()),
                                  static_cast<int>(jpg.size()), &w, &h, &c));
    REQUIRE(w == 256);
    REQUIRE(h == 256);

    // Persisted through profiles.dat: a new manager (next process) sees it.
    {
        ProfileManager reloaded;
        REQUIRE(reloaded.UserExists(uuid_a));
        REQUIRE(reloaded.UserExists(eden));
    }

    // Second launch: existing, nothing added.
    REQUIRE(EnsureSteamProfile(manager, IdA, "Alpha", dev.steam / "none.png").result ==
            SteamProfileResult::Existing);
    REQUIRE(ApplyLaunchAccount(manager, dev.Env("player_a")) == uuid_a);
    REQUIRE(manager.GetUserCount() == 2);

    // Account B: no avatar file -> default image (no file written).
    const auto uuid_b = Common::Steam::ProfileUuidForSteamId(IdB);
    REQUIRE(ApplyLaunchAccount(manager, dev.Env("player_b")) == uuid_b);
    REQUIRE(manager.GetUserCount() == 3);
    REQUIRE_FALSE(fs::exists(ProfileImagePath(uuid_b)));
    REQUIRE(manager.GetUser(Settings::values.current_user.GetValue()) == uuid_b);

    // Rename in Steam: name updated, UUID kept.
    dev.Accounts({{IdA, "player_a", "Alpha Renamed"}, {IdB, "player_b", "Bravo"}});
    REQUIRE(EnsureSteamProfile(manager, IdA, "Alpha Renamed", fs::path{}).result ==
            SteamProfileResult::Updated);
    REQUIRE(Name(manager, uuid_a) == "Alpha Renamed");
    REQUIRE(manager.GetUserCount() == 3);

    // A Steam account added to the device later gets its profile on its first launch.
    dev.Accounts({{IdA, "player_a", "Alpha Renamed"},
                  {IdB, "player_b", "Bravo"},
                  {IdC, "player_c", "A name that is much longer than thirty-two bytes"}});
    const auto uuid_c = Common::Steam::ProfileUuidForSteamId(IdC);
    REQUIRE(ApplyLaunchAccount(manager, dev.Env("player_c")) == uuid_c);
    REQUIRE(manager.GetUserCount() == 4);
    REQUIRE(Name(manager, uuid_c) == "A name that is much longer than ");
    REQUIRE(manager.UserExists(eden));
    REQUIRE(Name(manager, uuid_a) == "Alpha Renamed");

    // No Steam account in the environment: unchanged behavior.
    const auto before = Settings::values.current_user.GetValue();
    REQUIRE_FALSE(ApplyLaunchAccount(manager, dev.Env("")));
    REQUIRE(Settings::values.current_user.GetValue() == before);
    REQUIRE(manager.GetUserCount() == 4);
}

TEST_CASE("SteamProfile: full user slots keep the last-opened profile", "[core][steam]") {
    FakeDevice dev;
    dev.Accounts({{IdA, "player_a", "Alpha"}});
    ProfileManager manager;
    while (manager.GetUserCount() < MAX_USERS) {
        REQUIRE(manager.CreateNewUser(Common::UUID::MakeRandom(), "Filler").IsSuccess());
    }
    manager.WriteUserSaveFile();
    Settings::values.current_user = 3;
    const auto users = manager.GetAllUsers();

    REQUIRE_FALSE(ApplyLaunchAccount(manager, dev.Env("player_a")));
    REQUIRE(Settings::values.current_user.GetValue() == 3);
    REQUIRE(manager.GetAllUsers() == users); // nothing deleted or overwritten
    REQUIRE(EnsureSteamProfile(manager, IdA, "Alpha", fs::path{}).result ==
            SteamProfileResult::SlotsFull);
}

TEST_CASE("SteamProfile: profile name rules", "[core][steam]") {
    REQUIRE(SteamProfileName("") == "Player");
    REQUIRE(SteamProfileName("Alpha") == "Alpha");
    REQUIRE(SteamProfileName(std::string(40, 'x')) == std::string(32, 'x'));
}

TEST_CASE("ProfileAdopt: argument parsing", "[core][steam]") {
    const auto parse = [](std::vector<std::string> args, std::string& error) {
        args.insert(args.begin(), "JiNX");
        std::vector<char*> argv;
        for (auto& a : args) {
            argv.push_back(a.data());
        }
        REQUIRE(HasAdoptProfileArg(static_cast<int>(argv.size()), argv.data()));
        return ParseAdoptProfileArgs(static_cast<int>(argv.size()), argv.data(), error);
    };
    std::string error;
    const auto ok = parse({"--adopt-profile", "76561198000000001", "--from",
                           "1d71a484f7d744ce00181985510bb474", "--titles",
                           "0100F2C0115B6000,0x01007EF00011E000", "--dry-run"},
                          error);
    REQUIRE(ok);
    REQUIRE(ok->steam_id == IdA);
    REQUIRE(ok->from_folder == "1D71A484F7D744CE00181985510BB474");
    REQUIRE(ok->titles == std::vector<u64>{0x0100F2C0115B6000ULL, 0x01007EF00011E000ULL});
    REQUIRE(ok->dry_run);

    REQUIRE_FALSE(parse({"--adopt-profile", "abc", "--from", std::string(32, '0')}, error));
    REQUIRE_FALSE(parse({"--adopt-profile", "1", "--from", "short"}, error));
    REQUIRE_FALSE(parse({"--adopt-profile", "1"}, error));
    REQUIRE_FALSE(parse({"--adopt-profile", "1", "--from", std::string(32, 'A'), "--titles", "zz"},
                        error));
}

TEST_CASE("ProfileAdopt: moves chosen titles after a backup, never overwrites", "[core][steam]") {
    FakeDevice dev;
    dev.Accounts({{IdA, "player_a", "Alpha"}});
    ProfileManager manager;
    const std::string old_folder = "1D71A484F7D744CE00181985510BB474";
    const std::string t1 = "0100F2C0115B6000";
    const std::string t2 = "01007EF00011E000";
    const std::string t3 = "0100000000010000";
    dev.Save(old_folder, t1, "save-one");
    dev.Save(old_folder, t2, "save-two");
    dev.Save(old_folder, t3, "save-three");
    // Deep path so the backup needs a long tar name.
    fs::create_directories(dev.UserSaves() / old_folder / t1 / std::string(80, 'd'));
    std::ofstream(dev.UserSaves() / old_folder / t1 / std::string(80, 'd') / "deep.bin") << "deep";

    const auto uuid_a = Common::Steam::ProfileUuidForSteamId(IdA);
    const auto new_folder = SaveFolderName(uuid_a);
    REQUIRE(new_folder == "EE820835234659969D5E9CF522CA8C84");
    const auto save_root = dev.nand / "user" / "save";
    const auto backups = dev.root / "backups";

    AdoptOptions options{.steam_id = IdA,
                         .from_folder = old_folder,
                         .titles = {0x0100F2C0115B6000ULL, 0x0100000000099000ULL},
                         .dry_run = true};

    SECTION("dry run changes nothing") {
        std::ostringstream out;
        REQUIRE(RunAdoptProfile(options, manager, save_root, backups, dev.Env(""), out) == 0);
        REQUIRE(out.str().find("move " + t1) != std::string::npos);
        REQUIRE(out.str().find("skip 0100000000099000") != std::string::npos);
        REQUIRE(out.str().find("Dry run") != std::string::npos);
        REQUIRE_FALSE(manager.UserExists(uuid_a));
        REQUIRE_FALSE(fs::exists(backups));
        REQUIRE(fs::exists(dev.UserSaves() / old_folder / t1 / "save.bin"));
        REQUIRE_FALSE(fs::exists(dev.UserSaves() / new_folder));
    }

    SECTION("real run") {
        // The account already has its own save of t3: it must stay untouched.
        dev.Save(new_folder, t3, "account-own");
        options.dry_run = false;
        options.titles = {0x0100F2C0115B6000ULL, 0x0100000000010000ULL};
        std::ostringstream out;
        REQUIRE(RunAdoptProfile(options, manager, save_root, backups, dev.Env(""), out) == 0);

        REQUIRE(manager.UserExists(uuid_a));
        REQUIRE(Name(manager, uuid_a) == "Alpha");
        REQUIRE(ReadAll(dev.UserSaves() / new_folder / t1 / "save.bin") == "save-one");
        REQUIRE(ReadAll(dev.UserSaves() / new_folder / t1 / std::string(80, 'd') / "deep.bin") ==
                "deep");
        REQUIRE_FALSE(fs::exists(dev.UserSaves() / old_folder / t1));
        REQUIRE(ReadAll(dev.UserSaves() / new_folder / t3 / "save.bin") == "account-own");
        REQUIRE(ReadAll(dev.UserSaves() / old_folder / t3 / "save.bin") == "save-three");
        REQUIRE(ReadAll(dev.UserSaves() / old_folder / t2 / "save.bin") == "save-two");

        // The backup holds the state before the move.
        std::vector<fs::path> tars;
        for (const auto& e : fs::directory_iterator(backups)) {
            tars.push_back(e.path());
        }
        REQUIRE(tars.size() == 1);
        REQUIRE(tars[0].extension() == ".tar");
        const auto tar = ReadAll(tars[0]);
        REQUIRE(tar.size() % 512 == 0);
        REQUIRE(tar.find("save-one") != std::string::npos);
        REQUIRE(tar.find("save/0000000000000000/" + old_folder + "/" + t1 + "/" +
                         std::string(80, 'd') + "/deep.bin") != std::string::npos);
        REQUIRE(tar.find("ustar") != std::string::npos);
    }

    SECTION("all titles when none are named") {
        options.dry_run = false;
        options.titles.clear();
        std::ostringstream out;
        REQUIRE(RunAdoptProfile(options, manager, save_root, backups, dev.Env(""), out) == 0);
        REQUIRE(fs::exists(dev.UserSaves() / new_folder / t1));
        REQUIRE(fs::exists(dev.UserSaves() / new_folder / t2));
        REQUIRE(fs::exists(dev.UserSaves() / new_folder / t3));
        REQUIRE(manager.UserExists(uuid_a));
        REQUIRE(Name(manager, uuid_a) == "Alpha");
    }

    SECTION("unknown old profile") {
        options.from_folder = std::string(32, 'F');
        std::ostringstream out;
        REQUIRE(RunAdoptProfile(options, manager, save_root, backups, dev.Env(""), out) == 1);
    }
}
