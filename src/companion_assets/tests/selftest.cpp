// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Unit checks of the readers and helpers on made-up data. The whole builder is checked against
// the Python builder with make_synthetic_romfs.py + `companion_assets_tool compare`.

#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <cstdio>
#include <cstring>
#include <string>

#include <zlib.h>

#include <zstd.h>

#include "companion_assets/astc.h"
#include "companion_assets/bntx.h"
#include "companion_assets/compact.h"
#include "companion_assets/botw/botw.h"
#include "companion_assets/formats.h"
#include "companion_assets/image.h"
#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pyvalue.h"
#include "companion_assets/trace.h"
#include "companion_assets/zstd.h"

int RunSelfTest();

namespace {

using namespace CompanionAssets;

int failures = 0;

void Expect(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

void ExpectEq(const std::string& got, const std::string& want, const std::string& what) {
    Expect(got == want, what + ": got " + got + ", want " + want);
}

void TestYaz0() {
    // "ab" then a back-reference of 6 bytes at distance 2: "abababab"
    std::vector<u8> s{'Y', 'a', 'z', '0', 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0};
    s.push_back(0xC0);  // literal, literal, back-reference
    s.push_back('a');
    s.push_back('b');
    s.push_back(0x40);  // n = 4 + 2 = 6
    s.push_back(0x01);  // dist = 1 + 1 = 2
    const auto out = Yaz0Decompress(s);
    ExpectEq(std::string(out.begin(), out.end()), "abababab", "yaz0 back-reference");
}

void TestJson() {
    ExpectEq(PyFloatRepr(1000.0), "1000.0", "repr 1000.0");
    ExpectEq(PyFloatRepr(-5997.6), "-5997.6", "repr -5997.6");
    ExpectEq(PyFloatRepr(0.1 + 0.2), "0.30000000000000004", "repr 0.1+0.2");
    ExpectEq(PyFloatRepr(1e16), "1e+16", "repr 1e16");
    ExpectEq(PyFloatRepr(1e15), "1000000000000000.0", "repr 1e15");
    ExpectEq(PyFloatRepr(0.0001), "0.0001", "repr 0.0001");
    ExpectEq(PyFloatRepr(0.00001), "1e-05", "repr 1e-05");
    ExpectEq(PyFloatRepr(-0.0), "-0.0", "repr -0.0");
    ExpectEq(PyFloatRepr(1.5e-7), "1.5e-07", "repr 1.5e-07");
    ExpectEq(PyFloatRepr(PyRound(2.675, 2)), "2.67", "round 2.675");
    ExpectEq(PyFloatRepr(PyRound(0.25, 1)), "0.2", "round 0.25 (half even)");
    ExpectEq(PyFloatRepr(PyRound(-5997.65, 1)), "-5997.6", "round -5997.65");
    ExpectEq(PyFloatRepr(PyRound(-0.04, 1)), "-0.0", "round -0.04");
    ExpectEq(PyFloatRepr(PyRound(-6000 + 17 * (1000.0 / 420), 1)), "-5959.5", "round outline x");
    const Json doc{{"version", 1},
                   {"bounds", Json::array({-6000, 5000.0})},
                   {"grid", Json{{"columns", "ZA"}, {"empty", Json::object()}}},
                   {"list", Json::array()},
                   {"text", "a\"\\\n\x01\xc3\xa9\xf0\x9f\x98\x80\x7f"}};
    ExpectEq(PyJsonDump(doc, JsonStyle::Indent1, true),
             "{\n \"version\": 1,\n \"bounds\": [\n  -6000,\n  5000.0\n ],\n \"grid\": {\n  "
             "\"columns\": \"ZA\",\n  \"empty\": {}\n },\n \"list\": [],\n \"text\": "
             "\"a\\\"\\\\\\n\\u0001\\u00e9\\ud83d\\ude00\\u007f\"\n}",
             "indent=1, ensure_ascii");
    ExpectEq(PyJsonDump(doc, JsonStyle::Compact, false),
             "{\"version\":1,\"bounds\":[-6000,5000.0],\"grid\":{\"columns\":\"ZA\",\"empty\":{}},"
             "\"list\":[],\"text\":\"a\\\"\\\\\\n\\u0001\xc3\xa9\xf0\x9f\x98\x80\x7f\"}",
             "compact, no ensure_ascii");
}

void TestHalf() {
    Image img(2, 2);
    const std::array<u8, 16> px{10, 0, 255, 1, 11, 0, 254, 2, 13, 255, 0, 3, 20, 254, 1, 4};
    std::memcpy(img.data.data(), px.data(), px.size());
    const Image h = Half(img);
    // per byte: floor((a+b)/2) per row, then ceil of the two
    // R: floor(21/2)=10, floor(33/2)=16 -> ceil(26/2)=13
    Expect(h.w == 1 && h.h == 1 && h.data[0] == 13, "half R");
    // G: 0, floor(509/2)=254 -> ceil(254/2) = 127
    Expect(h.data[1] == 127, "half G");
    // B: floor(509/2)=254, 0 -> 127
    Expect(h.data[2] == 127, "half B");
    // A: floor(3/2)=1, floor(7/2)=3 -> 2
    Expect(h.data[3] == 2, "half A");
}

std::vector<u8> Swizzle(int wu, int hu, int bpu, int bh, const std::vector<u8>& lin) {
    const std::size_t pitch = static_cast<std::size_t>(wu) * bpu;
    const std::size_t gobs_x = (pitch + 63) / 64;
    const std::size_t gob_rows = 8 * static_cast<std::size_t>(bh);
    const std::size_t total = ((hu + gob_rows - 1) / gob_rows) * 512 * bh * gobs_x;
    std::vector<u8> out(total);
    for (std::size_t y = 0; y < static_cast<std::size_t>(hu); ++y) {
        const std::size_t row_base = (y / gob_rows) * 512 * bh * gobs_x + ((y % gob_rows) / 8) * 512;
        for (std::size_t xb = 0; xb < pitch; ++xb) {
            const std::size_t r = y % 8;
            const std::size_t piece = ((xb % 64) / 32) * 256 + (r / 2) * 64 + ((xb % 32) / 16) * 32 + (r % 2) * 16;
            out[row_base + (xb / 64) * 512 * bh + piece + xb % 16] = lin[y * pitch + xb];
        }
    }
    return out;
}

void TestDeswizzle() {
    for (const int bh : {1, 2, 4, 16}) {
        const int wu = 37, hu = 29, bpu = 8;
        std::vector<u8> lin(static_cast<std::size_t>(wu) * hu * bpu);
        for (std::size_t i = 0; i < lin.size(); ++i) {
            lin[i] = static_cast<u8>(i * 7 + i / 13);
        }
        const auto sw = Swizzle(wu, hu, bpu, bh, lin);
        const auto back = Bntx::Deswizzle(wu, hu, bpu, bh, sw.data(), sw.size());
        Expect(back == lin, "deswizzle inverse, block height " + std::to_string(bh));
    }
}

void TestBc1() {
    // c0 = pure red (0xF800), c1 = pure blue (0x001F), c0 > c1: four colors
    Bntx::LinearMip m;
    m.fmt = 0x1A01;
    m.comp_sel = 0x05040302;
    m.w = m.h = 4;
    m.uw = m.uh = 1;
    m.bpu = 8;
    m.block = true;
    m.lin = {0x00, 0xF8, 0x1F, 0x00, 0b11100100, 0, 0, 0};
    const Image img = Bntx::Decode(m);
    const auto px = [&](int x) { return std::array<int, 4>{img.data[4 * x], img.data[4 * x + 1], img.data[4 * x + 2], img.data[4 * x + 3]}; };
    Expect(px(0) == std::array<int, 4>{255, 0, 0, 255}, "bc1 color 0");
    Expect(px(1) == std::array<int, 4>{0, 0, 255, 255}, "bc1 color 1");
    Expect(px(2) == std::array<int, 4>{170, 0, 85, 255}, "bc1 color 2 = (2*c0+c1)/3");
    Expect(px(3) == std::array<int, 4>{85, 0, 170, 255}, "bc1 color 3");
    // c0 <= c1: three colors and transparent black
    m.lin = {0x1F, 0x00, 0x00, 0xF8, 0b11100100, 0, 0, 0};
    const Image img3 = Bntx::Decode(m);
    Expect(img3.data[8] == 127 && img3.data[10] == 127 && img3.data[11] == 255, "bc1 3-color mid");
    Expect(img3.data[12] == 0 && img3.data[15] == 0, "bc1 transparent");
}

void TestTrace() {
    // A 2x2 square in a 4x4 raster: one ring, with a point per row on the vertical sides, area 4 (inside on the right)
    std::vector<u8> r(16, 0);
    r[5] = r[6] = r[9] = r[10] = 1;
    const auto rings = Trace::Rings(r, 4, 4);
    Expect(rings.size() == 1 && rings[0].size() == 6, "trace one square ring (a corner per row on the sides)");
    if (!rings.empty()) {
        Expect(std::abs(Trace::Area(rings[0])) == 4.0, "trace area 4");
    }
}

void TestPng() {
    Image img(3, 2);
    for (std::size_t i = 0; i < img.data.size(); ++i) {
        img.data[i] = static_cast<u8>(i * 37);
    }
    const auto back = DecodePng(EncodePng(img, 6));
    Expect(back && back->data == img.data, "png roundtrip RGBA");
    for (std::size_t i = 3; i < img.data.size(); i += 4) {
        img.data[i] = 255;
    }
    const auto back2 = DecodePng(EncodePng(img, 1));
    Expect(back2 && back2->data == img.data, "png roundtrip RGB");
}

class EmptySource final : public Source {
public:
    std::optional<std::vector<u8>> Read(std::string_view) override {
        return std::nullopt;
    }
    std::vector<std::string> List(std::string_view) override {
        return {};
    }
    bool Exists(std::string_view) override {
        return false;
    }
};

// The resume state of a stopped build (units done) is read back. A loop over items() of a
// temporary crashed here on GCC builds (Thor, 1b70c36cca); run this under ASan as well.
void TestResumeState() {
    EmptySource source;
    GameFiles files{source, {}};
    BuildOptions options;
    std::atomic<bool> cancel{false};
    Context ctx{files, options, cancel};
    ctx.UpdateState([](Json& state) {
        state["tiles"] = Json{{"units", Json{{"0", 5}, {"7", 11}, {"223", 2}}}, {"low", 85}};
    });
    CellCache cache{files, 4};
    PyramidSpec spec;
    spec.folder = spec.state_key = spec.label = "tiles";
    spec.grid = Botw::Grid();
    spec.source.path = [](int c, int r) { return Botw::CellPath("MapTex_", c, r, ""); };
    spec.source.cell_px = 3000;
    spec.level = spec.write_max = 7;
    Pyramid pyramid{spec, cache};
    pyramid.LoadState(ctx);
    Expect(pyramid.Tiles() == 5 + 11 + 2 + 85, "resume state: tiles of the units done + low");
    Expect(!pyramid.Done(), "resume state: not done with 3 of 224 units");
}

void TestPyValue() {
    ExpectEq(PyStrip("\xe3\x80\x80 a b\t\n"), "a b", "strip ideographic space");
    ExpectEq(PyStrip(" \xc2\xa0"), "", "strip all");
    ExpectEq(PyLower("\xc3\x89" "clair ABC"), "\xc3\xa9" "clair abc", "lower E acute");
    ExpectEq(PyLower("\xc4\xb0"), "i\xcc\x87", "lower dotted I");
    ExpectEq(PyLower("\xce\xa9\xd0\x94"), "\xcf\x89\xd0\xb4", "lower omega, de");
    ExpectEq(PyJsonDump(Json{{"a", Json::array({1, 2})}, {"b", Json::object()}}, JsonStyle::Indent0,
                        true),
             "{\n\"a\": [\n1,\n2\n],\n\"b\": {}\n}", "indent 0");
    Expect(Crc32("CanStack") == 0x9b44906f, "crc32 CanStack");
    Expect(PyEqualsInt(Json(2.0), 2) && PyEqualsInt(Json(true), 1) && !PyEqualsInt(Json("2"), 2),
           "python ==");
}


// (block width, height, sRGB, the block, its pixels): reference blocks made by encoding made-up
// gradients and noise with the Arm astc-encoder, the pixels that encoder's own decode of them
// (the Python builder's tests/test_newer_formats.py)
struct AstcCase {
    int bw, bh;
    bool srgb;
    const char* block;
    const char* pixels;
};
constexpr AstcCase AstcCases[] = {
    {4, 4, false, "fcfdffffffffffffd6d65f5fd9d9dcdc",
     "d65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dcd65fd9dc"},
    {4, 4, false, "4284e799f1b011928db3c78a3d931ddf",
     "ef676ebeef679ebee46c6e10ef676ebee86a6e49e46c9e10e46c9e10ef676ebee86a0b49e86a3b49ef670bbeec699e85e86a9e49e46c9e10e86a0b49ef676ebe"},
    {4, 4, false, "5204ddd65062842e85fe3585ddc03507",
     "7c3010ff8228afff8828afff9326e4ff7c2d45ff8828afff8d28afff933010ff7c2b7aff8228afff8d28afff9326e4ff7c2d45ff822d45ff8d2d45ff933010ff"},
    {4, 4, false, "4344235cc21dd507e3a2660532dca8db",
     "0e0ec7c50e0ec798040446110e0ec7c51111ee110e0ec73a02021f111111ee981111eec5040446ee070770670b0b9d671111ee11070770c50b0b9d6704044667"},
    {4, 4, false, "530277170178e537460d302f5c5c7273",
     "e60c6cffeb0ab2ffe90b9affea0aa2ffe00f17ffee08e8ffe70b83ffef08f0ffe50d5cffde1000ffe50d5cffe10e26ffe20e2effeb0ab2ffef08f7ffea0aa2ff"},
    {4, 4, false, "52020542494a164993d387172608f2d8",
     "0a4b88ff084826ff0a4b88ff094948ff08481cff084812ff0d4eeaff084812ff0c4dbeff0b4cb4ff0a4a6aff0b4c9cff08481cff09493eff0a4b74ff0c4dd6ff"},
    {4, 4, false, "4302972420129e64dd02fb8566d28b05",
     "2c0424ff260cb6ff2a0758ff270a9cff240fedff290761ff280985ff2c0424ff260dbfff270a92ff250ed9ff2b042aff250dd0ff250dd0ff250ed9ff240fedff"},
    {4, 4, false, "53e88d2120223e004214704fe6810420",
     "070971ff110022ff110022ff110022ff0c0448ff0c0448ff110022ff07119bff0011aaff070971ff0e0235ff0e1132ff0011ffff040c84ff091175ff111111ff"},
    {4, 4, false, "52c81030a511cc4e2808a111f67472d0",
     "440ea5ff480a41ff4a0810ff4a08deff4a0cb3ff4a0810ff480a41ff4a0cb3ff480a41ff480a41ff4a0cb3ff4a0cb3ff4210d6ff4210d6ff4a1831ff4a145cff"},
    {4, 4, false, "43c841d0194478a963b01183c141e501",
     "580079ff6e0b0bff6c0b22ff630b86ff6a0b3bff670b56ff6c0b22ff6e0b0bff6008a5ff6a11d4ff6e0b0bff6a0b3bff630b86ff6e0b0bff6c0b22ff6e16e9ff"},
    {4, 4, false, "42f0363093c4c3114495002a220bc6f2",
     "ba0074ffd100e8ff450017ff73005bffba0074ff450017ffa300a4ff73005bff2e1745ff450017ff73005bffd117a3ff450017ffd11745ffd11717ff5c0f54ff"},
    {4, 4, false, "521000f4f4a986acd068d4d8ae1afa7f",
     "2518251ca61ba647ab1cab1ca61ba647543854e3ab1cab1c9c199c9c971897c7483048b1ca31319cbd2e2ecebd2e2ece3c283c80e3383838e3383838d734346a"},
    {4, 4, false, "51b0441064c47244646c66465e22ed43",
     "222299ff332233ff332233ff222266ff112a80ff333391ff333391ff3333ffff112a80ff333391ff333322ff333391ff003366ff3333ffff333322ff222299ff"},
    {4, 4, false, "517805839f2c3a3582bd96102afc1626",
     "8a1831ffc52346ff8a1831ff1d0c2dff7445ffff1f1244ff7445ffff1f1244ff2e2e74ffa345ffff602896ff2e2e74ffff2e5cffa345ffffba2e17ff2e2e74ff"},
    {5, 5, false, "e1782e49e8569a8f8954a133c52cb432",
     "18083aff18083aff5c17e8ffff17a3ffba1745ff18083affe817baffba1745ffff17a3ff18083aff4517a3ff5c17e8ffba1745ffff17a3ff930e76ff18083affba1745ffba1745ffff17a3ff930e76ff4517a3ff5c17e8ffba1745ff5b083affe817baff"},
    {6, 6, true, "18010911a1c6d855e7357ddacc587a5a",
     "0d0d72ff0d0da5ff0d0d72ff0d0dd7ff0d0da5ff0d0d40ff0d0d40ff0d0d40ff0d0da5ff0d0d0dff0d0da5ff0d0d0dff0d0da5ff0d0d72ff0d0d40ff0d0da5ff0d0d40ff0d0d72ff0d0d40ff0d0dd7ff0d0dd7ff0d0d72ff0d0d72ff0d0dd7ff0d0d40ff0d0d0dff0d0dd7ff0d0d72ff0d0dd7ff0d0d72ff0d0d0dff0d0d40ff0d0dd7ff0d0d0dff0d0da5ff0d0d0dff"},
    {6, 6, true, "14e98415da0e0036811a58dacb7ade73",
     "00009933000099330000993300009933000080990033cccc0000809900009933000066ff00009933000099330033cccc000066ff0000993300009933000066ff000080990033cccc000099330000809900009933000080990000993300009933000066ff000099330000993300008099000066ff000066ff000a28660033cccc001f7a990033cccc000a2866001f7a99"},
    {8, 8, false, "3405011015df72cb3b079a5e7cebe412",
     "00001cff0018b2ff000851ff000f7cff000f7cff000331ff000c67ff00001cff001cc7ff000f7cff000436ff00074cff000e71ff001187ff001cc7ff001cc7ff000e71ff001abdff00128cff000641ff000c67ff001cc7ff001cc7ff001cc7ff001cc7ff000f7cff000436ff000f7cff0015a2ff001187ff001abdff000e71ff001cc7ff000331ff00001cff00001cff00001cff000331ff000f7cff001cc7ff00001cff0018b2ff00128cff0015a2ff001cc7ff00159cff000126ff000e71ff001cc7ff001cc7ff00128cff0015a2ff001cc7ff001cc7ff001cc7ff001cc7ff00001cff0018b2ff00128cff0015a2ff0015a2ff001187ff0018b2ff00001cff"},
    {8, 8, false, "44ad9261536e4b15f96e2e45d11d8104",
     "cc3333ffcc3333ffcc3333ffcc3333ffcc3333ffcc33ccffcc3333ffcc3333ffcc33ccffcc3333ffcc3333ffcc3333ffcc3333ffcc3333ffcc3333ffcc33ccffcc3333ffcc3333ffcc3333ffcc33ccffcc33ccffcc33ccffcc3333ffcc33ccffcc33ccffcc33ccffcc3333ffcc33ccffcc3333ffcc3333ffcc3333ffcc3399ffcc3333ffcc33ccffcc3333ffcc3333ffcc3333ffcc33ccffcc3333ffcc3399ffcc3333ffcc3333ffcc33ccffcc3333ffcc3399ffcc3399ffcc3399ffcc3333ffcc3333ffcc33ccffcc33ccffcc3333ffcc3399ffcc3399ffcc3399ffcc3333ffcc33ccffcc3399ffcc3399ffcc3399ffcc3399ffcc3333ffcc3333ffcc3399ff"},
    {10, 6, false, "b4c1886a8a30b5a0f88000f58104a055",
     "1717e8ff1717e8ff080853ff0f0f9eff0f0f9eff0f0f9eff0f0f9eff080853ff080853ff080853ff080853ff080853ff080853ff0f0f9eff080853ff0f0f9eff080853ff080853ff080853ff0f0f9eff1717e8ff080853ff1717e8ff0f0f9eff0f0f9eff080853ff080853ff080853ff080853ff080853ff0f0f9eff080853ff080853ff080853ff080853ff080853ff080853ff1717e8ff1717e8ff1717e8ff0f0f9eff0f0f9eff080853ff080853ff080853ff0f0f9eff1717e8ff1717e8ff0f0f9eff0f0f9eff080853ff1717e8ff1717e8ff080853ff080853ff0f0f9eff080853ff0f0f9eff1717e8ff080853ff"},
    {10, 6, false, "a4e9bba14de63649a14ae271e56ec354",
     "b6246dffb624dbffb6246dffb624dbffb6246dffb624dbffb6246dffb6246dffb624dbffb624dbffb6246dffb6246dffb6246dffb6246dffb624dbffb624dbffb6246dffb624dbffb624dbffb6246dffb624dbffb624dbffb624dbffb6246dffb624dbffb624dbffb624dbffb6246dffb6246dffb624dbffb62424ffb624b6ffb62424ffb624b6ffb624b6ffb624b6ffb6246dffb62424ffb62424ffb624b6ffb624b6ffb624b6ffb624b6ffb62424ffb62424ffb62424ffb624dbffb62424ffb62424ffb624b6ffb62424ffb62424ffb624b6ffb62424ffb624b6ffb62424ffb624dbffb6246dffb624b6ffb62424ff"},
    {5, 5, false, "e1020911c162226c25038903863a129c",
     "0d0d94ff0d0ddbff0d0d1bff0d0d32ff0d0df2ff0d0d61ff0d0dc3ff0d0df2ff0d0d4aff0d0df2ff0d0d1bff0d0d61ff0d0df2ff0d0df2ff0d0df2ff0d0d1bff0d0ddbff0d0d32ff0d0d61ff0d0d79ff0d0d61ff0d0d1bff0d0df2ff0d0d32ff0d0d61ff"},
    {5, 5, false, "f2e845f0f7e43a4f34a17d2bd675a8ea",
     "e38eb8ffe38e8effe38ee3ffff8e63ffff8e31ffe38e63ffe38e38ffe38eb8ffff8e31ffff8e95ffe38ee3ffe38e8effe38e8effff8e00ffff8ec7ffe38e8effe38eb8ffe38e8effff8e31ffff8e31ffe38ee3ffe38e8effff8e00ffff8e63ffff8ec7ff"},
};

std::vector<u8> FromHex(std::string_view hex) {
    std::vector<u8> out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<u8>(std::stoi(std::string{hex.substr(i, 2)}, nullptr, 16)));
    }
    return out;
}

