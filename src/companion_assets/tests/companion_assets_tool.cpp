// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Standalone test tool of the companion assets library (not part of JiNX's build):
//   companion_assets_tool selftest
//   companion_assets_tool build --romfs <dir> --out <dir> [--game botw|totk|mk8dx] [--priority H-4,G-4]
//                         [--layer surface] [--jobs N] ...   (totk: --priority surface:H-4/sky:H-4)
//   companion_assets_tool extract --romfs <dir> --to <dir>
//   companion_assets_tool compare <python out> <c++ out>   (JSON bytes, PNG pixels)
//   companion_assets_tool astc <blocks file>                (astc_blocks.py: blocks + Python pixels)
//   companion_assets_tool mk8dx [--keep] | --romfs <dir> --expect <file>   (made-up mk8dx/1 RomFS: build + verify)
//   companion_assets_tool module-points <romfs dir>       (the BotW module's points rows, botw_module_points_check.py)

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <zlib.h>

#include "companion_assets/astc.h"
#include "companion_assets/botw/botw.h"
#include "companion_assets/botw/module_points.h"
#include "companion_assets/cli.h"
#include "companion_assets/compact.h"
#include "companion_assets/image.h"
#include "companion_assets/profiles.h"
#include "companion_assets/png.h"

int RunSelfTest();
int RunMk8dxCheck(const std::vector<std::string>& args);

namespace {

namespace fs = std::filesystem;
using namespace CompanionAssets;

std::map<std::string, fs::path> Files(const fs::path& root) {
    std::map<std::string, fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it{root, ec}, end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            out[fs::relative(it->path(), root).generic_string()] = it->path();
        }
    }
    return out;
}

int Compare(const fs::path& a, const fs::path& b) {
    const auto fa = Files(a), fb = Files(b);
    const std::set<std::string> ignore{"assets.json", "assets-progress.json"};
    int problems = 0, json = 0, png = 0;
    std::map<std::string, int> by_folder;
    const auto report = [&](const std::string& what) {
        const auto colon = what.find(": ");
        const auto rel = colon == std::string::npos ? what : what.substr(colon + 2);
        ++by_folder[rel.substr(0, rel.find('/'))];
        if (++problems <= 40) {
            std::printf("%s\n", what.c_str());
        }
    };
    for (const auto& [rel, path] : fa) {
        if (ignore.count(rel) || rel.ends_with(".tmp")) {
            continue;
        }
        const auto it = fb.find(rel);
        if (it == fb.end()) {
            report("only in A: " + rel);
            continue;
        }
        const auto da = ReadHostFile(path), db = ReadHostFile(it->second);
        if (!da || !db) {
            report("unreadable: " + rel);
            continue;
        }
        if (rel.ends_with(".png")) {
            ++png;
            const auto ia = DecodePng(*da), ib = DecodePng(*db);
            if (!ia || !ib) {
                report("bad PNG: " + rel);
            } else if (ia->w != ib->w || ia->h != ib->h || ia->data != ib->data) {
                std::size_t diff = 0;
                for (std::size_t i = 0; i < std::min(ia->data.size(), ib->data.size()); ++i) {
                    diff += ia->data[i] != ib->data[i];
                }
                report("pixels differ: " + rel + " (" + std::to_string(ia->w) + "x" +
                       std::to_string(ia->h) + " vs " + std::to_string(ib->w) + "x" +
                       std::to_string(ib->h) + ", " + std::to_string(diff) + " bytes)");
            }
        } else {
            ++json;
            if (*da != *db) {
                std::size_t at = 0;
                while (at < da->size() && at < db->size() && (*da)[at] == (*db)[at]) {
                    ++at;
                }
                const auto ctx = [&](const std::vector<u8>& d) {
                    const std::size_t s = at > 40 ? at - 40 : 0;
                    return std::string(d.begin() + static_cast<long>(std::min(s, d.size())),
                                       d.begin() + static_cast<long>(std::min(at + 40, d.size())));
                };
                report("bytes differ: " + rel + " at " + std::to_string(at) + "\n  A: " + ctx(*da) +
                       "\n  B: " + ctx(*db));
            }
        }
    }
    for (const auto& [rel, path] : fb) {
        if (!ignore.count(rel) && !rel.ends_with(".tmp") && !fa.count(rel)) {
            report("only in B: " + rel);
        }
    }
    for (const auto& [folder, n] : by_folder) {
        std::printf("  %s: %d\n", folder.c_str(), n);
    }
    std::printf("compared %d PNG and %d other files: %d problem(s)\n", png, json, problems);
    return problems == 0 ? 0 : 1;
}

