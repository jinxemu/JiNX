// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "steam_shortcuts/app_art.h"
#include "steam_shortcuts/appid.h"
#include "steam_shortcuts/json.h"
#include "steam_shortcuts/launch_options.h"
#include "steam_shortcuts/list_games.h"
#include "steam_shortcuts/offline_backend.h"
#include "steam_shortcuts/plan.h"
#include "steam_shortcuts/state.h"
#include "steam_shortcuts/steam_paths.h"
#include "steam_shortcuts/sync.h"
#include "steam_shortcuts/vdf.h"

namespace fs = std::filesystem;
using namespace Jinx::SteamShortcuts;

namespace {

// Placeholder paths, titles and accounts only; no real user or game data in tests.
constexpr const char* AppImage = "/home/deck/Applications/JiNX.AppImage";
constexpr uint32_t AccountA = 11111111;
constexpr uint32_t AccountB = 22222222;

// ---- sample shortcuts.vdf, written byte by byte (independent of the module's writer) ----

class VdfBytes {
public:
    VdfBytes& Map(const std::string& key) {
        out.push_back('\x00');
        Key(key);
        return *this;
    }
    VdfBytes& Str(const std::string& key, const std::string& value) {
        out.push_back('\x01');
        Key(key);
        out += value;
        out.push_back('\0');
        return *this;
    }
    VdfBytes& Int(const std::string& key, uint32_t v) {
        out.push_back('\x02');
        Key(key);
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
        }
        return *this;
    }
    VdfBytes& End() {
        out.push_back('\x08');
        return *this;
    }
    // One shortcut entry as Steam writes it. `lower` uses the lower-case keys Steam writes back
    // for some fields.
    VdfBytes& Entry(int index, uint32_t appid, const std::string& name, const std::string& exe,
                    const std::string& opts, bool lower = false, uint32_t last_play = 0) {
        Map(std::to_string(index));
        Int("appid", appid);
        Str(lower ? "appname" : "AppName", name);
        Str(lower ? "exe" : "Exe", "\"" + exe + "\"");
        Str("StartDir", "\"" + fs::path{exe}.parent_path().string() + "/\"");
        Str("icon", "");
        Str("ShortcutPath", "");
        Str("LaunchOptions", opts);
        Int("IsHidden", 0);
        Int("AllowDesktopConfig", 1);
        Int("AllowOverlay", 1);
        Int("OpenVR", 0);
        Int("Devkit", 0);
        Str("DevkitGameID", "");
        Int("DevkitOverrideAppID", 0);
        Int("LastPlayTime", last_play);
        Str("FlatpakAppID", "");
        Str("sortas", "");
        Map("tags").Str("0", "Favorites").End();
        End();
        return *this;
    }
    std::string out;

private:
    void Key(const std::string& key) {
        out += key;
        out.push_back('\0');
    }
};

// A fresh folder per test.
fs::path TempDir(const char* name) {
    static std::atomic<int> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() /
                   ("JiNX-sc-" + std::string{name} + "-" + std::to_string(stamp) + "-" +
                    std::to_string(counter++));
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}

std::string ReadText(const fs::path& path) {
    return Vdf::ReadFile(path).value_or("");
}

Game MakeGame(std::string tid, std::string title, std::string file) {
    return Game{std::move(tid), std::move(title), std::move(file), {}, "1.0.0"};
}

const Game Botw = MakeGame("01007EF00011E000", "The Legend of Zelda: Breath of the Wild",
                           "/games/botw.nsp");
const Game Smo = MakeGame("0100000000010000", "Super Mario Odyssey", "/run/media/sd card/smo.xci");
const Game Mk8 = MakeGame("0100152000022000", "Mario Kart\xE2\x84\xA2 8 Deluxe", "/games/mk8.nsp");

SyncOptions Options() {
    SyncOptions o;
    o.exe = AppImage;
    return o;
}

const Shortcut* FindByAppid(const std::vector<Shortcut>& list, uint32_t appid) {
    for (const auto& s : list) {
        if (s.appid == appid) {
            return &s;
        }
    }
    return nullptr;
}

const Shortcut* FindByName(const std::vector<Shortcut>& list, const std::string& name) {
    for (const auto& s : list) {
        if (s.name == name) {
            return &s;
        }
    }
    return nullptr;
}

int Count(const std::vector<Action>& actions, ActionKind kind) {
    return static_cast<int>(std::count_if(actions.begin(), actions.end(),
                                          [kind](const Action& a) { return a.kind == kind; }));
}

// Plans, applies to the backend, and returns the plan.
std::vector<Action> Sync(OfflineBackend& backend, AccountState& state,
                         const std::vector<Game>& games, const SyncOptions& options,
                         const std::map<std::string, ArtSet>& art = {}) {
    const auto existing = backend.List();
    REQUIRE(existing.has_value());
    auto plan = PlanSync(games, *existing, state, options);
    const auto report = ApplyPlan(plan, backend, state, art);
    CHECK(report.failures.empty());
    return plan;
}

// The serialized entry of one shortcut, to show it was not touched.
std::string EntryBytes(OfflineBackend& backend, uint32_t appid) {
    auto doc = Vdf::ParseBinary(backend.Serialize());
    REQUIRE(doc.has_value());
    for (const auto& e : Vdf::ShortcutsMap(*doc).children) {
        const auto* id = e.Find("appid");
        if (id != nullptr && id->AsUInt32() == appid) {
            auto copy = e;
            copy.key = "x"; // the index may change when another entry goes
            return Vdf::WriteBinary({copy});
        }
    }
    return {};
}

} // namespace

TEST_CASE("SteamShortcuts: crc32 and shortcut appids", "[steam_shortcuts]") {
    CHECK(Crc32("123456789") == 0xCBF43926u);
    // Same as zlib.crc32(b'"<exe>"<name>') | 0x80000000
    CHECK(ShortcutAppId(AppImage, "Super Mario Odyssey") == 0xA3AC1127u);
    CHECK((ShortcutAppId("/x", "y") & 0x80000000u) != 0);
    CHECK(ShortcutGameId(0xA3AC1127u) == ((0xA3AC1127ull << 32) | 0x02000000ull));
    CHECK(SignedAppId(0xA3AC1127u) < 0);
    CHECK(GridFileName(42, ArtKind::Grid) == "42p.png");
    CHECK(GridFileName(42, ArtKind::Wide) == "42.png");
    CHECK(GridFileName(42, ArtKind::Hero) == "42_hero.png");
    CHECK(GridFileName(42, ArtKind::Logo) == "42_logo.png");
    CHECK(GridFileName(42, ArtKind::Icon) == "42_icon.png");
}

TEST_CASE("SteamShortcuts: binary VDF reads Steam's file and writes it back byte for byte",
          "[steam_shortcuts]") {
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0xA0000001u, "RetroArch", "/usr/bin/retroarch", "", false, 1700000000)
        .Entry(1, 0xB0000002u, "Edinx \xE2\x80\x93 Super Mario Odyssey", AppImage,
               "-f -g \"/run/media/sd card/smo.xci\"", true)
        .End()
        .End();

    const auto doc = Vdf::ParseBinary(b.out);
    REQUIRE(doc.has_value());
    CHECK(Vdf::WriteBinary(*doc) == b.out);

    const auto list = Vdf::ShortcutsFromNodes(*doc);
    REQUIRE(list.size() == 2);
    CHECK(list[0].appid == 0xA0000001u);
    CHECK(list[0].name == "RetroArch");
    CHECK(list[0].exe == "/usr/bin/retroarch");
    CHECK(list[0].start_dir == "/usr/bin/");
    REQUIRE(list[0].tags.size() == 1);
    CHECK(list[0].tags[0] == "Favorites");
    // Lower-case keys Steam writes back are read too.
    CHECK(list[1].name == "Edinx \xE2\x80\x93 Super Mario Odyssey");
    CHECK(list[1].exe == AppImage);
    CHECK(list[1].launch_options == "-f -g \"/run/media/sd card/smo.xci\"");

    // Truncated or unknown data fails instead of guessing.
    CHECK_FALSE(Vdf::ParseBinary(b.out.substr(0, b.out.size() - 1)).has_value());
    CHECK_FALSE(Vdf::ParseBinary(std::string{"\x09key\0", 5}).has_value());
    CHECK_FALSE(Vdf::ParseBinary("").has_value());
}

TEST_CASE("SteamShortcuts: binary VDF entry without an appid gets Steam's computed one",
          "[steam_shortcuts]") {
    VdfBytes b;
    b.Map("shortcuts").Map("0").Str("AppName", "Super Mario Odyssey");
    b.Str("Exe", std::string{"\""} + AppImage + "\"").End().End().End();
    const auto doc = Vdf::ParseBinary(b.out);
    REQUIRE(doc.has_value());
    const auto list = Vdf::ShortcutsFromNodes(*doc);
    REQUIRE(list.size() == 1);
    CHECK(list[0].appid == 0xA3AC1127u);
}

