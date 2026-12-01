// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>
#include <system_error>

#include "companion_assets/bffnt.h"
#include "companion_assets/fonts.h"
#include "companion_assets/png.h"

namespace CompanionAssets::Fonts {

namespace {

constexpr const char* BodyFile = "WayfarerGameFont.ttf";
constexpr const char* GlyphOut = "ZeldaGlyphs-v2-Deco.otf";

u32 Le32(const u8* p) {
    return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 |
           static_cast<u32>(p[3]) << 24;
}

u32 Be32(const u8* p) {
    return static_cast<u32>(p[0]) << 24 | static_cast<u32>(p[1]) << 16 |
           static_cast<u32>(p[2]) << 8 | static_cast<u32>(p[3]);
}

/// A plain font of `size` bytes in `font`: its table count is sane and every table record lies
/// inside it.
bool LooksLikeFont(const std::vector<u8>& font, std::size_t size) {
    if (size < 12 || size > font.size()) {
        return false;
    }
    const std::size_t tables = static_cast<std::size_t>(font[4]) << 8 | font[5];
    if (tables == 0 || tables > 256 || 12 + 16 * tables > size) {
        return false;
    }
    for (std::size_t i = 0; i < tables; ++i) {
        const u8* rec = font.data() + 12 + 16 * i;
        const u64 end = static_cast<u64>(Be32(rec + 8)) + Be32(rec + 12);
        if (end > size) {
            return false;
        }
    }
    return true;
}

} // Anonymous namespace

std::vector<u8> DecodeObfuscated(std::span<const u8> data) {
    if (data.size() < 8) {
        throw FormatError("unpack_from requires a buffer of at least 8 bytes for unpacking 8 "
                          "bytes at offset 0 (actual buffer size is " +
                          std::to_string(data.size()) + ")");
    }
    // An 8-byte header, then the font XORed with one 32-bit key. A plain font starts with one of
    // a few standard tags, so each tag gives a candidate key; the one that yields a whole font
    // (size word and table directory) is it. No key or header value is stored here.
    const u32 w1 = Le32(data.data() + 4);
    const auto body = data.subspan(8);
    const std::size_t n = body.size() / 4;
    if (n == 0) {
        throw FormatError("unknown font obfuscation");
    }
    static constexpr const char* Tags[] = {"OTTO", "\x00\x01\x00\x00", "true"};
    for (const char* tag : Tags) {
        const u32 key = Le32(body.data()) ^ Le32(reinterpret_cast<const u8*>(tag));
        const u32 sw = w1 ^ key;
        const std::size_t size =
            (sw & 0xFF) << 24 | (sw >> 8 & 0xFF) << 16 | (sw >> 16 & 0xFF) << 8 | (sw >> 24);
        std::vector<u8> out(body.begin(), body.end());
        for (std::size_t i = 0; i < n; ++i) {
            const u32 w = Le32(body.data() + 4 * i) ^ key;
            out[4 * i] = static_cast<u8>(w);
            out[4 * i + 1] = static_cast<u8>(w >> 8);
            out[4 * i + 2] = static_cast<u8>(w >> 16);
            out[4 * i + 3] = static_cast<u8>(w >> 24);
        }
        if (LooksLikeFont(out, size)) {
            out.resize(size);
            return out;
        }
    }
    throw FormatError("unknown font obfuscation");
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
