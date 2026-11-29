// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// `companion_assets_tool mk8dx`: builds a made-up Mario Kart 8 Deluxe RomFS (synthetic_mk8dx.py, no
// game data) with the mk8dx/1 profile and checks the whole output against what the generator
// computed: the files, the JSON, the sizes, toMap and fit, pixels, and the TrueType fonts.
//
//   companion_assets_tool mk8dx [--keep] [--jobs N]          generate (python3), build, verify
//   companion_assets_tool mk8dx --romfs <dir> --expect <file> [--out <dir>]   an existing pair

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <unistd.h>

#include "companion_assets/builder.h"
#include "companion_assets/cli.h"
#include "companion_assets/formats.h"
#include "companion_assets/png.h"
#include "companion_assets/profiles.h"
#include "companion_assets/source.h"

#ifndef CA_TESTS_DIR
#define CA_TESTS_DIR "."
#endif

int RunMk8dxCheck(const std::vector<std::string>& args);

namespace {

namespace fs = std::filesystem;
using namespace CompanionAssets;

int failures = 0;

void Fail(const std::string& what) {
    if (++failures <= 60) {
        std::printf("FAIL: %s\n", what.c_str());
    }
}

void Expect(bool ok, const std::string& what) {
    if (!ok) {
        Fail(what);
    }
}

// Order-insensitive comparison of two documents
nlohmann::json Plain(const Json& j) {
    return nlohmann::json::parse(j.dump());
}

bool Near(const Json& a, double want, double tol) {
    return a.is_number() && std::fabs(a.get<double>() - want) <= tol;
}

std::string Hex(const std::vector<u8>& d) {
    std::string out;
    for (const u8 b : d) {
        char c[4];
        std::snprintf(c, sizeof(c), "%02x", b);
        out += c;
    }
    return out;
}

// ---- pictures ----------------------------------------------------------------------------------

std::optional<Image> LoadPng(const fs::path& path) {
    const auto data = ReadHostFile(path);
    if (!data) {
        return std::nullopt;
    }
    return DecodePng(*data);
}

// [x, y, [r, g, b, a]]: a transparent pixel only has its alpha checked (the color is not kept)
void CheckPixels(const Image& img, const Json& pixels, const std::string& what) {
    for (const auto& p : pixels) {
        const int x = p[0].get<int>(), y = p[1].get<int>();
        if (x < 0 || y < 0 || x >= img.w || y >= img.h) {
            Fail(what + ": pixel " + std::to_string(x) + "," + std::to_string(y) + " outside");
            continue;
        }
        const u8* px = img.Row(y) + 4 * x;
        const auto& want = p[2];
        const bool clear = want[3].get<int>() == 0;
        bool ok = px[3] == want[3].get<int>();
        for (int c = 0; c < 3 && !clear; ++c) {
            ok = ok && px[c] == want[static_cast<std::size_t>(c)].get<int>();
        }
        if (!ok) {
            Fail(what + ": pixel " + std::to_string(x) + "," + std::to_string(y) + " is " +
                 Hex({px, px + 4}) + ", want " + Hex({static_cast<u8>(want[0].get<int>()),
                                                      static_cast<u8>(want[1].get<int>()),
                                                      static_cast<u8>(want[2].get<int>()),
                                                      static_cast<u8>(want[3].get<int>())}));
        }
    }
}

void CheckPicture(const fs::path& out, const std::string& file, int w, int h, const Json& pixels,
                  const std::string& what) {
    const auto img = LoadPng(out / file);
    if (!img) {
        Fail(what + ": " + file + " is missing or not a PNG");
        return;
    }
    Expect(img->w == w && img->h == h,
           what + ": " + file + " is " + std::to_string(img->w) + "x" + std::to_string(img->h));
    CheckPixels(*img, pixels, what + " " + file);
}

// ---- TrueType ----------------------------------------------------------------------------------

struct Ttf {
    std::vector<u8> d;
    u32 U32(std::size_t at) const {
        return at + 4 <= d.size() ? static_cast<u32>(d[at]) << 24 | d[at + 1] << 16 | d[at + 2] << 8 | d[at + 3] : 0;
    }
    u32 U16(std::size_t at) const {
        return at + 2 <= d.size() ? static_cast<u32>(d[at]) << 8 | d[at + 1] : 0;
    }
    std::size_t Table(const char* tag) const {
        const std::size_t n = U16(4);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t rec = 12 + 16 * i;
            if (rec + 16 <= d.size() && std::string(d.begin() + static_cast<long>(rec),
                                                    d.begin() + static_cast<long>(rec) + 4) == tag) {
                return U32(rec + 8);
            }
        }
        return 0;
    }
    int NumGlyphs() const {
        return static_cast<int>(U16(Table("maxp") + 4));
    }
    // The glyph a code maps to through the format 12 subtable; -1 when none
    int Glyph(u32 code) const {
        const std::size_t cmap = Table("cmap");
        const std::size_t n = U16(cmap + 2);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t sub = cmap + U32(cmap + 4 + 8 * i + 4);
            if (U16(sub) != 12) {
                continue;
            }
            const std::size_t groups = U32(sub + 12);
            for (std::size_t g = 0; g < groups; ++g) {
                const std::size_t at = sub + 16 + 12 * g;
                if (code >= U32(at) && code <= U32(at + 4)) {
                    return static_cast<int>(U32(at + 8) + (code - U32(at)));
                }
            }
        }
        return -1;
    }
    int Contours(int glyph) const {
        const std::size_t loca = Table("loca"), glyf = Table("glyf");
        const u32 a = U32(loca + 4 * static_cast<std::size_t>(glyph));
        const u32 b = U32(loca + 4 * static_cast<std::size_t>(glyph) + 4);
        if (b <= a) {
            return 0;
        }
        return static_cast<s16>(U16(glyf + a));
    }
};