TEST_CASE("SteamShortcuts: text VDF (loginusers, registry)", "[steam_shortcuts]") {
    const auto doc = Vdf::ParseText(R"("Registry"
{
  // comment
  "HKCU" { "Software" { "Valve" { "Steam" {
    "ActiveProcess" { "pid" "1234" "ActiveUser" "11111111" }
    "Name" "with \"quote\""
  } } } }
})");
    const auto* active =
        doc.FindPath({"registry", "hkcu", "software", "valve", "steam", "activeprocess", "activeuser"});
    REQUIRE(active != nullptr);
    CHECK(active->value == "11111111");
    const auto* name = doc.FindPath({"Registry", "HKCU", "Software", "Valve", "Steam", "Name"});
    REQUIRE(name != nullptr);
    CHECK(name->value == "with \"quote\"");
}

TEST_CASE("SteamShortcuts: list-games JSON", "[steam_shortcuts]") {
    // As src/yuzu/list_games.cpp writes it (QJsonDocument::Indented; non-ASCII stays UTF-8).
    const std::string json = R"([
    {
        "dlc": [],
        "emulator": "JiNX",
        "file": "/games/mk8.nsp",
        "format": "nsp",
        "icon": "/home/deck/.cache/JiNX/icons/0100152000022000.png",
        "id": "0100152000022000",
        "launch": {
            "args": ["--program-id", "0100152000022000", "-f", "-g", "/games/mk8.nsp"],
            "exe": "/home/deck/Applications/JiNX.AppImage"
        },
        "system": "switch",
        "title": "Mario Kart™ 8 Deluxe",
        "title_id": "0100152000022000",
        "updates": [{"enabled": true, "version": "3.0.1"}],
        "version": "3.0.1"
    },
    {
        "file": "/games/homebrew.nro",
        "icon": null,
        "id": "0500000000000abc",
        "launch": {"args": [], "exe": "/home/deck/Applications/JiNX.AppImage"},
        "title": "Homebrew \"Tool\"",
        "title_id": "0500000000000abc",
        "version": null
    },
    {"title": "no id", "file": "/x.nsp"}
])";
    const auto list = ParseListGames(json);
    REQUIRE(list.has_value());
    CHECK(list->exe == AppImage);
    REQUIRE(list->games.size() == 2);
    CHECK(list->games[0].title == "Mario Kart\xE2\x84\xA2 8 Deluxe");
    CHECK(list->games[0].icon_png == "/home/deck/.cache/JiNX/icons/0100152000022000.png");
    CHECK(list->games[0].version == "3.0.1");
    CHECK(list->games[1].title_id == "0500000000000ABC");
    CHECK(list->games[1].title == "Homebrew \"Tool\"");
    CHECK(list->games[1].icon_png.empty());
    CHECK(list->games[1].version.empty());

    const auto args = LaunchArgs(list->games[0]);
    REQUIRE(args.size() == 5);
    CHECK(args[0] == "--program-id");
    CHECK(args[4] == "/games/mk8.nsp");

    CHECK_FALSE(ParseListGames("{}").has_value());
    CHECK_FALSE(ParseListGames("[1,").has_value());
    CHECK(ParseListGames("[]")->games.empty());
}

TEST_CASE("SteamShortcuts: JSON parser edge cases", "[steam_shortcuts]") {
    const auto v = Json::Parse(R"({"a": "🎮 x", "b": -1.5e2, "c": [true, false, null]})");
    REQUIRE(v.has_value());
    CHECK(v->StringOr("a") == "\xF0\x9F\x8E\xAE x");
    CHECK(v->NumberOr("b") == -150.0);
    CHECK(v->Find("c")->array.size() == 3);
    CHECK_FALSE(Json::Parse(R"({"a": 1} x)").has_value());
    CHECK_FALSE(Json::Parse(R"("\ud83c")").has_value());
    CHECK_FALSE(Json::Parse("[01]").has_value());
}

TEST_CASE("SteamShortcuts: launch options keep other tools' wrappers", "[steam_shortcuts]") {
    const std::string ours = GameLaunchArgs(Smo);
    CHECK(ours == "--program-id 0100000000010000 -f -g \"/run/media/sd card/smo.xci\"");

    // Empty: just ours.
    CHECK(ComposeLaunchOptions("", ours) == ours);

    // Another tool's wrapper on "<args>" stays in front.
    const std::string wrapped =
        "/usr/bin/game-launch --appid=2564904436 %command% --program-id 0100000000010000 "
        "-f -g /old/smo.xci";
    CHECK(ComposeLaunchOptions(wrapped, ours) ==
          "/usr/bin/game-launch --appid=2564904436 %command% " + ours);
    // Wrapper put on before JiNX's arguments were there.
    CHECK(ComposeLaunchOptions("/usr/bin/game-launch --appid=1 %command%", ours) ==
          "/usr/bin/game-launch --appid=1 %command% " + ours);
    // Environment in front and an extra argument after ours both stay.
    CHECK(ComposeLaunchOptions("MANGOHUD=1 %command% -f -g '/a b.nsp' --extra", ours) ==
          "MANGOHUD=1 %command% " + ours + " --extra");
    // A hand-made "-f -g file" is replaced.
    CHECK(ComposeLaunchOptions("-f -g \"/run/media/sd card/smo.xci\"", ours) == ours);

    // Idempotent.
    const std::string once = ComposeLaunchOptions(wrapped, ours);
    CHECK(ComposeLaunchOptions(once, ours) == once);

    // Quoting round-trips through the tokenizer.
    const std::string odd = "/games/a \"b\" $c`d\\e.nsp";
    const auto tokens = TokenizeLaunchOptions("-g " + QuoteArg(odd));
    REQUIRE(tokens.size() == 2);
    CHECK(tokens[1].text == odd);
    const auto parsed = ParseJinxArgs(once);
    CHECK(parsed.program_id == "0100000000010000");
    CHECK(parsed.file == "/run/media/sd card/smo.xci");
}

TEST_CASE("SteamShortcuts: hand-made name and app shortcut detection", "[steam_shortcuts]") {
    CHECK(JinxPrefixedTitle("Edinx \xE2\x80\x93 Super Mario Odyssey") == "Super Mario Odyssey");
    CHECK(JinxPrefixedTitle("Edinx - Super Mario Odyssey") == "Super Mario Odyssey");
    CHECK(JinxPrefixedTitle("edinx\xE2\x80\x94Zelda") == "Zelda");
    CHECK(JinxPrefixedTitle("Edinx Touch").empty());
    CHECK(JinxPrefixedTitle("Edinx 1b test - BotW").empty());
    CHECK(JinxPrefixedTitle("Super Mario Odyssey").empty());
    CHECK(IsJinxAppShortcut(Shortcut{1, "Edinx Touch", AppImage, "", "", "", {}}));
    CHECK(IsJinxAppShortcut(Shortcut{1, "Edinx", AppImage, "", "", "", {}}));
    CHECK_FALSE(IsJinxAppShortcut(Shortcut{1, "Edinx - Zelda", AppImage, "", "", "", {}}));
}

