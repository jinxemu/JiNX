// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "common/steam_account.h"

namespace fs = std::filesystem;
using namespace Common::Steam;

namespace {

// Placeholder accounts only; no real account data in tests.
constexpr const char* TwoUsersVdf = R"("users"
{
  // a comment
  "76561198000000001"
  {
    "AccountName"    "player_one"
    "PersonaName"    "Player \"One\""
    "RememberPassword"    "1"
    "MostRecent"    "1"
    "Timestamp"    "1700000000"
  }
  "76561198000000002"
  {
    "accountname"    "Player_Two"
    "personaname"    "Two"
    "mostrecent"    "0"
    "Extra"
    {
      "AccountName"    "nested_must_be_ignored"
    }
    "Timestamp"    "1700000100"
  }
}
)";

std::string Vdf(const std::vector<std::pair<std::string, std::string>>& users) {
    std::string out = "\"users\"\n{\n";
    for (const auto& [id, name] : users) {
        out += "\t\"" + id + "\"\n\t{\n\t\t\"AccountName\"\t\t\"" + name +
               "\"\n\t\t\"PersonaName\"\t\t\"P " + name + "\"\n\t}\n";
    }
    return out + "}\n";
}

struct TempHome {
    fs::path path;
    TempHome() {
        static std::atomic<int> counter{};
        path = fs::temp_directory_path() /
               ("JiNX-steam-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(counter++));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempHome() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void WriteVdf(const fs::path& steam_root, const std::string& text) const {
        fs::create_directories(steam_root / "config");
        std::ofstream(steam_root / "config" / "loginusers.vdf") << text;
    }
    fs::path DataSteam() const {
        return path / ".local" / "share" / "Steam";
    }
};

EnvGetter Env(std::map<std::string, std::string> vars) {
    return [vars = std::move(vars)](const char* name) -> std::optional<std::string> {
        const auto it = vars.find(name);
        if (it == vars.end()) {
            return std::nullopt;
        }
        return it->second;
    };
}

} // namespace

TEST_CASE("SteamAccount: UUIDv5 matches RFC 4122", "[common][steam]") {
    // DNS namespace, "www.example.com" -> 2ed6657d-e927-568b-95e1-2665a8aea6a2
    const std::array<u8, 16> dns{0x6b, 0xa7, 0xb8, 0x10, 0x9d, 0xad, 0x11, 0xd1,
                                 0x80, 0xb4, 0x00, 0xc0, 0x4f, 0xd4, 0x30, 0xc8};
    const auto id = Common::UUID{UuidV5(dns, "www.example.com")};
    REQUIRE(id.FormattedString() == "2ed6657d-e927-568b-95e1-2665a8aea6a2");
}

TEST_CASE("SteamAccount: profile UUID is stable per steamid", "[common][steam]") {
    const auto a = ProfileUuidForSteamId(76561198000000001ULL);
    // Golden value: guards the fixed JiNX namespace. Changing it would orphan every profile.
    REQUIRE(a.FormattedString() == "848cca22-f59c-5e9d-9659-4623350882ee");
    REQUIRE(ProfileUuidForSteamId(76561198000000001ULL) == a);
    const auto b = ProfileUuidForSteamId(76561198000000002ULL);
    REQUIRE(b.FormattedString() == "94dc6469-72f8-5adf-a1c9-a0f4f672084b");
    REQUIRE(a != b);
    REQUIRE(a.IsValid());
    REQUIRE((a.uuid[6] >> 4) == 5);
    REQUIRE((a.uuid[8] & 0xC0) == 0x80);
}

TEST_CASE("SteamAccount: name truncation keeps whole code points", "[common][steam]") {
    REQUIRE(TruncateUtf8("abc", 32) == "abc");
    REQUIRE(TruncateUtf8(std::string(40, 'x'), 32) == std::string(32, 'x'));
    REQUIRE(TruncateUtf8("", 32).empty());

    // 31 ASCII + 2-byte char = 33 bytes: the split char is dropped.
    const std::string two_byte = std::string(31, 'a') + "\xC3\xA9";
    REQUIRE(TruncateUtf8(two_byte, 32) == std::string(31, 'a'));
    // 30 ASCII + 2-byte char = 32 bytes: fits exactly.
    const std::string exact = std::string(30, 'a') + "\xC3\xA9";
    REQUIRE(TruncateUtf8(exact, 32) == exact);
    // 30 ASCII + 4-byte char: dropped.
    const std::string four_byte = std::string(30, 'a') + "\xF0\x9F\x8E\xAE";
    REQUIRE(TruncateUtf8(four_byte, 32) == std::string(30, 'a'));
    // Eight 4-byte chars = 32 bytes; nine = 36 -> eight.
    std::string emoji;
    for (int i = 0; i < 9; ++i) {
        emoji += "\xF0\x9F\x8E\xAE";
    }
    REQUIRE(TruncateUtf8(emoji, 32) == emoji.substr(0, 32));
}