void CheckFont(const fs::path& out, const std::string& name, const Json& font) {
    const auto bytes = ReadHostFile(out / font["file"].get<std::string>());
    if (!bytes || bytes->size() < 12) {
        Fail("font " + name + ": missing");
        return;
    }
    const Ttf ttf{*bytes};
    Expect(ttf.U32(0) == 0x00010000, "font " + name + ": not TrueType");
    Expect(ttf.NumGlyphs() == font["glyphs"].get<int>(),
           "font " + name + ": " + std::to_string(ttf.NumGlyphs()) + " glyphs, want " +
               std::to_string(font["glyphs"].get<int>()));
    for (const auto& [code, contours] : font["codes"].items()) {
        const int g = ttf.Glyph(static_cast<u32>(std::stoul(code)));
        if (g <= 0 || g >= ttf.NumGlyphs()) {
            Fail("font " + name + ": code " + code + " has no glyph");
            continue;
        }
        Expect(ttf.Contours(g) == contours.get<int>(),
               "font " + name + ": code " + code + " has " + std::to_string(ttf.Contours(g)) +
                   " contours, want " + std::to_string(contours.get<int>()));
    }
}

// ---- the parts ---------------------------------------------------------------------------------

void CheckCourses(const fs::path& out, const Json& exp) {
    const Json doc = ReadJsonFile(out / "courses.json");
    if (!doc.is_object() || doc.value("v", 0) != 1 || !doc["courses"].is_object()) {
        Fail("courses.json: missing");
        return;
    }
    const auto& list = doc["courses"];
    std::vector<std::string> keys;
    for (const auto& [k, v] : list.items()) {
        keys.push_back(k);
    }
    std::vector<std::string> want_keys;
    for (const auto& c : exp) {
        want_keys.push_back(c["key"].get<std::string>());
    }
    Expect(keys == want_keys, "courses.json: the courses or their order differ");
    for (const auto& c : exp) {
        const auto key = c["key"].get<std::string>();
        const std::string what = "course " + key;
        if (!list.contains(key)) {
            continue;
        }
        const auto& got = list[key];
        Expect(got.value("name", "") == c["name"].get<std::string>(),
               what + ": name \"" + got.value("name", "") + "\", want \"" + c["name"].get<std::string>() + "\"");
        Expect(got.value("cup", "") == c["cup"].get<std::string>(), what + ": cup");
        Expect(got.value("cupName", "?") == c["cupName"].get<std::string>(), what + ": cupName");
        Expect(got.value("order", -1) == c["order"].get<int>(), what + ": order");
        Expect(got.contains("battle") == c["battle"].get<bool>(), what + ": battle");
        const bool map = c["map"].get<bool>();
        Expect(got.contains("map") == map && got.contains("camera") == map, what + ": map and camera keys");
        Expect(fs::exists(out / "courses" / key) == map, what + ": folder exists only with a map");
        if (!map) {
            continue;
        }
        Expect(got.value("map", "") == "courses/" + key + "/map.png", what + ": map path");
        Expect(got.value("camera", "") == "courses/" + key + "/camera.json", what + ": camera path");
        const int w = c["w"].get<int>(), h = c["h"].get<int>();
        const Json cam = ReadJsonFile(out / "courses" / key / "camera.json");
        Expect(cam.is_object() && cam.value("v", 0) == 1 && cam.value("width", 0) == w && cam.value("height", 0) == h,
               what + ": camera.json size");
        if (!cam.is_object() || !cam["toMap"].is_array() || !cam["fit"].is_array()) {
            Fail(what + ": camera.json has no toMap or fit");
            continue;
        }
        for (std::size_t r = 0; r < 2; ++r) {
            for (std::size_t i = 0; i < 4; ++i) {
                Expect(Near(cam["toMap"][r][i], c["toMap"][r][i].get<double>(), 2.5e-6),
                       what + ": toMap[" + std::to_string(r) + "][" + std::to_string(i) + "] = " +
                           cam["toMap"][r][i].dump() + ", want " + c["toMap"][r][i].dump());
            }
        }
        for (std::size_t i = 0; i < 4; ++i) {
            Expect(Near(cam["fit"][i], c["fit"][i].get<double>(), 1e-6),
                   what + ": fit[" + std::to_string(i) + "] = " + cam["fit"][i].dump() + ", want " +
                       c["fit"][i].dump());
        }
        CheckPicture(out, "courses/" + key + "/map.png", w, h, c["pixels"], what);
        const auto img = LoadPng(out / "courses" / key / "map.png");
        // The edge of the course is crisp and its glow is smooth: going outward along a row the alpha
        // only falls, from opaque to the glow (below `glow`) in at most three pixels (the game's
        // blocks would make steps of 16 output pixels), and the glow itself has no band
        for (const auto& e : c["edges"]) {
            if (!img) {
                break;
            }
            const int y = e["y"].get<int>(), x0 = e["x0"].get<int>(), x1 = e["x1"].get<int>();
            const int glow = e["glow"].get<int>();
            int steep = 0, prev = 256;
            bool falling = true;
            for (int x = x1; x >= x0; --x) {
                const int a = img->Row(y)[4 * x + 3];
                falling = falling && a <= prev + 4;  // the filter rings a little at the halo's own steps
                prev = a;
                steep += a > glow && a < 255;
            }
            const int start = img->Row(y)[4 * x1 + 3], end = img->Row(y)[4 * x0 + 3];
            Expect(start == 255 && end > 0 && end <= glow && falling && steep <= 3,
                   what + ": the edge at row " + std::to_string(y) + " is not crisp with a smooth glow (alpha " +
                       std::to_string(start) + " to " + std::to_string(end) + ", " + std::to_string(steep) +
                       " pixels in between, falling " + std::to_string(falling) + ")");
        }
        // The camera.json numbers carry a world point onto its marker block
        for (const auto& p : c["points"]) {
            const double x = p["world"][0].get<double>(), y = p["world"][1].get<double>(),
                         z = p["world"][2].get<double>();
            double uv[2];
            for (std::size_t r = 0; r < 2; ++r) {
                const auto& m = cam["toMap"][r];
                uv[r] = m[0].get<double>() * x + m[1].get<double>() * y + m[2].get<double>() * z +
                        m[3].get<double>();
            }
            Expect(std::fabs(uv[0] - p["uv"][0].get<double>()) < 0.2 &&
                       std::fabs(uv[1] - p["uv"][1].get<double>()) < 0.2,
                   what + ": a world point lands at " + std::to_string(uv[0]) + "," + std::to_string(uv[1]) +
                       ", want " + p["uv"].dump());
            if (img) {
                CheckPixels(*img, Json::array({Json::array({static_cast<int>(std::floor(uv[0])),
                                                           static_cast<int>(std::floor(uv[1])), p["rgba"]})}),
                            what + " (point through toMap)");
            }
        }
    }
}