TEST_CASE("SteamShortcuts: state file", "[steam_shortcuts]") {
    const fs::path dir = TempDir("state");
    const auto env = [&dir](const char* name) -> std::optional<std::string> {
        if (std::string{name} == "XDG_DATA_HOME") {
            return (dir / "data").string();
        }
        if (std::string{name} == "HOME") {
            return (dir / "home").string();
        }
        return std::nullopt;
    };
    const fs::path state_dir = StateDir(env);
    CHECK(state_dir.string() == (dir / "data" / "JiNX" / "steam-shortcuts").string());
    const auto relative_xdg = [&dir](const char* name) -> std::optional<std::string> {
        if (std::string{name} == "XDG_DATA_HOME") {
            return std::string{"relative"};
        }
        if (std::string{name} == "HOME") {
            return (dir / "home").string();
        }
        return std::nullopt;
    };
    CHECK(StateDir(relative_xdg).string() ==
          (dir / "home" / ".local" / "share" / "JiNX" / "steam-shortcuts").string());

    const fs::path file = StateFile(state_dir, AccountA);
    const auto empty = LoadState(file, AccountA);
    REQUIRE(empty.has_value());
    CHECK(empty->games.empty());

    AccountState s{AccountA, {}};
    s.games[Smo.title_id] = ShortcutRecord{0xA3AC1127u, true, true, "Super Mario Odyssey", "ab", {}};
    REQUIRE(SaveState(file, s));
    const auto back = LoadState(file, AccountA);
    REQUIRE(back.has_value());
    REQUIRE(back->games.size() == 1);
    const auto& r = back->games.at(Smo.title_id);
    CHECK(r.appid == 0xA3AC1127u);
    CHECK(r.taken_over);
    CHECK(r.name == "Super Mario Odyssey");
    CHECK(r.art_hash == "ab");
    CHECK(*back->TitleOf(0xA3AC1127u) == Smo.title_id);

    WriteText(file, "{ broken");
    CHECK_FALSE(LoadState(file, AccountA).has_value());
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: one sync per account at a time, and whole state files",
          "[steam_shortcuts]") {
    const fs::path dir = TempDir("lock");
    const fs::path file = StateFile(dir, AccountA);
    {
        const StateLock first{file, 0};
        CHECK(first.IsHeld());
        const StateLock second{file, 100};
        CHECK_FALSE(second.IsHeld());
    }
    const StateLock again{file, 0};
    CHECK(again.IsHeld());

    // Two writers at once: every read gives one whole state, no temporary file stays
    AccountState a{AccountA, {}}, b{AccountA, {}};
    a.games[Botw.title_id] = ShortcutRecord{0x95000001u, true, false, Botw.title, {}, {}};
    b.games[Smo.title_id] = ShortcutRecord{0x95000002u, true, false, Smo.title, {}, {}};
    std::atomic_bool bad{false};
    const auto writer = [&](const AccountState& st) {
        for (int i = 0; i < 200; ++i) {
            if (!SaveState(file, st)) {
                bad = true;
            }
        }
    };
    std::thread t1{writer, std::cref(a)}, t2{writer, std::cref(b)};
    for (int i = 0; i < 200; ++i) {
        if (!LoadState(file, AccountA).has_value()) {
            bad = true;
        }
    }
    t1.join();
    t2.join();
    CHECK_FALSE(bad.load());
    int leftovers = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        leftovers += e.path().filename().string().find(".JiNX-tmp") != std::string::npos ? 1 : 0;
    }
    CHECK(leftovers == 0);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: Steam roots and the running account", "[steam_shortcuts]") {
    const fs::path home = TempDir("account");
    const fs::path steam = home / ".local" / "share" / "Steam";
    for (const uint32_t id : {AccountA, AccountB}) {
        WriteText(steam / "userdata" / std::to_string(id) / "config" / "localconfig.vdf", "\"x\"{}");
    }
    fs::create_directories(steam / "userdata" / "0");
    fs::create_directories(home / ".steam");
    std::error_code link_error; // symlinks may need extra rights on some systems
    fs::create_directory_symlink(steam, home / ".steam" / "steam", link_error);
    const uint64_t a64 = SteamId64Base + AccountA;
    const uint64_t b64 = SteamId64Base + AccountB;
    WriteText(steam / "config" / "loginusers.vdf",
              "\"users\"\n{\n  \"" + std::to_string(a64) +
                  "\"\n  {\n    \"AccountName\" \"player_one\"\n    \"MostRecent\" \"0\"\n  }\n  \"" +
                  std::to_string(b64) +
                  "\"\n  {\n    \"AccountName\" \"player_two\"\n    \"MostRecent\" \"1\"\n  }\n}\n");

    std::map<std::string, std::string> vars{{"HOME", home.string()}};
    const EnvGetter env = [&vars](const char* name) -> std::optional<std::string> {
        const auto it = vars.find(name);
        return it == vars.end() ? std::nullopt : std::optional<std::string>{it->second};
    };

    // ~/.steam/steam is a symlink to the same install: listed once.
    const auto roots = SteamRoots(env);
    REQUIRE(roots.size() == 1);
    CHECK(roots[0].string() == fs::canonical(steam).string());
    const auto local = LocalAccounts(roots[0]);
    REQUIRE(local.size() == 2);
    CHECK(local[0] == AccountA);

    // No launch variable, no registry: MostRecent.
    auto acc = FindRunningAccount(env);
    REQUIRE(acc.has_value());
    CHECK(acc->account_id == AccountB);
    CHECK(acc->source == "MostRecent");

    // A running Steam's ActiveUser beats MostRecent.
    WriteText(home / ".steam" / "registry.vdf",
              "\"Registry\" { \"HKCU\" { \"Software\" { \"Valve\" { \"Steam\" { \"ActiveProcess\" "
              "{ \"ActiveUser\" \"" + std::to_string(AccountA) + "\" } } } } } }");
    acc = FindRunningAccount(env);
    REQUIRE(acc.has_value());
    CHECK(acc->account_id == AccountA);
    CHECK(acc->source == "registry");
    CHECK(acc->SteamId64() == a64);
    CHECK(acc->ShortcutsVdf().string() ==
          (fs::canonical(steam) / "userdata" / std::to_string(AccountA) / "config" / "shortcuts.vdf")
              .string());

    // Launched by Steam: the account name in the environment wins (case-insensitive).
    vars["SteamAppUser"] = "PLAYER_TWO";
    acc = FindRunningAccount(env);
    REQUIRE(acc.has_value());
    CHECK(acc->account_id == AccountB);
    CHECK(acc->source == "SteamAppUser");

    // ActiveUser 0 (Steam signed out) is ignored.
    vars.erase("SteamAppUser");
    WriteText(home / ".steam" / "registry.vdf",
              "\"Registry\" { \"HKCU\" { \"Software\" { \"Valve\" { \"Steam\" { \"ActiveProcess\" "
              "{ \"ActiveUser\" \"0\" } } } } } }");
    acc = FindRunningAccount(env);
    REQUIRE(acc.has_value());
    CHECK(acc->source == "MostRecent");

    // $APPIMAGE is the exe when set.
    CHECK(StableExePath(env, "/opt/JiNX/bin/JiNX") == "/opt/JiNX/bin/JiNX");
    vars["APPIMAGE"] = AppImage;
    CHECK(StableExePath(env, "/tmp/.mount_x/usr/bin/JiNX") == AppImage);
    fs::remove_all(home);
}

TEST_CASE("SteamShortcuts: Flatpak Steam is found", "[steam_shortcuts]") {
    const fs::path home = TempDir("flatpak");
    const fs::path steam = home / ".var/app/com.valvesoftware.Steam/.local/share/Steam";
    WriteText(steam / "userdata" / std::to_string(AccountA) / "config" / "localconfig.vdf", "");
    WriteText(home / ".var/app/com.valvesoftware.Steam/.steam/registry.vdf",
              "\"Registry\" { \"HKCU\" { \"Software\" { \"Valve\" { \"Steam\" { \"ActiveProcess\" "
              "{ \"ActiveUser\" \"" + std::to_string(AccountA) + "\" } } } } } }");
    const EnvGetter env = [&home](const char* name) -> std::optional<std::string> {
        if (std::string{name} == "HOME") {
            return home.string();
        }
        return std::nullopt;
    };
    const auto acc = FindRunningAccount(env);
    REQUIRE(acc.has_value());
    CHECK(acc->account_id == AccountA);
    CHECK(acc->root.string() == fs::canonical(steam).string());
    fs::remove_all(home);

    const fs::path none = TempDir("nosteam");
    std::string why;
    const EnvGetter env2 = [&none](const char* name) -> std::optional<std::string> {
        if (std::string{name} == "HOME") {
            return none.string();
        }
        return std::nullopt;
    };
    CHECK_FALSE(FindRunningAccount(env2, &why).has_value());
    CHECK(why == "no Steam install found");
    fs::remove_all(none);
}