void TestAstc() {
    for (const auto& c : AstcCases) {
        const auto block = FromHex(c.block);
        std::vector<u8> px(static_cast<std::size_t>(c.bw * c.bh * 4));
        Astc::DecodeBlock(block.data(), c.bw, c.bh, c.srgb, px.data());
        Expect(px == FromHex(c.pixels), std::to_string(c.bw) + "x" + std::to_string(c.bh) +
                                            " ASTC block " + c.block);
    }
    // A void extent (extent all ones) of a color, and the errors: a reserved block mode, a float
    // void extent
    std::array<u8, 16> v{};
    const u64 lo = 0x1FC | (3 << 10) | (((u64{1} << 52) - 1) << 12);
    const u64 hi = 0x1234 | (u64{0x5678} << 16) | (u64{0x9ABC} << 32) | (u64{0xFFFF} << 48);
    std::memcpy(v.data(), &lo, 8);
    std::memcpy(v.data() + 8, &hi, 8);
    std::vector<u8> px(5 * 4 * 4);
    Astc::DecodeBlock(v.data(), 5, 4, false, px.data());
    Expect(px[0] == 0x12 && px[1] == 0x56 && px[2] == 0x9A && px[3] == 0xFF && px[76] == 0x12,
           "ASTC void extent");
    std::array<u8, 16> zero{};
    Astc::DecodeBlock(zero.data(), 4, 4, false, px.data());
    Expect(px[0] == 255 && px[1] == 0 && px[2] == 255 && px[3] == 255, "ASTC reserved mode");
    v[1] |= 2; // bit 9: a float (HDR) void extent
    Astc::DecodeBlock(v.data(), 4, 4, false, px.data());
    Expect(px[0] == 255 && px[1] == 0 && px[2] == 255, "ASTC float void extent");
    Expect(Astc::IseBits(5, 3) == 8 && Astc::IseBits(3, 5) == 7 && Astc::IseBits(16, 8) == 48 &&
               Astc::IseBits(12, 6) == 32,
           "ASTC ise bit counts");
}

