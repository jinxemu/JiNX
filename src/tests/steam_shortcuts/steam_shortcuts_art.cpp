// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Steam shortcut art: sizes, the credit, the hash and same input -> same bytes. The icons are
// drawn here from math, never taken from a game. The font is the one JiNX ships
// (STEAM_SHORTCUTS_ART_FONT, set by the build).

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "companion_assets/png.h"
#include "steam_shortcuts/art.h"

namespace fs = std::filesystem;
using namespace Jinx::SteamShortcuts;
using CompanionAssets::Image;

namespace {

// A made-up 256x256 icon: teal sky, gold disc and ring, dark ground.
Image TestIcon() {
    Image img(256, 256);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            u8* p = img.Row(y) + x * 4;
            const double dx = x - 128.0, dy = y - 118.0;
            const double d = std::sqrt(dx * dx + dy * dy);
            int r = 20 + y / 4, g = 90 + y / 3, b = 110 + y / 5;
            if (d < 54) {
                r = 236, g = 190, b = 70;
            } else if (d > 70 && d < 80) {
                r = 250, g = 230, b = 160;
            }
            if (y > 200) {
                r = 30, g = 52, b = 40;
            }
            p[0] = static_cast<u8>(std::clamp(r, 0, 255));
            p[1] = static_cast<u8>(std::clamp(g, 0, 255));
            p[2] = static_cast<u8>(std::clamp(b, 0, 255));
            p[3] = 255;
        }
    }
    return img;
}

struct Sample {
    const char* tid;
    const char* title;
    bool icon;
};

// Made-up title IDs; Latin, Japanese, Korean and Chinese titles, with and without an icon.
const Sample Samples[] = {
    {"0100000000A00001", "The Legend of Zelda: Tears of the Kingdom", true},
    {"0100000000A00003", "ゼルダの伝説　ティアーズ オブ ザ キングダム", true},
    {"0100000000A00004", "젤다의 전설 티어스 오브 더 킹덤", false},
    {"0100000000A00005", "塞尔达传说 王国之泪", true},
    {"0100000000A00006", "ARMS", false},
};

std::vector<u8> Bytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

Game MakeGame(const Sample& s, const fs::path& icon_dir) {
    Game g;
    g.title_id = s.tid;
    g.title = s.title;
    g.file = std::string("/games/") + s.tid + ".nsp";
    if (s.icon) {
        const fs::path icon = icon_dir / (std::string(s.tid) + ".png");
        if (!fs::exists(icon)) {
            CompanionAssets::WritePng(icon, TestIcon(), 6);
        }
        g.icon_png = icon.string();
    }
    return g;
}

ArtOptions Options() {
    ArtOptions opts;
    opts.fonts = {STEAM_SHORTCUTS_ART_FONT};
    return opts;
}

struct TempDir {
    fs::path path;
    TempDir() {
        static std::atomic_int counter{0};
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() /
               ("JiNX-art-test-" + std::to_string(now) + "-" + std::to_string(counter++));
        fs::remove_all(path);
        fs::create_directories(path / "icons");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

} // Anonymous namespace

TEST_CASE("SteamShortcuts art: same input, same bytes", "[steam_shortcuts][art]") {
    const TempDir a, b;
    for (const auto& s : Samples) {
        const auto sa = BuildArt(MakeGame(s, a.path / "icons"), a.path, Options());
        const auto sb = BuildArt(MakeGame(s, b.path / "icons"), b.path, Options());
        REQUIRE(sa.has_value());
        REQUIRE(sb.has_value());
        CHECK(sa->hash == sb->hash);
        REQUIRE(sa->files.size() == 5);
        for (const auto& [kind, file] : sa->files) {
            CHECK(!Bytes(file).empty());
            CHECK(Bytes(file) == Bytes(sb->files.at(kind)));
        }
    }
}

TEST_CASE("SteamShortcuts art: sizes, credit and hash", "[steam_shortcuts][art]") {
    const TempDir dir;
    const Game zelda = MakeGame(Samples[0], dir.path / "icons");
    const auto set = BuildArt(zelda, dir.path, Options());
    REQUIRE(set.has_value());
    CHECK(ArtInputHash(zelda, Options()) == set->hash);
    CHECK(set->credit == ArtCredit);

    const auto size = [](const std::string& f) { return CompanionAssets::PngSize(Bytes(f)); };
    CHECK(size(set->files.at(ArtKind::Grid)) == std::pair{600, 900});
    CHECK(size(set->files.at(ArtKind::Wide)) == std::pair{920, 430});
    CHECK(size(set->files.at(ArtKind::Hero)) == std::pair{1920, 620});
    CHECK(size(set->files.at(ArtKind::Icon)) == std::pair{256, 256});
    const auto logo = CompanionAssets::DecodePng(Bytes(set->files.at(ArtKind::Logo)));
    REQUIRE(logo.has_value());
    CHECK(logo->data[3] == 0); // transparent corner
    CHECK(logo->w > 400);

    // An unchanged stamp skips the render: a file touched in between stays as it is
    const std::string hero = set->files.at(ArtKind::Hero);
    CompanionAssets::WriteFileAtomic(hero, std::vector<u8>{1, 2, 3});
    BuildArt(zelda, dir.path, Options());
    CHECK(Bytes(hero) == std::vector<u8>{1, 2, 3});

    Game renamed = zelda;
    renamed.title += " Deluxe";
    CHECK(ArtInputHash(renamed, Options()) != ArtInputHash(zelda, Options()));
}

TEST_CASE("SteamShortcuts art: bad input", "[steam_shortcuts][art]") {
    const TempDir dir;
    const Game zelda = MakeGame(Samples[0], dir.path / "icons");

    Game broken = zelda;
    broken.title_id = "0100000000A000FF";
    broken.icon_png = (dir.path / "not-a-png.png").string();
    CompanionAssets::WriteFileAtomic(broken.icon_png, std::vector<u8>{'n', 'o'});
    CHECK(BuildArt(broken, dir.path, Options()).has_value()); // a full set from the title

    Game no_tid = zelda;
    no_tid.title_id.clear();
    CHECK(!BuildArt(no_tid, dir.path, Options()).has_value());

    ArtOptions bad;
    bad.fonts = {dir.path / "missing.otf"};
    std::string error;
    CHECK(!BuildArt(zelda, dir.path, bad, &error).has_value());
    CHECK(!error.empty());
}