TEST_CASE("SteamShortcuts: first sync adds every game, a second sync does nothing",
          "[steam_shortcuts]") {
    const fs::path dir = TempDir("fresh");
    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};

    const auto plan = Sync(backend, state, {Botw, Smo, Mk8}, Options());
    CHECK(Count(plan, ActionKind::Add) == 3);
    CHECK(plan.size() == 3);
    REQUIRE(backend.Save());

    // Read back from the file.
    OfflineBackend again{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(again.Load());
    const auto list = again.List();
    REQUIRE(list.has_value());
    REQUIRE(list->size() == 3);
    const auto* smo = FindByName(*list, "Super Mario Odyssey");
    REQUIRE(smo != nullptr);
    CHECK(smo->appid == ShortcutAppId(AppImage, "Super Mario Odyssey"));
    CHECK(smo->exe == AppImage);
    CHECK(smo->start_dir == "/home/deck/Applications");
    CHECK(smo->launch_options ==
          "--program-id 0100000000010000 -f -g \"/run/media/sd card/smo.xci\"");
    CHECK(FindByName(*list, "Mario Kart\xE2\x84\xA2 8 Deluxe") != nullptr); // bare NACP title
    CHECK(state.games.at(Smo.title_id).appid == smo->appid);

    // State survives a save and load; then nothing to do.
    REQUIRE(SaveState(dir / "state.json", state));
    auto loaded = LoadState(dir / "state.json", AccountA);
    REQUIRE(loaded.has_value());
    CHECK(PlanSync({Botw, Smo, Mk8}, *list, *loaded, Options()).empty());

    // State file lost: JiNX's own shortcuts are found again, even with take-over off.
    SyncOptions no_take = Options();
    no_take.take_over = false;
    const auto recovered = PlanSync({Botw, Smo, Mk8}, *list, AccountState{AccountA, {}}, no_take);
    CHECK(Count(recovered, ActionKind::TakeOver) == 3);
    CHECK(recovered.size() == 3);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: a renamed title renames our shortcut; a user's name stays",
          "[steam_shortcuts]") {
    const fs::path dir = TempDir("rename");
    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};
    Sync(backend, state, {Botw, Smo}, Options());
    const uint32_t botw_id = state.games.at(Botw.title_id).appid;

    // An update changes the NACP title: renamed, appid kept.
    Game botw2 = Botw;
    botw2.title = "The Legend of Zelda\xE2\x84\xA2: Breath of the Wild";
    auto plan = Sync(backend, state, {botw2, Smo}, Options());
    REQUIRE(plan.size() == 1);
    CHECK(plan[0].kind == ActionKind::Rename);
    CHECK(plan[0].appid == botw_id);
    const auto list = backend.List();
    CHECK(FindByAppid(*list, botw_id)->name == botw2.title);
    CHECK(state.games.at(Botw.title_id).name == botw2.title);
    CHECK(PlanSync({botw2, Smo}, *backend.List(), state, Options()).empty());

    // The user renames it in Steam: JiNX keeps their name.
    REQUIRE(backend.Rename(botw_id, "Zelda BotW"));
    CHECK(PlanSync({botw2, Smo}, *backend.List(), state, Options()).empty());
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: a wrapped launch options value keeps its wrapper",
          "[steam_shortcuts]") {
    const fs::path dir = TempDir("wrapped");
    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};
    Sync(backend, state, {Smo}, Options());
    const uint32_t id = state.games.at(Smo.title_id).appid;

    // A profile tool wraps the game's launch.
    const std::string wrapper = "/usr/bin/game-launch --appid=" + std::to_string(id) + " %command%";
    REQUIRE(backend.SetLaunchOptions(id, wrapper + " " + GameLaunchArgs(Smo)));
    CHECK(PlanSync({Smo}, *backend.List(), state, Options()).empty());

    // The game moves: only JiNX's part changes.
    Game moved = Smo;
    moved.file = "/games/Super Mario Odyssey.xci";
    const auto plan = Sync(backend, state, {moved}, Options());
    REQUIRE(plan.size() == 1);
    CHECK(plan[0].kind == ActionKind::SetLaunchOptions);
    const auto list = *backend.List();
    const auto* s = FindByAppid(list, id);
    REQUIRE(s != nullptr);
    CHECK(s->launch_options == wrapper + " " + GameLaunchArgs(moved));
    CHECK(PlanSync({moved}, *backend.List(), state, Options()).empty());

    // Profile reset (withoutWrapper takes the wrapper out): ours stays, nothing to do.
    REQUIRE(backend.SetLaunchOptions(id, "%command% " + GameLaunchArgs(moved)));
    CHECK(PlanSync({moved}, *backend.List(), state, Options()).empty());
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: hand-made Edinx shortcuts are taken over with their appid",
          "[steam_shortcuts]") {
    const fs::path dir = TempDir("takeover");
    const std::string test_appimage = "/home/deck/Applications/Edinx-touch-test4.AppImage";
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0xA0000001u, "RetroArch", "/usr/bin/retroarch", "-f -g /games/botw.nsp")
        .Entry(1, 0x9B9E7B30u, "Edinx Touch", AppImage, "", false, 1700000000)
        .Entry(2, 0x98C6E9F4u, "Edinx \xE2\x80\x93 Super Mario Odyssey", test_appimage,
               "-f -g \"/run/media/sd card/smo.xci\"", false, 1700000001)
        .Entry(3, 0xD0767F48u, "Edinx - Zelda", AppImage,
               "--program-id 01007ef00011e000 -f -g /old/botw.nsp", true)
        .Entry(4, 0xC0000005u, "Edinx - Unknown Game", AppImage, "-f -g /games/unknown.nsp")
        .Entry(5, 0xC0000006u, "Edinx 1b test - BotW", "/home/deck/edinx-1b-test.sh", "")
        .End()
        .End();
    WriteText(dir / "shortcuts.vdf", b.out);

    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    const std::string retroarch = EntryBytes(backend, 0xA0000001u);
    const std::string touch = EntryBytes(backend, 0x9B9E7B30u);
    const std::string unknown = EntryBytes(backend, 0xC0000005u);
    const std::string test1b = EntryBytes(backend, 0xC0000006u);

    AccountState state{AccountA, {}};
    const auto plan = Sync(backend, state, {Botw, Smo, Mk8}, Options());
    CHECK(Count(plan, ActionKind::TakeOver) == 2);
    CHECK(Count(plan, ActionKind::Add) == 1); // Mario Kart: nothing to take over
    CHECK(Count(plan, ActionKind::RenameApp) == 1); // "Edinx Touch" is now "JiNX"

    const auto list = *backend.List();
    REQUIRE(list.size() == 7);
    // Super Mario Odyssey: matched by its -g file; appid, play time kept; name, exe, args new.
    const auto* smo = FindByAppid(list, 0x98C6E9F4u);
    REQUIRE(smo != nullptr);
    CHECK(smo->name == "Super Mario Odyssey");
    CHECK(smo->exe == AppImage);
    CHECK(smo->launch_options == GameLaunchArgs(Smo));
    CHECK(state.games.at(Smo.title_id).appid == 0x98C6E9F4u);
    CHECK(state.games.at(Smo.title_id).taken_over);
    // Zelda: matched by --program-id (any case).
    const auto* botw = FindByAppid(list, 0xD0767F48u);
    REQUIRE(botw != nullptr);
    CHECK(botw->name == Botw.title);
    CHECK(botw->launch_options == GameLaunchArgs(Botw));
    // Fields JiNX does not know survive.
    auto doc = Vdf::ParseBinary(backend.Serialize());
    REQUIRE(doc.has_value());
    bool saw_play_time = false;
    for (const auto& e : Vdf::ShortcutsMap(*doc).children) {
        if (e.Find("appid")->AsUInt32() == 0x98C6E9F4u) {
            saw_play_time = e.Find("LastPlayTime")->AsUInt32() == 1700000001u &&
                            e.Find("tags")->children.size() == 1;
        }
    }
    CHECK(saw_play_time);

    // Not ours, an unmatched hand-made one and a test one: untouched. The app shortcut only
    // got its new name.
    CHECK(EntryBytes(backend, 0xA0000001u) == retroarch);
    CHECK(EntryBytes(backend, 0x9B9E7B30u) != touch);
    const auto* app = FindByAppid(list, 0x9B9E7B30u);
    REQUIRE(app != nullptr);
    CHECK(app->name == "JiNX");
    CHECK(app->exe == AppImage);
    CHECK(app->launch_options.empty());
    CHECK(EntryBytes(backend, 0xC0000005u) == unknown);
    CHECK(EntryBytes(backend, 0xC0000006u) == test1b);

    CHECK(PlanSync({Botw, Smo, Mk8}, list, state, Options()).empty());

    // Take-over off: nothing hand-made is touched; the games get their own shortcuts.
    OfflineBackend fresh{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(fresh.Load()); // the file on disk was never saved
    SyncOptions no_take = Options();
    no_take.take_over = false;
    const auto plan2 = PlanSync({Botw, Smo}, *fresh.List(), AccountState{AccountA, {}}, no_take);
    CHECK(Count(plan2, ActionKind::TakeOver) == 0);
    CHECK(Count(plan2, ActionKind::Add) == 2);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: after the rename to JiNX the shortcuts keep their appid",
          "[steam_shortcuts]") {
    // The shortcuts an Edinx AppImage made, with the state record that moved with the data folder
    const fs::path dir = TempDir("rename");
    const std::string old_appimage = "/home/deck/Applications/Edinx.AppImage";
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0x91000001u, Botw.title, old_appimage, GameLaunchArgs(Botw), false, 1700000000)
        .Entry(1, 0x91000002u, Smo.title, old_appimage, GameLaunchArgs(Smo))
        .Entry(2, 0x91000003u, "Edinx", "/home/deck/Edinx-touch.sh", "")
        .Entry(3, 0x91000004u, "Edinx Touch", "/usr/bin/flatpak", "run other.app")
        .End()
        .End();
    WriteText(dir / "shortcuts.vdf", b.out);
    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};
    state.games[Botw.title_id] = ShortcutRecord{0x91000001u, true, false, Botw.title, {}, {}};
    state.games[Smo.title_id] = ShortcutRecord{0x91000002u, true, false, Smo.title, {}, {}};

    const auto plan = Sync(backend, state, {Botw, Smo}, Options());
    CHECK(Count(plan, ActionKind::SetExe) == 2);
    CHECK(Count(plan, ActionKind::Add) == 0);
    CHECK(Count(plan, ActionKind::Remove) == 0);
    CHECK(Count(plan, ActionKind::TakeOver) == 0);
    CHECK(Count(plan, ActionKind::RenameApp) == 1);   // the wrapper's "Edinx", not flatpak's

    const auto list = *backend.List();
    REQUIRE(list.size() == 4);
    for (const uint32_t appid : {0x91000001u, 0x91000002u}) {
        const auto* s = FindByAppid(list, appid);
        REQUIRE(s != nullptr);
        CHECK(s->exe == AppImage);
        CHECK(s->start_dir == "/home/deck/Applications");
    }
    CHECK(FindByAppid(list, 0x91000001u)->name == Botw.title);
    CHECK(state.games.at(Botw.title_id).appid == 0x91000001u);
    // The app shortcut: new name, same appid and wrapper
    const auto* app = FindByAppid(list, 0x91000003u);
    REQUIRE(app != nullptr);
    CHECK(app->name == "JiNX");
    CHECK(app->exe == "/home/deck/Edinx-touch.sh");
    CHECK(FindByAppid(list, 0x91000004u)->name == "Edinx Touch");
    CHECK(PlanSync({Botw, Smo}, list, state, Options()).empty());
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: JiNX and its old name in shortcut names", "[steam_shortcuts]") {
    CHECK(JinxPrefixedTitle("JiNX - Zelda") == "Zelda");
    CHECK(JinxPrefixedTitle("jinx \xE2\x80\x93 Zelda") == "Zelda");
    CHECK(JinxPrefixedTitle("JiNX").empty());
    CHECK(JinxPrefixedTitle("Jinxed - Zelda").empty());
    CHECK(IsJinxAppShortcut(Shortcut{1, "JiNX", AppImage, "", "", "", {}}));
    CHECK_FALSE(IsAppShortcutBeforeJinx(Shortcut{1, "JiNX", AppImage, "", "", "", {}}));
    CHECK(IsAppShortcutBeforeJinx(Shortcut{1, "Edinx Touch", AppImage, "", "", "", {}}));
    CHECK_FALSE(IsJinxAppShortcut(Shortcut{1, "JiNX - Zelda", AppImage, "", "", "", {}}));
}