void TestZstd() {
    const std::string text = "made-up words, made-up words, made-up words and more words";
    const std::string dict = "made-up words and more ";
    std::vector<u8> buf(ZSTD_compressBound(text.size()));
    ZSTD_CCtx* cctx = ZSTD_createCCtx();
    const auto n = ZSTD_compress_usingDict(cctx, buf.data(), buf.size(), text.data(), text.size(),
                                           dict.data(), dict.size(), 3);
    ZSTD_freeCCtx(cctx);
    buf.resize(n);
    const auto dspan = std::span<const u8>{reinterpret_cast<const u8*>(dict.data()), dict.size()};
    const auto out = Zstd::Decompress(buf, dspan);
    ExpectEq(std::string(out.begin(), out.end()), text, "zstd with a raw dictionary");
    auto two = buf;
    two.insert(two.end(), buf.begin(), buf.end());
    Expect(Zstd::Decompress(two, dspan).size() == 2 * text.size(), "zstd: two frames");
    bool threw = false;
    try {
        std::vector<u8> cut(buf.begin(), buf.end() - 3);
        Zstd::Decompress(cut, dspan);
    } catch (const FormatError& e) {
        threw = std::string{e.what()} == "zstd: truncated data";
    }
    Expect(threw, "zstd: truncated data");
    ExpectEq(std::string{Zstd::ZsDic::DictFor("Banc/X.bcett.byml.zs")}, "bcett.byml.zsdic", "dict for bcett");
    ExpectEq(std::string{Zstd::ZsDic::DictFor("Pack/Actor/A.pack.zs")}, "pack.zsdic", "dict for pack");
    ExpectEq(std::string{Zstd::ZsDic::DictFor("Mals/USen.Product.142.sarc.zs")}, "zs.zsdic", "dict for zs");
}

