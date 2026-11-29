// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>
#include <system_error>

#include "companion_assets/bffnt.h"
#include "companion_assets/fonts.h"
#include "companion_assets/png.h"

namespace CompanionAssets::Fonts {

namespace {

constexpr u32 Magic = 0x18029A7F;
constexpr const char* BodyFile = "WayfarerGameFont.ttf";
constexpr const char* GlyphOut = "ZeldaGlyphs-v2-Deco.otf";

u32 Le32(const u8* p) {
    return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 |
           static_cast<u32>(p[3]) << 24;
}

} // Anonymous namespace

std::vector<u8> DecodeObfuscated(std::span<const u8> data) {
    if (data.size() < 8) {
        throw FormatError("unpack_from requires a buffer of at least 8 bytes for unpacking 8 "
                          "bytes at offset 0 (actual buffer size is " +
                          std::to_string(data.size()) + ")");
    }
    const u32 w0 = Le32(data.data()), w1 = Le32(data.data() + 4);
    const u32 key = w0 ^ Magic;
    const u32 sw = w1 ^ key;
    const std::size_t size =
        (sw & 0xFF) << 24 | (sw >> 8 & 0xFF) << 16 | (sw >> 16 & 0xFF) << 8 | (sw >> 24);
    const auto body = data.subspan(8);
    std::vector<u8> out(body.begin(), body.end());
    const std::size_t n = body.size() / 4;
    for (std::size_t i = 0; i < n; ++i) {
        const u32 w = Le32(body.data() + 4 * i) ^ key;
        out[4 * i] = static_cast<u8>(w);
        out[4 * i + 1] = static_cast<u8>(w >> 8);
        out[4 * i + 2] = static_cast<u8>(w >> 16);
        out[4 * i + 3] = static_cast<u8>(w >> 24);
    }
    const bool known = out.size() >= 4 && (std::memcmp(out.data(), "OTTO", 4) == 0 ||
                                           std::memcmp(out.data(), "\x00\x01\x00\x00", 4) == 0 ||
                                           std::memcmp(out.data(), "true", 4) == 0);
    if (!known || size > out.size()) {
        throw FormatError("unknown font obfuscation");
    }
    out.resize(size);
    return out;
}

std::vector<std::string> InputFiles(GameFiles& files) {
    std::vector<std::string> out;
    for (const char* rel : {Bffnt::FontArchive, GlyphFont}) {
        if (files.Exists(rel)) {
            out.emplace_back(rel);
        }
    }
    return out;
}

Json Build(GameFiles& files, const std::filesystem::path& theme_dir,
           const std::function<void(const std::string&)>& log,
           const std::function<void(int, const std::function<void(int)>&)>& parallel,
           std::vector<std::string>& written) {
    Json fonts = Json::object();
    const auto fdir = theme_dir / "fonts";
    std::error_code ec;
    std::filesystem::create_directories(fdir, ec);
    // Latin body text: the bitmap font, converted to an outline TTF
    try {
        if (files.Exists(Bffnt::FontArchive)) {
            const Sarc arc{MaybeYaz0(files.ReadRaw(Bffnt::FontArchive))};
            if (!arc.Contains(Bffnt::FontFile)) {
                throw FormatError(std::string{"'"} + Bffnt::FontFile + "'");
            }
            const auto member = arc.Get(Bffnt::FontFile);
            auto [ttf, n] =
                Bffnt::Convert(std::vector<u8>(member.begin(), member.end()), log, parallel);
            if (!WriteFileAtomic(fdir / BodyFile, ttf)) {
                throw std::runtime_error("cannot write " + (fdir / BodyFile).string());
            }
            written.push_back(std::string{"fonts/"} + BodyFile);
            const Json body{{"file", std::string{"fonts/"} + BodyFile},
                            {"family", Bffnt::Family},
                            {"source", std::string{Bffnt::FontArchive} + ":" + Bffnt::FontFile +
                                           " (bitmap, traced to outlines)"}};
            fonts["body"] = body;
            fonts["title"] = body;
        }
    } catch (const std::exception& e) {
        log(std::string{"fonts: body font not converted: "} + e.what());
    }
    // The decorative glyph font (OpenType)
    if (files.Exists(GlyphFont)) {
        const auto otf = DecodeObfuscated(MaybeYaz0(files.ReadRaw(GlyphFont)));
        if (!WriteFileAtomic(fdir / GlyphOut, otf)) {
            throw std::runtime_error("cannot write " + (fdir / GlyphOut).string());
        }
        written.push_back(std::string{"fonts/"} + GlyphOut);
        fonts["glyphs"] = Json{{"file", std::string{"fonts/"} + GlyphOut},
                               {"family", "ZeldaGlyphs-v2-Deco"},
                               {"source", std::string{GlyphFont} + " (decoded)"}};
    }
    return fonts;
}

} // namespace CompanionAssets::Fonts