TEST_CASE("SteamShortcuts: shortcuts without details are never changed or taken over",
          "[steam_shortcuts]") {
    // Steam did not send the details in time: exe and launch options are unknown, not empty
    AccountState state{AccountA, {}};
    state.games[Botw.title_id] = ShortcutRecord{0x91000001u, true, false, Botw.title, {}, {}};
    Shortcut ours{0x91000001u, Botw.title, "", "", "", "", {}};
    ours.details_known = false;
    Shortcut hand{0x91000002u, "Edinx - Super Mario Odyssey", "", "", "", "", {}};
    hand.details_known = false;
    const auto plan = PlanSync({Botw, Smo}, {ours, hand}, state, Options());
    CHECK(plan.empty()); // no SetExe / SetLaunchOptions, no take-over, no second Smo shortcut

    // With details, the same shortcuts are updated and taken over
    ours.details_known = true;
    hand.details_known = true;
    hand.exe = AppImage;
    const auto plan2 = PlanSync({Botw, Smo}, {ours, hand}, state, Options());
    CHECK(Count(plan2, ActionKind::SetExe) == 1);
    CHECK(Count(plan2, ActionKind::TakeOver) == 1);
}

TEST_CASE("SteamShortcuts: take-over gives each shortcut to the game it matches best",
          "[steam_shortcuts]") {
    // Two regional copies share one title; the hand-made shortcut points at the second one by
    // --program-id, so the first copy must not take it by its name
    const Game eu = MakeGame("0100000000A10000", "Super Game", "/games/eu.nsp");
    const Game us = MakeGame("0100000000A20000", "Super Game", "/games/us.nsp");
    Shortcut hand{0x92000001u, "Edinx - Super Game", AppImage, "",
                  "--program-id 0100000000A20000 -f -g /games/us.nsp", "", {}};
    const auto plan = PlanSync({eu, us}, {hand}, AccountState{AccountA, {}}, Options());
    REQUIRE(Count(plan, ActionKind::TakeOver) == 1);
    for (const auto& a : plan) {
        if (a.kind == ActionKind::TakeOver) {
            CHECK(a.title_id == us.title_id);
        }
        if (a.kind == ActionKind::Add) {
            CHECK(a.title_id == eu.title_id);
        }
    }
    CHECK(Count(plan, ActionKind::Add) == 1);
}

TEST_CASE("SteamShortcuts: a moved exe moves the start folder too", "[steam_shortcuts]") {
    const fs::path dir = TempDir("startdir");
    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};
    Sync(backend, state, {Botw}, Options());
    const uint32_t id = state.games.at(Botw.title_id).appid;
    CHECK(FindByAppid(*backend.List(), id)->start_dir == fs::path{AppImage}.parent_path().string());

    SyncOptions moved = Options();
    moved.exe = "/home/deck/Games/JiNX.AppImage";
    const auto plan = Sync(backend, state, {Botw}, moved);
    CHECK(Count(plan, ActionKind::SetStartDir) == 1);
    const auto list = *backend.List();
    const auto* s = FindByAppid(list, id);
    REQUIRE(s != nullptr);
    CHECK(s->exe == moved.exe);
    CHECK(s->start_dir == "/home/deck/Games");
    CHECK(PlanSync({Botw}, *backend.List(), state, moved).empty());
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: a game without a title is left out", "[steam_shortcuts]") {
    const Game untitled = MakeGame("0100000000A30000", "", "/games/untitled.nsp");
    CHECK(PlanSync({untitled}, {}, AccountState{AccountA, {}}, Options()).empty());
    // Its earlier shortcut is not renamed to "" nor forgotten
    AccountState state{AccountA, {}};
    state.games[untitled.title_id] = ShortcutRecord{0x96000001u, true, false, "Old", {}, {}};
    const Shortcut s{0x96000001u, "Old", AppImage, "", GameLaunchArgs(untitled), "", {}};
    CHECK(PlanSync({untitled}, {s}, state, Options()).empty());
}

TEST_CASE("SteamShortcuts: Show in Steam off removes only our shortcut", "[steam_shortcuts]") {
    const fs::path dir = TempDir("hidden");
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0xC0000007u, "Edinx - Mario Kart 8 Deluxe", "/opt/other/Edinx-old.AppImage",
               "-f -g /games/mk8.nsp")
        .End()
        .End();
    WriteText(dir / "shortcuts.vdf", b.out);
    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    const std::string hand_made = EntryBytes(backend, 0xC0000007u);

    AccountState state{AccountA, {}};
    SyncOptions opts = Options();
    opts.hidden = {Mk8.title_id};
    Sync(backend, state, {Botw, Mk8}, opts);
    const uint32_t botw_id = state.games.at(Botw.title_id).appid;
    // The hidden game's hand-made shortcut is not taken over and not removed.
    CHECK(EntryBytes(backend, 0xC0000007u) == hand_made);
    CHECK_FALSE(state.games.contains(Mk8.title_id));

    // Botw switched off: its shortcut goes, and the state forgets it.
    opts.hidden.insert(Botw.title_id);
    const auto plan = Sync(backend, state, {Botw, Mk8}, opts);
    REQUIRE(plan.size() == 1);
    CHECK(plan[0].kind == ActionKind::Remove);
    CHECK(plan[0].appid == botw_id);
    CHECK(FindByAppid(*backend.List(), botw_id) == nullptr);
    CHECK(EntryBytes(backend, 0xC0000007u) == hand_made);
    CHECK(state.games.empty());
    CHECK(PlanSync({Botw, Mk8}, *backend.List(), state, opts).empty());

    // Switched on again: a new shortcut.
    opts.hidden.clear();
    opts.take_over = false;
    const auto plan2 = Sync(backend, state, {Botw}, opts);
    CHECK(Count(plan2, ActionKind::Add) == 1);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: a taken-over shortcut is forgotten, never removed",
          "[steam_shortcuts]") {
    AccountState state{AccountA, {}};
    state.games[Botw.title_id] = ShortcutRecord{0x93000001u, true, true, Botw.title, {}, {}};
    const Shortcut hand{0x93000001u, Botw.title, AppImage, "/home/deck/Applications",
                        GameLaunchArgs(Botw), "", {}};
    SyncOptions opts = Options();
    opts.hidden = {Botw.title_id};
    const auto plan = PlanSync({Botw}, {hand}, state, opts);
    REQUIRE(plan.size() == 1);
    CHECK(plan[0].kind == ActionKind::Forget);

    // A game no longer found with remove_missing: the user's shortcut stays, and so does the record
    opts.hidden.clear();
    opts.remove_missing = true;
    CHECK(Count(PlanSync({}, {hand}, state, opts), ActionKind::Remove) == 0);
}