// Compaction keeps the pixels, marks the file, and leaves files it does not know alone.
void TestRecompress() {
    for (const bool alpha : {false, true}) {
        Image img(256, 256);
        for (int y = 0; y < 256; ++y) {
            for (int x = 0; x < 256; ++x) {
                u8* p = img.Row(y) + 4 * x;
                p[0] = static_cast<u8>(x);
                p[1] = static_cast<u8>((x * y) >> 6);
                p[2] = static_cast<u8>(y ^ (x >> 3));
                p[3] = alpha ? static_cast<u8>(255 - (x & 0x3F)) : 255;
            }
        }
        const auto png = EncodePng(img, 1);
        const auto r = RecompressPng(png, 9);
        Expect(r.status == RecompressStatus::Smaller, "recompress: smaller than level 1");
        const auto back = DecodePng(r.bytes);
        Expect(back && back->data == img.data, "recompress: same pixels");
        Expect(IsCompactedPng(r.bytes), "recompress: marked");
        Expect(PngSize(r.bytes) && PngSize(r.bytes)->first == 256, "recompress: header still read");
        Expect(RecompressPng(r.bytes, 9).status == RecompressStatus::Marked,
               "recompress: a marked file is skipped");
        // An unknown chunk (here a gAMA after IHDR): left alone
        std::vector<u8> other(png.begin(), png.begin() + 33);
        std::array<u8, 16> gama{0, 0, 0, 4, 'g', 'A', 'M', 'A', 0, 0, 0xB1, 0x8F, 0, 0, 0, 0};
        const u32 crc = static_cast<u32>(crc32(0L, gama.data() + 4, 8));
        for (int i = 0; i < 4; ++i) {
            gama[12 + i] = static_cast<u8>(crc >> (24 - 8 * i));
        }
        other.insert(other.end(), gama.begin(), gama.end());
        other.insert(other.end(), png.begin() + 33, png.end());
        Expect(RecompressPng(other, 9).status == RecompressStatus::Unsupported,
               "recompress: a PNG with other chunks is left alone");
    }
}

