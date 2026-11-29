// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Sample renders of the Steam shortcut art, to look at. Icons are drawn here from math, never
// taken from a game. The checks are tests/steam_shortcuts/steam_shortcuts_art.cpp.
//   art_tool samples <out_dir> [font] renders the sample titles into out_dir

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "companion_assets/png.h"
#include "steam_shortcuts/art.h"

namespace fs = std::filesystem;
using namespace Jinx::SteamShortcuts;
using CompanionAssets::Image;

namespace {

// Three made-up 256x256 icons: gradients, rings, stripes and a star.
Image TestIcon(int style) {
    Image img(256, 256);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            u8* p = img.Row(y) + x * 4;
            const double dx = x - 128.0, dy = y - 118.0;
            const double d = std::sqrt(dx * dx + dy * dy);
            int r = 0, g = 0, b = 0;
            if (style == 0) { // teal sky, gold disc and ring, dark ground
                r = 20 + y / 4;
                g = 90 + y / 3;
                b = 110 + y / 5;
                if (d < 54) {
                    r = 236, g = 190, b = 70;
                } else if (d > 70 && d < 80) {
                    r = 250, g = 230, b = 160;
                }
                if (y > 200) {
                    r = 30, g = 52, b = 40;
                }
            } else if (style == 1) { // blue/red diagonal bands, white star-ish shape
                const bool band = ((x + y) / 32) % 2 == 0;
                r = band ? 40 : 210;
                g = band ? 90 : 50;
                b = band ? 200 : 60;
                const double a = std::atan2(dy, dx);
                if (d < 40 + 30 * std::cos(5 * a)) {
                    r = g = b = 245;
                }
            } else { // purple vignette with a pink ring and grid
                r = 70 - static_cast<int>(d / 6);
                g = 30;
                b = 110 - static_cast<int>(d / 5);
                if (d > 60 && d < 84) {
                    r = 240, g = 110, b = 170;
                }
                if (x % 32 == 0 || y % 32 == 0) {
                    r += 30, g += 30, b += 30;
                }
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
    int icon; // -1: no icon
};

// Made-up title IDs.
const Sample Samples[] = {
    {"0100000000A00001", "The Legend of Zelda: Tears of the Kingdom", 0},
    {"0100000000A00002", "Mario + Rabbids Kingdom Battle", 1},
    {"0100000000A00003", "ゼルダの伝説　ティアーズ オブ ザ キングダム", 0},
    {"0100000000A00004", "젤다의 전설 티어스 오브 더 킹덤", 2},
    {"0100000000A00005", "塞尔达传说 王国之泪", 1},
    {"0100000000A00006", "ARMS", 2},
    {"0100000000A00007", "Xenoblade Chronicles 2: Torna ~ The Golden Country", 2},
    {"0100000000A00008", "Super Mario Bros. Wonder", -1},
    {"0100000000A00009", "ポケットモンスター スカーレット", -1},
};

Game MakeGame(const Sample& s, const fs::path& icon_dir) {
    Game g;
    g.title_id = s.tid;
    g.title = s.title;
    g.file = std::string("/games/") + s.tid + ".nsp";
    if (s.icon >= 0) {
        const fs::path icon = icon_dir / (std::string(s.tid) + ".png");
        if (!fs::exists(icon)) {
            CompanionAssets::WritePng(icon, TestIcon(s.icon), 6);
        }
        g.icon_png = icon.string();
    }
    return g;
}

int Samples_(const fs::path& out, const ArtOptions& opts) {
    fs::create_directories(out / "icons");
    for (const auto& s : Samples) {
        std::string error;
        const auto set = BuildArt(MakeGame(s, out / "icons"), out, opts, &error);
        if (!set) {
            std::fprintf(stderr, "%s: %s\n", s.tid, error.c_str());
            return 1;
        }
        std::printf("%s %s  %s\n", s.tid, set->hash.c_str(), s.title);
    }
    return 0;
}

} // Anonymous namespace

int main(int argc, char* argv[]) {
    const std::string cmd = argc > 1 ? argv[1] : "";
    ArtOptions opts;
    if (cmd == "samples" && argc > 2) {
        opts.fonts = {argc > 3 ? argv[3] : ART_DEFAULT_FONT};
        return Samples_(argv[2], opts);
    }
    std::fprintf(stderr, "usage: art_tool samples <out_dir> [font]\n");
    return 2;
}