TEST_CASE("SteamShortcuts: games no longer found keep their shortcuts unless asked",
          "[steam_shortcuts]") {
    const fs::path dir = TempDir("missing");
    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};
    Sync(backend, state, {Botw, Smo}, Options());

    CHECK(PlanSync({Botw}, *backend.List(), state, Options()).empty());
    SyncOptions opts = Options();
    opts.remove_missing = true;
    const auto plan = Sync(backend, state, {Botw}, opts);
    REQUIRE(plan.size() == 1);
    CHECK(plan[0].kind == ActionKind::Remove);
    CHECK(backend.List()->size() == 1);

    // Our shortcut deleted in Steam: the record goes and a new one is made.
    const uint32_t botw_id = state.games.at(Botw.title_id).appid;
    REQUIRE(backend.Remove(botw_id));
    const auto plan2 = Sync(backend, state, {Botw}, Options());
    CHECK(Count(plan2, ActionKind::Forget) == 1);
    CHECK(Count(plan2, ActionKind::Add) == 1);
    CHECK(PlanSync({Botw}, *backend.List(), state, Options()).empty());
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: art is set once and again only when it changes", "[steam_shortcuts]") {
    const fs::path dir = TempDir("art");
    WriteText(dir / "art" / "grid.png", "grid-bytes");
    WriteText(dir / "art" / "icon.png", "icon-bytes");
    ArtSet art;
    art.files[ArtKind::Grid] = (dir / "art" / "grid.png").string();
    art.files[ArtKind::Icon] = (dir / "art" / "icon.png").string();
    art.credit = "test";
    // The art's own hash (ArtSet::hash, of its inputs) decides when it is set again
    const std::optional<std::string> hash = "art-hash-1";

    OfflineBackend backend{dir / "shortcuts.vdf", dir / "grid"};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};
    SyncOptions opts = Options();
    opts.art_hash[Smo.title_id] = *hash;
    const std::map<std::string, ArtSet> arts{{Smo.title_id, art}};
    const auto plan = Sync(backend, state, {Smo}, opts, arts);
    CHECK(Count(plan, ActionKind::SetArt) == 1);
    const uint32_t id = state.games.at(Smo.title_id).appid;
    CHECK(ReadText(dir / "grid" / GridFileName(id, ArtKind::Grid)) == "grid-bytes");
    CHECK(FindByAppid(*backend.List(), id)->icon == (dir / "grid" / GridFileName(id, ArtKind::Icon)).string());
    CHECK(PlanSync({Smo}, *backend.List(), state, opts).empty());

    WriteText(dir / "art" / "grid.png", "grid-bytes-2");
    const std::optional<std::string> hash2 = "art-hash-2";
    opts.art_hash[Smo.title_id] = *hash2;
    const auto plan2 = Sync(backend, state, {Smo}, opts, arts);
    REQUIRE(plan2.size() == 1);
    CHECK(plan2[0].kind == ActionKind::SetArt);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: the user's own art is never overwritten", "[steam_shortcuts]") {
    const fs::path dir = TempDir("userart");
    const fs::path grid = dir / "grid";
    WriteText(dir / "art" / "grid.png", "grid-1");
    WriteText(dir / "art" / "hero.png", "hero-1");
    WriteText(dir / "art" / "icon.png", "icon-1");
    ArtSet art;
    art.files[ArtKind::Grid] = (dir / "art" / "grid.png").string();
    art.files[ArtKind::Hero] = (dir / "art" / "hero.png").string();
    art.files[ArtKind::Icon] = (dir / "art" / "icon.png").string();

    // A hand-made shortcut with SteamGridDB art: taken over, its art and icon stay
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0x94000001u, "Edinx - Super Mario Odyssey", AppImage,
               "-f -g \"/run/media/sd card/smo.xci\"")
        .End()
        .End();
    WriteText(dir / "shortcuts.vdf", b.out);
    WriteText(grid / GridFileName(0x94000001u, ArtKind::Grid, "jpg"), "sgdb-grid");
    OfflineBackend backend{dir / "shortcuts.vdf", grid};
    REQUIRE(backend.Load());
    AccountState state{AccountA, {}};
    SyncOptions opts = Options();
    opts.art_hash[Smo.title_id] = "art-1";
    const std::map<std::string, ArtSet> arts{{Smo.title_id, art}};
    auto plan = PlanSync({Smo}, *backend.List(), state, opts);
    CHECK(ApplyPlan(plan, backend, state, arts, grid).failures.empty());
    CHECK(ReadText(grid / GridFileName(0x94000001u, ArtKind::Grid, "jpg")) == "sgdb-grid");
    CHECK(!fs::exists(grid / GridFileName(0x94000001u, ArtKind::Grid)));
    CHECK(ReadText(grid / GridFileName(0x94000001u, ArtKind::Hero)) == "hero-1"); // empty slot
    CHECK(!fs::exists(grid / GridFileName(0x94000001u, ArtKind::Icon)));
    CHECK(state.games.at(Smo.title_id).art_hash == "art-1");

    // New art: JiNX's own hero is replaced, unless the user replaced it in between
    const auto again = [&](const char* hash) {
        opts.art_hash[Smo.title_id] = hash;
        plan = PlanSync({Smo}, *backend.List(), state, opts);
        CHECK(Count(plan, ActionKind::SetArt) == 1);
        CHECK(ApplyPlan(plan, backend, state, arts, grid).failures.empty());
    };
    WriteText(dir / "art" / "hero.png", "hero-2");
    again("art-2");
    CHECK(ReadText(grid / GridFileName(0x94000001u, ArtKind::Hero)) == "hero-2");
    WriteText(grid / GridFileName(0x94000001u, ArtKind::Hero), "users-hero");
    WriteText(dir / "art" / "hero.png", "hero-3");
    again("art-3");
    CHECK(ReadText(grid / GridFileName(0x94000001u, ArtKind::Hero)) == "users-hero");

    // The record of what JiNX set survives the state file
    const auto loaded = StateFromJson(StateToJson(state), AccountA);
    REQUIRE(loaded.has_value());
    CHECK(loaded->games.at(Smo.title_id).art_files == state.games.at(Smo.title_id).art_files);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: the JiNX app shortcut gets JiNX's own art", "[steam_shortcuts]") {
    const fs::path dir = TempDir("appart");
    const fs::path grid = dir / "grid";
    const fs::path shipped = dir / "share" / "app-art";
    for (const char* slot : {"grid", "wide", "hero", "logo", "icon"}) {
        WriteText(shipped / (std::string{slot} + ".png"), std::string{slot} + "-1");
    }
    std::string error;
    const auto art = CopyAppArt(shipped, dir / "art", &error);
    REQUIRE(art.has_value());
    CHECK(error.empty());
    CHECK(art->files.size() == 5);
    CHECK(ReadText(dir / "art" / "app-hero.png") == "hero-1");
    const auto hash = AppArtHash(shipped);
    REQUIRE(hash.has_value());
    CHECK(art->hash == *hash);
    CHECK(!AppArtHash(dir / "nothing").has_value());
    CHECK(!CopyAppArt(dir / "nothing", dir / "art").has_value());

    // The app shortcut under its old name (renamed in the same sync), a game, and the user's
    // own grid image on the app shortcut
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0x9B9E7B30u, "Edinx Touch", "/home/deck/Applications/Edinx.AppImage", "")
        .Entry(1, 0xA0000001u, "RetroArch", "/usr/bin/retroarch", "")
        .End()
        .End();
    WriteText(dir / "shortcuts.vdf", b.out);
    WriteText(grid / GridFileName(0x9B9E7B30u, ArtKind::Grid), "users-grid");
    OfflineBackend backend{dir / "shortcuts.vdf", grid};
    REQUIRE(backend.Load());
    const std::string retroarch = EntryBytes(backend, 0xA0000001u);

    AccountState state{AccountA, {}};
    SyncOptions opts = Options();
    opts.app_art_hash = *hash;
    const std::map<std::string, ArtSet> arts{{std::string{AppArtKey}, *art}};
    auto plan = PlanSync({}, *backend.List(), state, opts);
    CHECK(Count(plan, ActionKind::RenameApp) == 1);
    REQUIRE(Count(plan, ActionKind::SetAppArt) == 1);
    CHECK(ApplyPlan(plan, backend, state, arts, grid).failures.empty());
    CHECK(ReadText(grid / GridFileName(0x9B9E7B30u, ArtKind::Grid)) == "users-grid");
    CHECK(ReadText(grid / GridFileName(0x9B9E7B30u, ArtKind::Hero)) == "hero-1");
    CHECK(ReadText(grid / GridFileName(0x9B9E7B30u, ArtKind::Logo)) == "logo-1");
    CHECK(FindByAppid(*backend.List(), 0x9B9E7B30u)->icon ==
          (grid / GridFileName(0x9B9E7B30u, ArtKind::Icon)).string());
    CHECK(EntryBytes(backend, 0xA0000001u) == retroarch); // not ours: untouched
    REQUIRE(state.app.has_value());
    CHECK(state.app->appid == 0x9B9E7B30u);
    CHECK(state.app->art_hash == *hash);
    CHECK(state.games.empty()); // the app is not a game: no record, no collection
    CHECK(PlanSync({}, *backend.List(), state, opts).empty());

    // The record survives the state file
    const auto loaded = StateFromJson(StateToJson(state), AccountA);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->app.has_value());
    CHECK(loaded->app->appid == state.app->appid);
    CHECK(loaded->app->art_hash == state.app->art_hash);
    CHECK(loaded->app->art_files == state.app->art_files);
    CHECK(PlanSync({}, *backend.List(), *loaded, opts).empty());

    // A new JiNX with new art sets it again; without app art nothing is planned
    WriteText(shipped / "hero.png", "hero-2");
    const auto art2 = CopyAppArt(shipped, dir / "art");
    REQUIRE(art2.has_value());
    opts.app_art_hash = *AppArtHash(shipped);
    plan = PlanSync({}, *backend.List(), state, opts);
    REQUIRE(Count(plan, ActionKind::SetAppArt) == 1);
    CHECK(ApplyPlan(plan, backend, state, {{std::string{AppArtKey}, *art2}}, grid).failures.empty());
    CHECK(ReadText(grid / GridFileName(0x9B9E7B30u, ArtKind::Hero)) == "hero-2");
    opts.app_art_hash.clear();
    CHECK(PlanSync({}, *backend.List(), AccountState{AccountA, {}}, opts).empty());

    // A "JiNX" shortcut that starts something else is not the app
    AccountState other{AccountA, {}};
    opts.app_art_hash = *AppArtHash(shipped);
    VdfBytes b2;
    b2.Map("shortcuts").Entry(0, 0xB0000001u, "JiNX", "/usr/bin/something", "").End().End();
    WriteText(dir / "shortcuts2.vdf", b2.out);
    OfflineBackend backend2{dir / "shortcuts2.vdf", grid};
    REQUIRE(backend2.Load());
    CHECK(PlanSync({}, *backend2.List(), other, opts).empty());
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: two Steam accounts are synced apart", "[steam_shortcuts]") {
    const fs::path home = TempDir("two");
    const fs::path steam = home / ".local" / "share" / "Steam";
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0xC0000008u, "Edinx - Super Mario Odyssey", AppImage, "-f -g /games/x.xci")
        .End()
        .End();
    for (const uint32_t id : {AccountA, AccountB}) {
        WriteText(steam / "userdata" / std::to_string(id) / "config" / "localconfig.vdf", "");
    }
    // Only account B has a hand-made shortcut.
    WriteText(steam / "userdata" / std::to_string(AccountB) / "config" / "shortcuts.vdf", b.out);
    WriteText(steam / "config" / "loginusers.vdf",
              "\"users\" { \"" + std::to_string(SteamId64Base + AccountA) +
                  "\" { \"AccountName\" \"one\" \"MostRecent\" \"1\" } \"" +
                  std::to_string(SteamId64Base + AccountB) +
                  "\" { \"AccountName\" \"two\" \"MostRecent\" \"0\" } }");
    std::map<std::string, std::string> vars{{"HOME", home.string()}, {"SteamAppUser", "one"}};
    const EnvGetter env = [&vars](const char* name) -> std::optional<std::string> {
        const auto it = vars.find(name);
        return it == vars.end() ? std::nullopt : std::optional<std::string>{it->second};
    };

    const auto run = [&](const std::vector<Game>& games) {
        const auto acc = FindRunningAccount(env);
        REQUIRE(acc.has_value());
        const fs::path state_file = StateFile(StateDir(env), acc->account_id);
        auto state = LoadState(state_file, acc->account_id);
        REQUIRE(state.has_value());
        OfflineBackend backend{acc->ShortcutsVdf(), acc->GridDir()};
        REQUIRE(backend.Load());
        const auto plan = Sync(backend, *state, games, Options());
        REQUIRE(backend.Save());
        REQUIRE(SaveState(state_file, *state));
        return plan;
    };

    const fs::path vdf_b = steam / "userdata" / std::to_string(AccountB) / "config" / "shortcuts.vdf";
    const auto plan_a = run({Smo});
    CHECK(Count(plan_a, ActionKind::Add) == 1);
    CHECK(ReadText(vdf_b) == b.out); // the other account is untouched

    vars["SteamAppUser"] = "two";
    const auto plan_b = run({Smo});
    CHECK(Count(plan_b, ActionKind::TakeOver) == 1);
    CHECK(Count(plan_b, ActionKind::Add) == 0);
    // The first write kept a backup of the original.
    fs::path backup = vdf_b;
    backup += ".JiNX-backup";
    CHECK(ReadText(backup) == b.out);

    const fs::path state_dir = home / ".local" / "share" / "JiNX" / "steam-shortcuts";
    const auto state_a = LoadState(StateFile(state_dir, AccountA), AccountA);
    const auto state_b = LoadState(StateFile(state_dir, AccountB), AccountB);
    REQUIRE(state_a.has_value());
    REQUIRE(state_b.has_value());
    CHECK(state_a->games.at(Smo.title_id).appid == ShortcutAppId(AppImage, Smo.title));
    CHECK(state_b->games.at(Smo.title_id).appid == 0xC0000008u);

    // Each account again: nothing to do.
    CHECK(run({Smo}).empty());
    vars["SteamAppUser"] = "one";
    CHECK(run({Smo}).empty());
    fs::remove_all(home);
}