// The course camera record (45 bytes, 46 in one course) and its projection, with the camera values
// and affine matrices of three courses: a straight-down view turned by its up vector, an oblique
// view (a world height shifts the picture), and an up vector of -y.
std::vector<u8> CameraRecord(const std::array<float, 11>& v, bool carriage_return = false) {
    std::vector<u8> rec(44);
    std::memcpy(rec.data(), v.data(), 44);
    if (carriage_return) {
        rec.push_back(0x0D);
    }
    rec.push_back(0x0A);
    return rec;
}

void TestMk8dxCamera() {
    using namespace Mk8dx;
    struct Vector {
        const char* name;
        int tex;
        std::array<float, 11> record;
        ToMap want;
    };
    const Vector vectors[] = {
        {"Cnsw_11", 512, {32, 1000, -1890, 32, 0, -1890, -1, 0, 0, 7638.4f, 7638.4f},
         {{{0, 0, -0.06703, 129.313781}, {0.06703, 0, 0, 253.855048}}}},
        {"Gu_MarioCircuit", 480,
         {-10040.9287f, 13967.1299f, -7304.6831f, -438.306f, 2586.886f, 4.437f, 0, 1, 0, 3840, 3840},
         {{{-0.075708, 0, 0.099465, 206.37521}, {-0.06824, -0.090941, -0.051942, 445.575091}}}},
        {"Gu_SnowMountain", 480,
         {9846.8438f, 64297.6641f, 18204.4453f, -1204.796f, -526.423f, -3646.5681f, 0, -1, 0, 19200,
          19200},
         {{{-0.022309, 0, 0.011283, 254.267399}, {-0.010555, 0.008834, -0.02087, 155.831118}}}},
    };
    for (const auto& vec : vectors) {
        const auto cam = ParseMapCamera(CameraRecord(vec.record));
        const auto m = ProjectToMap(cam, vec.tex, vec.tex);
        for (std::size_t r = 0; r < 2; ++r) {
            for (std::size_t c = 0; c < 4; ++c) {
                // The survey rounds to 6 digits; the picture-pixel offsets stay within 1e-3 of it
                Expect(std::abs(m[r][c] - vec.want[r][c]) < (c == 3 ? 1e-3 : 2e-6),
                       std::string{"mk8dx camera "} + vec.name + " [" + std::to_string(r) + "][" +
                           std::to_string(c) + "]: got " + std::to_string(m[r][c]) + ", want " +
                           std::to_string(vec.want[r][c]));
            }
        }
    }
    // The target is the picture's center, at any height
    const auto cam = ParseMapCamera(CameraRecord(vectors[1].record));
    const auto m = ProjectToMap(cam, 480, 480);
    const auto center = Apply(m, -438.306, 2586.886, 4.437);
    Expect(std::abs(center[0] - 240) < 1e-3 && std::abs(center[1] - 240) < 1e-3,
           "mk8dx camera: the target lands on the picture's center");
    // The same world point 100 units higher is drawn 9.09 px higher on the oblique course
    const auto up = Apply(m, -438.306, 2686.886, 4.437);
    Expect(std::abs((center[1] - up[1]) - 9.0941) < 1e-3, "mk8dx camera: height moves v");

    // The record: 46 bytes (a carriage return) read the same, short or broken ones are refused
    const auto a = ParseMapCamera(CameraRecord(vectors[0].record, true));
    Expect(a.width == 7638.4f && a.target[2] == -1890, "mk8dx camera: 46-byte record");
    const auto refused = [](std::vector<u8> data) {
        try {
            ParseMapCamera(data);
        } catch (const FormatError&) {
            return true;
        }
        return false;
    };
    auto rec = CameraRecord(vectors[0].record);
    Expect(refused(std::vector<u8>(rec.begin(), rec.begin() + 43)), "mk8dx camera: too short");
    auto no_size = vectors[0].record;
    no_size[9] = 0;
    Expect(refused(CameraRecord(no_size)), "mk8dx camera: zero width");
    auto nan = vectors[0].record;
    nan[0] = std::numeric_limits<float>::quiet_NaN();
    Expect(refused(CameraRecord(nan)), "mk8dx camera: NaN");
    auto still = vectors[0].record;
    still[1] = 0; // position = target
    Expect(refused(CameraRecord(still)), "mk8dx camera: no viewing direction");
    auto parallel = vectors[0].record;
    parallel[6] = 0;
    parallel[7] = 1; // up along the viewing direction
    Expect(refused(CameraRecord(parallel)), "mk8dx camera: up parallel to the view");

    // The fit: the drawn pixels' box + 2 percent of its larger side, square, inside the picture
    Image pic(100, 100);
    for (int y = 40; y < 60; ++y) {
        for (int x = 20; x < 70; ++x) {
            pic.Row(y)[4 * x + 3] = 255;
        }
    }
    const auto fit = FitOf(pic);
    Expect(fit && std::abs(fit->u0 - 19) < 1e-9 && std::abs(fit->u1 - 71) < 1e-9 &&
               std::abs(fit->v0 - 24) < 1e-9 && std::abs(fit->v1 - 76) < 1e-9,
           "mk8dx fit: box 50x20 grown by 1, made square");
    Image edge(100, 100);
    for (int y = 0; y < 100; ++y) {
        edge.Row(y)[3] = 1; // a column of alpha 1 at x = 0
    }
    const auto full = FitOf(edge);
    Expect(full && full->u0 == 0 && full->v0 == 0 && full->u1 == 100 && full->v1 == 100,
           "mk8dx fit: clamped to the picture");
    Image corner(100, 100);
    corner.Row(2)[4 * 3 + 3] = 255;
    const auto small = FitOf(corner);
    Expect(small && small->u0 >= 0 && small->v0 >= 0 && small->u1 <= 100 &&
               std::abs((small->u1 - small->u0) - (small->v1 - small->v0)) < 1e-9,
           "mk8dx fit: a single pixel stays inside, square");
    Expect(!FitOf(Image(8, 8)), "mk8dx fit: nothing drawn");

    ExpectEq(CourseKey("Gu_MarioCircuit"), "gu_mariocircuit", "mk8dx course key");
    ExpectEq(CourseKey("Cnsw_11"), "cnsw_11", "mk8dx course key digits");
    ExpectEq(CourseKey("A-b c"), "a_b_c", "mk8dx course key other characters");
}