TEST_CASE("SteamAccount: loginusers.vdf parsing", "[common][steam]") {
    const auto users = ParseLoginUsersVdf(TwoUsersVdf);
    REQUIRE(users.size() == 2);
    REQUIRE(users[0].steam_id == 76561198000000001ULL);
    REQUIRE(users[0].account_name == "player_one");
    REQUIRE(users[0].persona_name == "Player \"One\"");
    REQUIRE(users[0].most_recent);
    REQUIRE(users[0].timestamp == 1700000000ULL);
    REQUIRE(users[1].steam_id == 76561198000000002ULL);
    REQUIRE(users[1].account_name == "Player_Two"); // lowercase keys, nested block ignored
    REQUIRE(users[1].persona_name == "Two");
    REQUIRE_FALSE(users[1].most_recent);

    REQUIRE(ParseLoginUsersVdf("").empty());
    REQUIRE(ParseLoginUsersVdf("garbage").empty());
    // Truncated file: the complete first entry survives.
    const std::string text = TwoUsersVdf;
    const auto cut = ParseLoginUsersVdf(text.substr(0, text.find("\"Player_Two\"")));
    REQUIRE(cut.size() == 1);
    // Non-numeric ids are skipped.
    REQUIRE(ParseLoginUsersVdf(Vdf({{"notanid", "x"}, {"76561198000000003", "y"}})).size() == 1);
}

TEST_CASE("SteamAccount: launch account from the environment", "[common][steam]") {
    TempHome home;
    home.WriteVdf(home.DataSteam(), TwoUsersVdf);
    const auto h = home.path.string();

    SECTION("SteamAppUser wins over SteamUser, MostRecent is ignored") {
        std::string why;
        const auto acc = ResolveLaunchAccount(
            Env({{"HOME", h}, {"SteamAppUser", "player_two"}, {"SteamUser", "player_one"}}), &why);
        REQUIRE(acc);
        REQUIRE(acc->source == "SteamAppUser");
        REQUIRE(acc->steam_id == 76561198000000002ULL); // case-insensitive name match
        REQUIRE(acc->persona_name == "Two");
        REQUIRE(acc->AvatarPath() ==
                home.DataSteam() / "config" / "avatarcache" / "76561198000000002.png");
    }
    SECTION("SteamUser alone") {
        const auto acc = ResolveLaunchAccount(Env({{"HOME", h}, {"SteamUser", "player_one"}}));
        REQUIRE(acc);
        REQUIRE(acc->source == "SteamUser");
        REQUIRE(acc->steam_id == 76561198000000001ULL);
    }
    SECTION("no variable: nothing, even with MostRecent=1 in the file") {
        std::string why;
        REQUIRE_FALSE(ResolveLaunchAccount(Env({{"HOME", h}}), &why));
        REQUIRE(why == "no account variable set");
        REQUIRE_FALSE(ResolveLaunchAccount(Env({{"HOME", h}, {"SteamAppUser", ""}})));
    }
    SECTION("unknown account name: nothing, reason has no account data") {
        std::string why;
        REQUIRE_FALSE(ResolveLaunchAccount(Env({{"HOME", h}, {"SteamUser", "nobody"}}), &why));
        REQUIRE(why.find("nobody") == std::string::npos);
        REQUIRE(why.find("SteamUser") != std::string::npos);
    }
    SECTION("account added later is found on the next launch") {
        const auto env = Env({{"HOME", h}, {"SteamAppUser", "late_player"}});
        REQUIRE_FALSE(ResolveLaunchAccount(env));
        home.WriteVdf(home.DataSteam(), Vdf({{"76561198000000001", "player_one"},
                                             {"76561198000000002", "player_two"},
                                             {"76561198000000009", "late_player"}}));
        const auto acc = ResolveLaunchAccount(env);
        REQUIRE(acc);
        REQUIRE(acc->steam_id == 76561198000000009ULL);
    }
}

TEST_CASE("SteamAccount: Steam install fallbacks", "[common][steam]") {
    TempHome home;
    const auto h = home.path.string();

    SECTION("~/.steam/steam when ~/.local/share/Steam is missing") {
        home.WriteVdf(home.path / ".steam" / "steam", Vdf({{"76561198000000004", "four"}}));
        const auto acc = ResolveLaunchAccount(Env({{"HOME", h}, {"SteamUser", "four"}}));
        REQUIRE(acc);
        REQUIRE(acc->steam_root == home.path / ".steam" / "steam");
    }
    SECTION("STEAM_COMPAT_CLIENT_INSTALL_PATH first") {
        const auto custom = home.path / "custom-steam";
        home.WriteVdf(custom, Vdf({{"76561198000000005", "five"}}));
        home.WriteVdf(home.DataSteam(), Vdf({{"76561198000000006", "five"}}));
        const auto acc = ResolveLaunchAccount(Env(
            {{"HOME", h}, {"SteamUser", "five"}, {"STEAM_COMPAT_CLIENT_INSTALL_PATH", custom.string()}}));
        REQUIRE(acc);
        REQUIRE(acc->steam_id == 76561198000000005ULL);
    }
    SECTION("a symlinked install is listed once") {
        home.WriteVdf(home.DataSteam(), Vdf({{"76561198000000007", "seven"}}));
        fs::create_directories(home.path / ".steam");
        fs::create_directory_symlink(home.DataSteam(), home.path / ".steam" / "steam");
        REQUIRE(SteamRoots(Env({{"HOME", h}})).size() == 1);
    }
    SECTION("no Steam at all") {
        REQUIRE(SteamRoots(Env({{"HOME", h}})).empty());
        REQUIRE_FALSE(ResolveLaunchAccount(Env({{"HOME", h}, {"SteamUser", "x"}})));
        REQUIRE_FALSE(ResolveLaunchAccount(Env({{"SteamUser", "x"}}))); // no HOME either
    }
}