TEST_CASE("SteamShortcuts: a failed add skips that game's other actions", "[steam_shortcuts]") {
    class FailingAdd final : public SteamBackend {
    public:
        std::optional<std::vector<Shortcut>> List() override { return std::vector<Shortcut>{}; }
        std::optional<uint32_t> Add(const Shortcut&) override { return std::nullopt; }
        bool Rename(uint32_t, const std::string&) override { return true; }
        bool SetLaunchOptions(uint32_t, const std::string&) override { return true; }
        bool SetExe(uint32_t, const std::string&) override { return true; }
        bool SetStartDir(uint32_t, const std::string&) override { return true; }
        bool SetArt(uint32_t, ArtKind, const std::string&) override {
            ++art_calls;
            return true;
        }
        bool Remove(uint32_t) override { return true; }
        bool EnsureCollection(const std::string&, const std::vector<uint32_t>&,
                              const std::vector<uint32_t>&, std::string&) override {
            return true;
        }
        int art_calls = 0;
    } backend;
    AccountState state{AccountA, {}};
    SyncOptions opts = Options();
    opts.art_hash[Smo.title_id] = "h";
    const auto plan = PlanSync({Smo}, {}, state, opts);
    REQUIRE(plan.size() == 2);
    const auto report = ApplyPlan(plan, backend, state, {{Smo.title_id, ArtSet{}}});
    CHECK(report.failures.size() == 1);
    CHECK(backend.art_calls == 0);
    CHECK(state.games.empty());
}