void CheckRacers(const fs::path& out, const Json& exp) {
    const Json doc = ReadJsonFile(out / "racers.json");
    if (!doc.is_object() || doc.value("v", 0) != 1 || !doc["drivers"].is_object()) {
        Fail("racers.json: missing");
        return;
    }
    std::vector<std::string> keys, want;
    for (const auto& [k, v] : doc["drivers"].items()) {
        keys.push_back(k);
    }
    for (const auto& d : exp) {
        want.push_back(d["key"].get<std::string>());
    }
    Expect(keys == want, "racers.json: the drivers or their order differ");
    for (const auto& d : exp) {
        const auto key = d["key"].get<std::string>();
        if (!doc["drivers"].contains(key)) {
            continue;
        }
        const auto& got = doc["drivers"][key];
        Expect(got.value("name", "") == d["name"].get<std::string>(), "driver " + key + ": name");
        std::vector<std::string> variants, want_variants;
        for (const auto& [v, f] : got["icons"].items()) {
            variants.push_back(v);
        }
        for (const auto& [v, f] : d["icons"].items()) {
            want_variants.push_back(v);
        }
        Expect(variants == want_variants, "driver " + key + ": icon variants");
        for (const auto& [v, icon] : d["icons"].items()) {
            Expect(got["icons"].value(v, "") == icon["file"].get<std::string>(), "driver " + key + ": icon path " + v);
            CheckPicture(out, icon["file"].get<std::string>(), icon["w"].get<int>(), icon["h"].get<int>(),
                         icon["pixels"], "driver " + key);
        }
    }
}