int CheckAstc(const fs::path& file) {
    const auto data = ReadHostFile(file);
    if (!data) {
        std::fprintf(stderr, "cannot read %s\n", file.string().c_str());
        return 2;
    }
    std::size_t at = 0, blocks = 0, bad = 0;
    std::vector<u8> px;
    while (at + 19 <= data->size()) {
        const int bw = (*data)[at], bh = (*data)[at + 1];
        const bool srgb = (*data)[at + 2] != 0;
        const u8* block = data->data() + at + 3;
        const std::size_t n = static_cast<std::size_t>(bw * bh * 4);
        if (at + 19 + n > data->size()) {
            break;
        }
        px.assign(n, 0);
        Astc::DecodeBlock(block, bw, bh, srgb, px.data());
        if (std::memcmp(px.data(), data->data() + at + 19, n) != 0 && ++bad <= 10) {
            std::string hex;
            for (int i = 15; i >= 0; --i) {
                char b[4];
                std::snprintf(b, sizeof(b), "%02x", block[i]);
                hex += b;
            }
            std::printf("differs: %dx%d%s block 0x%s\n", bw, bh, srgb ? " sRGB" : "", hex.c_str());
        }
        ++blocks;
        at += 19 + n;
    }
    std::printf("ASTC: %zu blocks, %zu differ\n", blocks, bad);
    return bad == 0 && blocks > 0 ? 0 : 1;
}

} // Anonymous namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s selftest | mk8dx | build | extract | compare A B\n", argv[0]);
        return 2;
    }
    const std::string cmd = argv[1];
    if (cmd == "selftest") {
        return RunSelfTest();
    }
    if (cmd == "mk8dx") {
        return RunMk8dxCheck(std::vector<std::string>(argv + 2, argv + argc));
    }
    if (cmd == "astc" && argc == 3) {
        return CheckAstc(argv[2]);
    }
    if (cmd == "bench-recompress" && argc >= 3) {
        // RecompressPng over the PNGs of a folder (no writing, no idle priority): time and ratio
        const std::size_t limit = argc >= 4 ? std::strtoul(argv[3], nullptr, 10) : 1000000;
        u64 before = 0, after = 0, python = 0, n = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (const auto& [rel, path] : Files(argv[2])) {
            if (!rel.ends_with(".png") || n >= limit) {
                continue;
            }
            const auto data = ReadHostFile(path);
            const auto r = RecompressPng(*data, 9);
            // What the Python writer makes of the same pixels: no filter, zlib level 6
            if (const auto img = DecodePng(*data)) {
                const bool alpha = !IsOpaque(*img);
                const std::size_t ch = alpha ? 4 : 3, stride = img->w * ch;
                std::vector<u8> raw;
                raw.reserve((stride + 1) * img->h);
                for (int y = 0; y < img->h; ++y) {
                    raw.push_back(0);
                    for (int x = 0; x < img->w; ++x) {
                        raw.insert(raw.end(), img->Row(y) + 4 * x, img->Row(y) + 4 * x + ch);
                    }
                }
                uLongf zs = compressBound(static_cast<uLong>(raw.size()));
                std::vector<u8> z(zs);
                compress2(z.data(), &zs, raw.data(), static_cast<uLong>(raw.size()), 6);
                python += zs + 57; // signature, IHDR, IDAT and IEND framing
            }
            before += data->size();
            after += r.status == RecompressStatus::Smaller ? r.bytes.size() : data->size();
            ++n;
        }
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%llu PNGs, %.1f MB -> %.1f MB (%.1f%%; Python's encoding %.1f MB), %.1f s, "
                    "%.2f s per MB\n",
                    static_cast<unsigned long long>(n), before / 1e6, after / 1e6,
                    100.0 * after / std::max<u64>(1, before), python / 1e6, s,
                    s / std::max(1e-9, before / 1e6));
        return 0;
    }
    if (cmd == "module-points" && argc == 3) {
        DirectorySource source{argv[2]};
        try {
            std::printf("%s\n", Botw::EncodeModulePoints(Botw::BuildModulePoints(source)).c_str());
        } catch (const FormatError& e) {
            std::printf("error: %s\n", e.what());
            return 1;
        }
        return 0;
    }
    if (cmd == "compare" && argc == 4) {
        return Compare(argv[2], argv[3]);
    }
    std::vector<std::string> args(argv + 2, argv + argc);
    std::string error;
    auto parsed = ParseCliArgs(args, error);
    if (!parsed) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    std::string romfs, game_name;
    for (std::size_t i = 0; i < parsed->rest.size(); ++i) {
        if (parsed->rest[i] == "--romfs" && i + 1 < parsed->rest.size()) {
            romfs = parsed->rest[++i];
        } else if (parsed->rest[i] == "--game" && i + 1 < parsed->rest.size()) {
            game_name = parsed->rest[++i];
        } else if (parsed->rest[i] == "--to" && i + 1 < parsed->rest.size()) {
            parsed->extract_to = parsed->rest[++i];
        } else {
            std::fprintf(stderr, "unknown argument %s\n", parsed->rest[i].c_str());
            return 2;
        }
    }
    if (romfs.empty() || (cmd != "build" && cmd != "extract") ||
        (cmd == "extract" && parsed->extract_to.empty())) {
        std::fprintf(stderr, "usage: %s build|extract --romfs <dir> ...\n", argv[0]);
        return 2;
    }
    DirectorySource source{romfs};
    // --game botw|totk, else the game whose marker file the folder has
    const Profile* profile = game_name.empty() ? ProfileForRomFS(source) : ProfileForGame(game_name);
    if (profile == nullptr) {
        std::fprintf(stderr, "no known game in %s (give --game botw|totk|mk8dx)\n", romfs.c_str());
        return 2;
    }
    GameIdentity game;
    game.title_id = profile->title_id;
    game.build = "dir";
    game.version = "";
    game.origin = romfs;
    return RunCli(*profile, source, game, *parsed);
}