TEST_CASE("SteamShortcuts: a whole sync asks before taking over and backs up once",
          "[steam_shortcuts]") {
    const fs::path dir = TempDir("runsync");
    SteamAccount account{dir / "Steam", AccountA, "test"};
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0x97000001u, "Edinx \xE2\x80\x93 Super Mario Odyssey", AppImage,
               "-f -g \"/run/media/sd card/smo.xci\"")
        .End()
        .End();
    WriteText(account.ShortcutsVdf(), b.out);
    const std::string original = b.out;
    OfflineBackend backend{account.ShortcutsVdf(), account.GridDir()};
    REQUIRE(backend.Load());

    SyncRequest req;
    req.games = {Botw, Smo};
    req.options = Options();
    req.date = "20261127";
    req.take_over = TakeOverChoice::Ask;
    auto r = RunSync(req, backend, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(r.added == 1); // Botw; Smo waits for the answer
    REQUIRE(r.take_over_names.size() == 1);
    CHECK(r.take_over_names[0] == "Edinx \xE2\x80\x93 Super Mario Odyssey");
    CHECK(r.in_steam == 1);
    const fs::path backup = account.ShortcutsVdf().string() + ".JiNX-before-sync-20261127";
    CHECK(r.backup == backup);
    CHECK(ReadText(backup) == original);
    CHECK(DescribeResult(r) == "1 game in Steam, 1 added");

    // "Yes": taken over, renamed; no second backup
    req.take_over = TakeOverChoice::Yes;
    req.date = "20261128";
    r = RunSync(req, backend, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(r.taken_over == 1);
    CHECK(r.renamed == 1);
    CHECK(r.in_steam == 2);
    CHECK(r.backup.empty());
    CHECK(!fs::exists(account.ShortcutsVdf().string() + ".JiNX-before-sync-20261128"));
    CHECK(DescribeResult(r) == "2 games in Steam, 1 renamed, 1 taken over");

    // Another account signed in: nothing happens
    req.running_account = [] { return std::optional<uint32_t>{AccountA + 1}; };
    r = RunSync(req, backend, account, dir / "state");
    CHECK(!r.ok);
    CHECK(!r.error.empty());

    // Another sync of the same account still running
    req.running_account = [] { return std::optional<uint32_t>{AccountA}; };
    req.lock_wait_ms = 0;
    {
        const StateLock other{StateFile(dir / "state", AccountA), 0};
        r = RunSync(req, backend, account, dir / "state");
        CHECK(!r.ok);
    }
    // Cancelled before it starts: nothing changes
    std::atomic_bool cancel{true};
    req.cancel = &cancel;
    req.options.hidden = {Botw.title_id};
    r = RunSync(req, backend, account, dir / "state");
    CHECK(r.cancelled);
    CHECK(r.removed == 0);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: \"No\" leaves hand-made shortcuts alone", "[steam_shortcuts]") {
    const fs::path dir = TempDir("runsync-no");
    SteamAccount account{dir / "Steam", AccountA, "test"};
    VdfBytes b;
    b.Map("shortcuts")
        .Entry(0, 0x97000002u, "Edinx - Super Mario Odyssey", AppImage, "")
        .End()
        .End();
    WriteText(account.ShortcutsVdf(), b.out);
    OfflineBackend backend{account.ShortcutsVdf(), account.GridDir()};
    REQUIRE(backend.Load());
    const std::string hand = EntryBytes(backend, 0x97000002u);
    SyncRequest req;
    req.games = {Smo};
    req.options = Options();
    req.take_over = TakeOverChoice::No;
    const auto r = RunSync(req, backend, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(r.take_over_names.empty());
    CHECK(r.added == 1);
    CHECK(EntryBytes(backend, 0x97000002u) == hand);
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: every sync puts our shortcuts in the Nintendo Switch collection",
          "[steam_shortcuts]") {
    // Steam's shortcuts in a shortcuts.vdf, the collection calls recorded
    class CollectionSpy final : public SteamBackend {
    public:
        explicit CollectionSpy(OfflineBackend& inner_) : inner{inner_} {}
        std::optional<std::vector<Shortcut>> List() override { return inner.List(); }
        std::optional<uint32_t> Add(const Shortcut& s) override { return inner.Add(s); }
        bool Rename(uint32_t a, const std::string& n) override { return inner.Rename(a, n); }
        bool SetLaunchOptions(uint32_t a, const std::string& o) override {
            return inner.SetLaunchOptions(a, o);
        }
        bool SetExe(uint32_t a, const std::string& e) override { return inner.SetExe(a, e); }
        bool SetStartDir(uint32_t a, const std::string& d) override {
            return inner.SetStartDir(a, d);
        }
        bool SetArt(uint32_t a, ArtKind k, const std::string& p) override {
            return inner.SetArt(a, k, p);
        }
        bool Remove(uint32_t a) override { return inner.Remove(a); }
        bool EnsureCollection(const std::string& name, const std::vector<uint32_t>& add,
                              const std::vector<uint32_t>& remove, std::string& reason) override {
            calls.push_back(Call{name, add, remove});
            if (!fail.empty()) {
                reason = fail;
                return false;
            }
            return true;
        }
        struct Call {
            std::string name;
            std::vector<uint32_t> add, remove;
        };
        OfflineBackend& inner;
        std::vector<Call> calls;
        std::string fail;
    };

    const fs::path dir = TempDir("collection");
    SteamAccount account{dir / "Steam", AccountA, "test"};
    VdfBytes b;
    b.Map("shortcuts").Entry(0, 0x90000001u, "Some other game", "/usr/bin/other", "").End().End();
    WriteText(account.ShortcutsVdf(), b.out);
    OfflineBackend offline{account.ShortcutsVdf(), account.GridDir()};
    REQUIRE(offline.Load());
    CollectionSpy spy{offline};

    SyncRequest req;
    req.games = {Botw, Smo};
    req.options = Options();
    req.date = "20261127";
    req.collection = std::string{SwitchCollection};
    auto r = RunSync(req, spy, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(r.added == 2);
    CHECK(r.collection_error.empty());
    auto state = LoadState(StateFile(dir / "state", AccountA), AccountA);
    REQUIRE(state);
    const uint32_t botw = state->games.at(Botw.title_id).appid;
    const uint32_t smo = state->games.at(Smo.title_id).appid;
    std::vector<uint32_t> both{botw, smo};
    std::sort(both.begin(), both.end());
    REQUIRE(spy.calls.size() == 1);
    CHECK(spy.calls[0].name == "Nintendo Switch");
    CHECK(spy.calls[0].add == both); // ours only: not "Some other game"
    CHECK(spy.calls[0].remove.empty());

    // Smo hidden: its shortcut is removed and taken out; Steam is busy, so it stays to do
    req.options.hidden = {Smo.title_id};
    spy.fail = "Steam did not answer";
    r = RunSync(req, spy, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(r.removed == 1);
    REQUIRE(spy.calls.size() == 2);
    CHECK(spy.calls[1].add == std::vector<uint32_t>{botw});
    CHECK(spy.calls[1].remove == std::vector<uint32_t>{smo});
    CHECK(r.collection_error == "\"Nintendo Switch\" collection: Steam did not answer");
    CHECK(DescribeResult(r) ==
          "1 game in Steam, 1 removed; \"Nintendo Switch\" collection: Steam did not answer");
    state = LoadState(StateFile(dir / "state", AccountA), AccountA);
    REQUIRE(state);
    CHECK(state->collection_drop == std::set<uint32_t>{smo});

    // Next sync: taken out then, and done with
    spy.fail.clear();
    r = RunSync(req, spy, account, dir / "state");
    REQUIRE(r.ok);
    REQUIRE(spy.calls.size() == 3);
    CHECK(spy.calls[2].remove == std::vector<uint32_t>{smo});
    CHECK(DescribeResult(r) == "1 game in Steam");
    r = RunSync(req, spy, account, dir / "state");
    REQUIRE(spy.calls.size() == 4);
    CHECK(spy.calls[3].remove.empty());
    CHECK(spy.calls[3].add == std::vector<uint32_t>{botw});

    // Switch off: the collection is left alone
    req.collection.clear();
    r = RunSync(req, spy, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(spy.calls.size() == 4);

    // Cancelled: no collection call either
    std::atomic_bool cancel{true};
    req.collection = std::string{SwitchCollection};
    req.cancel = &cancel;
    r = RunSync(req, spy, account, dir / "state");
    CHECK(spy.calls.size() == 4);

    // Steam closed: shortcuts.vdf has no collections
    std::string reason;
    CHECK(!offline.EnsureCollection("Nintendo Switch", {botw}, {}, reason));
    CHECK(reason == "not supported offline");
    fs::remove_all(dir);
}

TEST_CASE("SteamShortcuts: removed shortcuts waiting to leave the collection are in the state",
          "[steam_shortcuts]") {
    AccountState state{AccountA, {}};
    state.games["0100000000010000"] = ShortcutRecord{0x80000001u, true, false, "Game", {}, {}};
    state.collection_drop = {0x80000002u, 0xFFFFFFFFu};
    const auto back = StateFromJson(StateToJson(state), AccountA);
    REQUIRE(back);
    CHECK(back->collection_drop == state.collection_drop);
    AccountState empty{AccountA, {}};
    CHECK(StateToJson(empty).find("collection_drop") == std::string::npos);
}

TEST_CASE("SteamShortcuts: a drive taken out changes nothing in Steam", "[steam_shortcuts]") {
    // Every write to Steam counted; the collection calls recorded
    class WriteSpy final : public SteamBackend {
    public:
        explicit WriteSpy(OfflineBackend& inner_) : inner{inner_} {}
        std::optional<std::vector<Shortcut>> List() override { return inner.List(); }
        std::optional<uint32_t> Add(const Shortcut& s) override { ++writes; return inner.Add(s); }
        bool Rename(uint32_t a, const std::string& n) override { ++writes; return inner.Rename(a, n); }
        bool SetLaunchOptions(uint32_t a, const std::string& o) override {
            ++writes;
            return inner.SetLaunchOptions(a, o);
        }
        bool SetExe(uint32_t a, const std::string& e) override { ++writes; return inner.SetExe(a, e); }
        bool SetStartDir(uint32_t a, const std::string& d) override {
            ++writes;
            return inner.SetStartDir(a, d);
        }
        bool SetArt(uint32_t a, ArtKind k, const std::string& p) override {
            ++writes;
            return inner.SetArt(a, k, p);
        }
        bool Remove(uint32_t a) override { ++writes; return inner.Remove(a); }
        bool EnsureCollection(const std::string&, const std::vector<uint32_t>& add,
                              const std::vector<uint32_t>& remove, std::string&) override {
            last_add = add;
            last_remove = remove;
            return true;
        }
        OfflineBackend& inner;
        int writes = 0;
        std::vector<uint32_t> last_add, last_remove;
    };

    const fs::path dir = TempDir("drive-out");
    SteamAccount account{dir / "Steam", AccountA, "test"};
    OfflineBackend offline{account.ShortcutsVdf(), account.GridDir()};
    REQUIRE(offline.Load());
    WriteSpy spy{offline};
    SyncRequest req;
    req.options = Options();
    req.date = "20261127";
    req.collection = std::string{SwitchCollection};

    // Smo is on the SD card
    req.games = {Botw, Smo};
    auto r = RunSync(req, spy, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(r.added == 2);
    auto state = LoadState(StateFile(dir / "state", AccountA), AccountA);
    REQUIRE(state);
    const uint32_t botw = state->games.at(Botw.title_id).appid;
    const uint32_t smo = state->games.at(Smo.title_id).appid;
    std::vector<uint32_t> both{botw, smo};
    std::sort(both.begin(), both.end());

    // The card is out: the rescan finds only Botw. Nothing is written, nothing counts as
    // removed, Smo stays in the state and in the collection
    spy.writes = 0;
    req.games = {Botw};
    r = RunSync(req, spy, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(spy.writes == 0);
    CHECK(r.added == 0);
    CHECK(r.removed == 0);
    CHECK(spy.last_add == both);
    CHECK(spy.last_remove.empty());
    state = LoadState(StateFile(dir / "state", AccountA), AccountA);
    REQUIRE(state);
    CHECK(state->games.at(Smo.title_id).appid == smo);
    CHECK(state->collection_drop.empty());
    CHECK(offline.List()->size() == 2);

    // The card is back: the same shortcut, nothing added twice
    req.games = {Botw, Smo};
    r = RunSync(req, spy, account, dir / "state");
    REQUIRE(r.ok);
    CHECK(spy.writes == 0);
    CHECK(r.added == 0);
    CHECK(offline.List()->size() == 2);
    state = LoadState(StateFile(dir / "state", AccountA), AccountA);
    REQUIRE(state);
    CHECK(state->games.at(Smo.title_id).appid == smo);
    fs::remove_all(dir);
}