void TestMk8dxHeightScale() {
    using namespace Mk8dx;
    const auto cam = ParseMapCamera(CameraRecord(
        {-10040.9287f, 13967.1299f, -7304.6831f, -438.306f, 2586.886f, 4.437f, 0, 1, 0, 3840, 3840}));
    const auto plain = ProjectToMap(cam, 480, 480);
    const auto scaled = ProjectToMap(cam, 480, 480, 6.2);
    for (int row = 0; row < 2; ++row) {
        for (int col = 0; col < 4; ++col) {
            const double want = col == 1 ? plain[row][col] * 6.2 : plain[row][col];
            Expect(std::abs(scaled[row][col] - want) < 2e-5,
                   "mk8dx height scale: [" + std::to_string(row) + "][" + std::to_string(col) + "]");
        }
    }
    Expect(plain[1][1] != 0 && scaled[1][1] != plain[1][1], "mk8dx height scale: f changes");
    Expect(plain == ProjectToMap(cam, 480, 480, 1.0), "mk8dx height scale: 1 is the default");
}

void TestMk8dxCrispUpscale() {
    using namespace Mk8dx;
    // The game's kind of picture: opaque light road, and around it a dark glow whose alpha falls over
    // about ten pixels. Two strips of road (columns 0 to 5 and 18 to 21 of 40) with a gap between.
    constexpr int glow[] = {200, 150, 105, 70, 40, 20, 8, 0};
    Image strips(40, 16), diag(16, 16);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 40; ++x) {
            const bool road = x < 6 || (x >= 18 && x < 22);
            const int dl = x - 5, dr = x < 18 ? 18 - x : x - 21;  // distance to the strips
            const int d = std::min(dl > 0 ? dl : 99, dr > 0 ? dr : 99);
            const int a = road ? 255 : (d <= 8 ? glow[d - 1] : 0);
            const std::array<u8, 3> color = road ? std::array<u8, 3>{200, 100, 50} : std::array<u8, 3>{80, 80, 80};
            for (int c = 0; c < 3; ++c) {
                strips.Row(y)[4 * x + c] = color[static_cast<std::size_t>(c)];
            }
            strips.Row(y)[4 * x + 3] = static_cast<u8>(a);
        }
        for (int x = 0; x < 16; ++x) {
            for (int c = 0; c < 3; ++c) {
                diag.Row(y)[4 * x + c] = std::array<u8, 3>{200, 100, 50}[static_cast<std::size_t>(c)];
            }
            diag.Row(y)[4 * x + 3] = x + y < 16 ? 255 : 0;
        }
    }
    const Image big = CrispUpscale(strips, 4);
    Expect(big.w == 160 && big.h == 64, "mk8dx upscale: size");
    const auto alpha = [&](int x, int y) { return static_cast<int>(big.Row(y)[4 * x + 3]); };
    Expect(alpha(8, 20) == 255 && big.Row(20)[4 * 8] == 200 && big.Row(20)[4 * 8 + 1] == 100 &&
               big.Row(20)[4 * 8 + 2] == 50,
           "mk8dx upscale: the road is opaque and keeps its color");
    Expect(alpha(159, 20) == 0, "mk8dx upscale: far outside is transparent");
    // Going outward from the first strip (output column 24 is its edge) the alpha falls from opaque to
    // the glow in at most three pixels, then falls smoothly (no band) to the middle of the gap, and
    // rises again toward the second strip
    int steep = 0, prev = 256, biggest_step = 0;
    for (int x = 20; x <= 48; ++x) {
        const int a = alpha(x, 20);
        Expect(a <= prev + 2, "mk8dx upscale: the alpha rises going outward at x=" + std::to_string(x));
        steep += a > 215 && a < 255;
        if (x >= 28) {
            biggest_step = std::max(biggest_step, prev - a);
        }
        prev = a;
    }
    Expect(steep <= 3, "mk8dx upscale: the edge is a ramp of at most 3 pixels, got " + std::to_string(steep));
    Expect(alpha(26, 20) > 150 && alpha(26, 20) < 255, "mk8dx upscale: the glow right outside the edge");
    Expect(biggest_step <= 16, "mk8dx upscale: the glow has a step of " + std::to_string(biggest_step));
    for (int x = 48; x < 70; ++x) {
        Expect(alpha(x, 20) <= alpha(x + 1, 20) + 2, "mk8dx upscale: the glow rises toward the other strip at x=" + std::to_string(x));
    }
    // The staircase becomes a line: where alpha falls below 200 moves about one pixel per row
    const Image line = CrispUpscale(diag, 4);
    int prev_x = -1, worst_dev = 0;
    for (int y = 12; y < 52; ++y) {
        int x = 0;
        while (x < 64 && line.Row(y)[4 * x + 3] >= 200) {
            ++x;
        }
        if (prev_x >= 0) {
            worst_dev = std::max(worst_dev, std::abs(x - prev_x + 1));
        }
        prev_x = x;
    }
    Expect(worst_dev <= 2, "mk8dx upscale: the diagonal has steps (worst deviation " + std::to_string(worst_dev) + ")");
    Expect(CrispUpscale(diag, 4).data == line.data, "mk8dx upscale: same input, same bytes");

    // A long slanted edge in a source whose road is a staircase of whole pixels (and whose alpha has
    // the partial coverage of the edge pixels): the position of the edge along it stays within a
    // fraction of a pixel of a straight line, where the staircase alone would be about 1 output pixel
    // off in steps of 4 to 16
    Image blocks(48, 48);
    for (int y = 0; y < 48; ++y) {
        for (int x = 0; x < 48; ++x) {
            const double coverage = std::min(1.0, std::max(0.0, 10.0 + 0.31 * (y + 0.5) - (x + 0.5) + 0.5));
            u8* px = blocks.Row(y) + 4 * x;
            px[0] = px[1] = px[2] = 200;
            px[3] = static_cast<u8>(std::lround(255.0 * coverage));
        }
    }
    const Image slanted = CrispUpscale(blocks, 4);
    std::vector<double> at;
    for (int y = 40; y < 152; ++y) {
        for (int x = 0; x + 1 < slanted.w; ++x) {
            const int a = slanted.Row(y)[4 * x + 3], b = slanted.Row(y)[4 * (x + 1) + 3];
            if (a >= 128 && b < 128) {
                at.push_back(x + (a - 127.5) / (a - b));
                break;
            }
        }
    }
    Expect(at.size() == 112, "mk8dx upscale: the slanted edge is found in every row");
    if (at.size() == 112) {
        // least squares line through the positions
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (std::size_t i = 0; i < at.size(); ++i) {
            sx += static_cast<double>(i);
            sy += at[i];
            sxx += static_cast<double>(i * i);
            sxy += static_cast<double>(i) * at[i];
        }
        const double n = static_cast<double>(at.size());
        const double slope = (n * sxy - sx * sy) / (n * sxx - sx * sx), base = (sy - slope * sx) / n;
        double sum = 0;
        for (std::size_t i = 0; i < at.size(); ++i) {
            const double r = at[i] - (base + slope * static_cast<double>(i));
            sum += r * r;
        }
        const double rms = std::sqrt(sum / n);
        Expect(rms < 0.6, "mk8dx upscale: the slanted edge is " + std::to_string(rms) + " px RMS off a straight line");
    }
}