void CheckItems(const fs::path& out, const Json& exp) {
    const Json doc = ReadJsonFile(out / "items.json");
    if (!doc.is_object() || doc.value("v", 0) != 1 || !doc["items"].is_object()) {
        Fail("items.json: missing");
        return;
    }
    std::vector<std::string> keys, want;
    for (const auto& [k, v] : doc["items"].items()) {
        keys.push_back(k);
    }
    for (const auto& i : exp) {
        want.push_back(i["key"].get<std::string>());
    }
    Expect(keys == want, "items.json: the items or their order differ");
    for (const auto& i : exp) {
        const auto key = i["key"].get<std::string>();
        if (doc["items"].contains(key)) {
            Expect(doc["items"][key].value("icon", "") == i["file"].get<std::string>(), "item " + key + ": icon path");
            Expect(!doc["items"][key].contains("name"), "item " + key + ": has a name");
        }
        CheckPicture(out, i["file"].get<std::string>(), i["w"].get<int>(), i["h"].get<int>(), i["pixels"], "item " + key);
    }
}

void CheckCups(const fs::path& out, const Json& exp) {
    const Json doc = ReadJsonFile(out / "cups.json");
    if (!doc.is_object() || doc.value("v", 0) != 1 || !doc["cups"].is_object()) {
        Fail("cups.json: missing");
        return;
    }
    std::vector<std::string> keys, want;
    for (const auto& [k, v] : doc["cups"].items()) {
        keys.push_back(k);
    }
    for (const auto& c : exp) {
        want.push_back(c["key"].get<std::string>());
    }
    Expect(keys == want, "cups.json: the cups or their order differ");
    for (const auto& c : exp) {
        const auto key = c["key"].get<std::string>();
        if (doc["cups"].contains(key)) {
            const auto& got = doc["cups"][key];
            Expect(got.value("name", "") == c["name"].get<std::string>(), "cup " + key + ": name");
            Expect(got.value("order", -1) == c["order"].get<int>(), "cup " + key + ": order");
            Expect(got.value("icon", "") == c["file"].get<std::string>(), "cup " + key + ": icon path");
        }
        CheckPicture(out, c["file"].get<std::string>(), c["w"].get<int>(), c["h"].get<int>(), c["pixels"], "cup " + key);
    }
}

void CheckTheme(const fs::path& out, const Json& exp) {
    const Json doc = ReadJsonFile(out / "theme" / "theme.json");
    if (!doc.is_object() || doc.value("v", 0) != 1) {
        Fail("theme.json: missing");
        return;
    }
    Expect(Plain(doc["colors"]) == Plain(exp["colors"]), "theme.json: colors are " + doc["colors"].dump() + ", want " + exp["colors"].dump());
    Expect(doc["problems"].is_array() && doc["problems"].empty(), "theme.json: problems " + doc["problems"].dump());
    Expect(doc["images"].is_object() && doc["images"].value("coin", "") == exp["coin"]["file"].get<std::string>(),
           "theme.json: coin path");
    CheckPicture(out, exp["coin"]["file"].get<std::string>(), exp["coin"]["w"].get<int>(), exp["coin"]["h"].get<int>(),
                 exp["coin"]["pixels"], "coin");
    for (const auto& [name, font] : exp["fonts"].items()) {
        Expect(doc["fonts"].value(name, "") == font["file"].get<std::string>(), "theme.json: font " + name + " path");
        CheckFont(out, name, font);
    }
}