void TestMk8dxKeys() {
    using namespace Mk8dx;
    const auto driver = DriverIconOf("tc_MapChara_Yoshi03^l");
    Expect(driver && driver->key == "yoshi" && driver->variant == 3, "mk8dx driver key: color digits");
    const auto plain = DriverIconOf("tc_MapChara_Mario^l");
    Expect(plain && plain->key == "mario" && plain->variant == 0, "mk8dx driver key: no variant");
    const auto first = DriverIconOf("tc_MapChara_Catherine00^l");
    Expect(first && first->key == "catherine" && first->variant == 0, "mk8dx driver key: variant 00");
    const auto upper = DriverIconOf("tc_MapChara_DK^l");
    Expect(upper && upper->key == "dk", "mk8dx driver key: lower-cased");
    const auto outfit = DriverIconOf("tc_MapChara_LinkBotw^l");
    Expect(outfit && outfit->key == "linkbotw" && outfit->variant == 0,
           "mk8dx driver key: another icon of the same face is its own driver");
    Expect(!DriverIconOf("tc_edChara_Mario^l") && !DriverIconOf("tc_MapChara_^l") &&
               !DriverIconOf("tc_MapChara_00^l"),
           "mk8dx driver key: not a driver icon");
    ExpectEq(ItemKeyOf("tc_Item_RedKoura2^l").value_or("-"), "redkoura2", "mk8dx item key");
    ExpectEq(ItemKeyOf("tc_Item_SP8^l").value_or("-"), "sp8", "mk8dx item key digits");
    ExpectEq(ItemKeyOf("tc_Item_Hot-Dog").value_or("-"), "hot_dog", "mk8dx item key other characters");
    Expect(!ItemKeyOf("tc_ItemSlot_Base^s") && !ItemKeyOf("tc_item_CoinZ^l") && !ItemKeyOf("tc_Item_"),
           "mk8dx item key: not an item icon");
    ExpectEq(std::string{TextureBase("tc_ItemSlot_Map+l")}, "tc_ItemSlot_Map", "mk8dx texture base +");
    ExpectEq(std::string{TextureBase("ym_Coin_00")}, "ym_Coin_00", "mk8dx texture base plain");
    const auto cups = CupRows();
    std::set<std::string> keys;
    for (const auto& row : cups) {
        keys.insert(std::string{row.key});
    }
    Expect(cups.size() == 24 && keys.size() == 24, "mk8dx cups: 24 distinct keys");
    Expect(CupLabel("mushroom") == 1301 && CupLabel("bell") == 1312 && CupLabel("booster11") == 11612 &&
               CupLabel("battle") == 0,
           "mk8dx cup labels");
}

/// A little-endian BYML (version 2) whose root is an array of one binary node: type 0xA1, or 0xA2
/// with an alignment of 4. `stated` is the length the node claims, `have` the data bytes that follow.
std::vector<u8> BymlBinary(u8 type, u32 stated, int have) {
    std::vector<u8> out{'Y', 'B', 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 0, 0, 0};
    const auto put32 = [&](u32 v) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<u8>(v >> (8 * i)));
        }
    };
    out.insert(out.end(), {0xC0, 1, 0, 0, type, 0, 0, 0}); // an array of one value, then its type
    put32(28);                                                // the value: where the binary is
    put32(stated);
    if (type == 0xA2) {
        put32(4); // alignment
    }
    for (int i = 0; i < have; ++i) {
        out.push_back(static_cast<u8>(0x40 + i));
    }
    return out;
}

std::vector<u8> BinaryOf(const Json& node) {
    const auto& bin = node.get_binary();
    return std::vector<u8>(bin.begin(), bin.end());
}

void TestByml() {
    for (const u8 type : {u8{0xA1}, u8{0xA2}}) {
        const std::string what = type == 0xA1 ? "byml binary: " : "byml aligned binary: ";
        const auto whole = BymlLoad(BymlBinary(type, 4, 4));
        Expect(whole.is_array() && whole.size() == 1 && whole[0].is_binary() &&
                   BinaryOf(whole[0]) == std::vector<u8>({0x40, 0x41, 0x42, 0x43}),
               what + "a length that fits");
        // The length runs past the end of the file: cut there, as a Python slice is
        const auto cut = BymlLoad(BymlBinary(type, 100, 4));
        Expect(cut.is_array() && cut[0].is_binary() &&
                   BinaryOf(cut[0]) == std::vector<u8>({0x40, 0x41, 0x42, 0x43}),
               what + "a length past the end is clamped");
        const auto none = BymlLoad(BymlBinary(type, 0xFFFFFFFFu, 0));
        Expect(none.is_array() && none[0].is_binary() && none[0].get_binary().empty(),
               what + "no data left");
    }
    bool threw = false;
    try {
        auto cut = BymlBinary(0xA1, 4, 4);
        cut.resize(30); // the length itself is missing: still an error
        BymlLoad(cut);
    } catch (const FormatError&) {
        threw = true;
    }
    Expect(threw, "byml binary: a truncated header is still refused");
}

} // Anonymous namespace

int RunSelfTest() {
    TestYaz0();
    TestJson();
    TestHalf();
    TestDeswizzle();
    TestBc1();
    TestTrace();
    TestPng();
    TestResumeState();
    TestRecompress();
    TestPyValue();
    TestAstc();
    TestZstd();
    TestMk8dxCamera();
    TestMk8dxHeightScale();
    TestMk8dxCrispUpscale();
    TestMk8dxKeys();
    TestByml();
    std::printf("selftest: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