void CheckOutput(const fs::path& out, const Json& exp) {
    // every file the build left, and nothing else
    std::set<std::string> have, want;
    std::error_code ec;
    for (fs::recursive_directory_iterator it{out, ec}, end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            const auto rel = fs::relative(it->path(), out).generic_string();
            if (rel != "assets.json" && rel != "assets-progress.json") {
                have.insert(rel);
            }
        }
    }
    for (const auto& f : exp["files"]) {
        want.insert(f.get<std::string>());
    }
    for (const auto& f : have) {
        Expect(want.contains(f), "unexpected output file " + f);
    }
    for (const auto& f : want) {
        Expect(have.contains(f), "missing output file " + f);
    }
    // the manifest's results
    const Json manifest = ReadJsonFile(out / "assets.json");
    for (const auto& [part, result] : exp["results"].items()) {
        const Json got = manifest.is_object() ? manifest["parts"].value(part, Json::object()).value("result", Json{}) : Json{};
        Expect(Plain(got) == Plain(result), "assets.json: " + part + " result is " + got.dump() + ", want " + result.dump());
        const Json problems = manifest.is_object() ? manifest["parts"].value(part, Json::object()).value("problems", Json::array()) : Json::array();
        Expect(problems.empty(), "assets.json: " + part + " problems " + problems.dump());
    }
    CheckCourses(out, exp["courses"]);
    CheckRacers(out, exp["racers"]);
    CheckItems(out, exp["items"]);
    CheckCups(out, exp["cups"]);
    CheckTheme(out, exp["theme"]);
}

} // Anonymous namespace

int RunMk8dxCheck(const std::vector<std::string>& args) {
    std::string romfs, expect, out_dir;
    bool keep = false;
    std::string jobs;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--romfs" && i + 1 < args.size()) {
            romfs = args[++i];
        } else if (args[i] == "--expect" && i + 1 < args.size()) {
            expect = args[++i];
        } else if (args[i] == "--out" && i + 1 < args.size()) {
            out_dir = args[++i];
        } else if (args[i] == "--jobs" && i + 1 < args.size()) {
            jobs = args[++i];
        } else if (args[i] == "--keep") {
            keep = true;
        } else {
            std::fprintf(stderr, "usage: mk8dx [--keep] [--jobs N] | mk8dx --romfs <dir> --expect <file> [--out <dir>]\n");
            return 2;
        }
    }
    std::error_code ec;
    const bool generate = romfs.empty();
    const fs::path work = fs::temp_directory_path() / ("ca-mk8dx-" + std::to_string(getpid()));
    if (generate) {
        fs::create_directories(work, ec);
        romfs = (work / "romfs").string();
        expect = (work / "expected.json").string();
        const std::string cmd = std::string{"python3 \""} + CA_TESTS_DIR + "/synthetic_mk8dx.py\" --out \"" + romfs +
                                "\" --expect \"" + expect + "\"";
        if (std::system(cmd.c_str()) != 0) {
            std::fprintf(stderr, "the generator failed: %s\n", cmd.c_str());
            return 2;
        }
    }
    if (out_dir.empty()) {
        out_dir = (work / "out").string();
    }
    fs::remove_all(out_dir, ec);

    std::ifstream in{expect};
    if (!in) {
        std::fprintf(stderr, "cannot read %s\n", expect.c_str());
        return 2;
    }
    const Json exp = Json::parse(in, nullptr, false);
    if (!exp.is_object()) {
        std::fprintf(stderr, "%s is not JSON\n", expect.c_str());
        return 2;
    }

    DirectorySource source{romfs};
    const Profile* profile = ProfileForRomFS(source);
    Expect(profile != nullptr && profile->schema == "mk8dx/1", "the RomFS is not found to be mk8dx/1 by its marker file");
    if (profile == nullptr) {
        return 1;
    }
    GameIdentity game;
    game.title_id = profile->title_id;
    game.build = "synthetic";
    game.version = "";
    game.origin = romfs;
    std::vector<std::string> cli_args{"--out", out_dir};
    if (!jobs.empty()) {
        cli_args.insert(cli_args.end(), {"--jobs", jobs});
    }
    std::string error;
    const auto parsed = ParseCliArgs(cli_args, error);
    if (!parsed) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    const int code = RunCli(*profile, source, game, *parsed);
    Expect(code == 0, "the build failed (exit code " + std::to_string(code) + ")");
    if (code == 0) {
        CheckOutput(out_dir, exp);
    }
    if (generate && !keep) {
        fs::remove_all(work, ec);
    } else if (generate) {
        std::printf("kept %s\n", work.string().c_str());
    }
    std::printf("mk8dx: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
