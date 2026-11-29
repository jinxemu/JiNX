// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstring>

#include "companion_assets/bflyt.h"
#include "companion_assets/formats.h"
#include "companion_assets/pymath.h"

namespace CompanionAssets::Bflyt {

namespace {

bool Little(std::span<const u8> data) {
    return data.size() >= 6 && data[4] == 0xFF && data[5] == 0xFE;
}

void CheckMagic(std::span<const u8> data) {
    if (data.size() < 4 || std::memcmp(data.data(), "FLYT", 4) != 0) {
        throw FormatError("not BFLYT");
    }
}

std::string Magic(std::span<const u8> data, std::size_t p) {
    if (p >= data.size()) {
        return {};
    }
    const std::size_t n = std::min<std::size_t>(4, data.size() - p);
    return std::string(reinterpret_cast<const char*>(data.data() + p), n);
}

// Python's str.strip() for the characters an ASCII decode can give
bool PyWhitespace(char c) {
    return c == ' ' || (c >= '\t' && c <= '\r') || (c >= '\x1c' && c <= '\x1f');
}

std::string Strip(std::string s) {
    std::size_t a = 0, b = s.size();
    while (a < b && PyWhitespace(s[a])) {
        ++a;
    }
    while (b > a && PyWhitespace(s[b - 1])) {
        --b;
    }
    return s.substr(a, b - a);
}

std::string AsciiReplace(const u8* p, std::size_t n) {
    std::string out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        if (p[i] < 0x80) {
            out.push_back(static_cast<char>(p[i]));
        } else {
            out += "\xEF\xBF\xBD";
        }
    }
    return out;
}

// _names: the strings of a txl1 (or fnl1) section
std::vector<std::string> Names(std::span<const u8> data, const Bytes& b, std::size_t p) {
    const std::size_t n = b.U16(p + 8);
    const std::size_t base = p + 12;
    std::vector<std::string> out;
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t s = base + b.U32(base + 4 * i);
        if (s > data.size()) {
            throw FormatError("subsection not found");
        }
        const auto* nul = static_cast<const u8*>(std::memchr(data.data() + s, 0, data.size() - s));
        if (nul == nullptr) {
            throw FormatError("subsection not found");
        }
        out.push_back(
            AsciiReplace(data.data() + s, static_cast<std::size_t>(nul - (data.data() + s))));
    }
    return out;
}

Rgba Color(const Bytes& b, std::size_t at) {
    return {b.U8(at), b.U8(at + 1), b.U8(at + 2), b.U8(at + 3)};
}

} // Anonymous namespace

std::string AsciiName(std::span<const u8> data, std::size_t offset, std::size_t length) {
    if (offset >= data.size()) {
        return {};
    }
    const std::size_t n = std::min(length, data.size() - offset);
    const u8* p = data.data() + offset;
    const auto* nul = static_cast<const u8*>(std::memchr(p, 0, n));
    return AsciiReplace(p, nul ? static_cast<std::size_t>(nul - p) : n);
}

Layout::Layout(std::span<const u8> data) {
    CheckMagic(data);
    const Bytes b{data, Little(data)};
    const std::size_t hsize = b.U16(6);
    version = b.U32(8);
    const std::size_t count = b.U16(0x10);
    std::size_t p = hsize;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string magic = Magic(data, p);
        const std::size_t size = b.U32(p + 4);
        if (size < 8) {
            break;
        }
        if (magic == "txl1") {
            textures = Names(data, b, p);
        } else if (magic == "mat1") {
            const std::size_t n = b.U16(p + 8);
            for (std::size_t k = 0; k < n; ++k) {
                const std::size_t q = p + b.U32(p + 12 + 4 * k);
                Material m;
                m.name = Strip(AsciiName(data, q, 28));
                m.flags = b.U32(q + 28);
                // q + 32: four bytes of color-layout info; black and white RGBA8 follow
                m.black = Color(b, q + 36);
                m.white = Color(b, q + 40);
                const u32 ntex = m.flags & 3;
                for (u32 t = 0; t < ntex; ++t) {
                    const std::size_t idx = b.U16(q + 44 + 4 * t);
                    if (idx < textures.size()) {
                        m.textures.push_back(textures[idx]);
                    }
                }
                materials.push_back(std::move(m));
            }
        } else if (magic == "pic1") {
            // bflyt.Layout reads the picture panes too (unused by the theme): the same reads,
            // so a short section fails the same way
            const std::size_t pb = p + 8;
            b.U8(pb + 2);
            b.F32(pb + 68);
            b.F32(pb + 72);
            b.Ptr(pb + 76, 16);
            b.U16(pb + 92);
        }
        p += size;
    }
}

const Material* Layout::MaterialNamed(std::string_view name) const {
    for (const auto& m : materials) {
        if (m.name == name) {
            return &m;
        }
    }
    return nullptr;
}

std::vector<Pane> Panes(std::span<const u8> data) {
    CheckMagic(data);
    const Bytes b{data, Little(data)};
    std::size_t p = b.U16(6);
    const std::size_t count = b.U16(0x10);
    std::vector<Pane> out;
    // the parent stack holds indices into out (-1: a pas1 that follows no pane)
    std::vector<long> stack;
    long last = -1;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string magic = Magic(data, p);
        const std::size_t size = b.U32(p + 4);
        if (size < 8) {
            break;
        }
        if (magic == "pas1") {
            stack.push_back(last);
        } else if (magic == "pae1") {
            if (!stack.empty()) {
                stack.pop_back();
            }
        } else if (magic == "pan1" || magic == "pic1" || magic == "txt1" || magic == "wnd1" ||
                   magic == "bnd1" || magic == "prt1") {
            const std::size_t pb = p + 8;
            Pane pane;
            pane.type = magic;
            pane.name = AsciiName(data, pb + 4, 24);
            pane.t = {b.F32(pb + 36), b.F32(pb + 40)};
            std::vector<const Pane*> parents;
            for (const long s : stack) {
                if (s >= 0) {
                    parents.push_back(&out[static_cast<std::size_t>(s)]);
                    pane.path.push_back(parents.back()->name);
                }
            }
            // t + sum() of the parents' translations
            pane.pos = {pane.t[0] + PySum(parents.begin(), parents.end(),
                                          [](const Pane* q) { return q->t[0]; }),
                        pane.t[1] + PySum(parents.begin(), parents.end(),
                                          [](const Pane* q) { return q->t[1]; })};
            pane.visible = (b.U8(pb) & 1) != 0;
            pane.alpha = b.U8(pb + 2);
            pane.size = {b.F32(pb + 68), b.F32(pb + 72)};
            pane.scale = {b.F32(pb + 60), b.F32(pb + 64)};
            out.push_back(std::move(pane));
            last = static_cast<long>(out.size()) - 1;
        }
        p += size;
    }
    return out;
}

std::map<std::string, TextBox, std::less<>> TextBoxes(std::span<const u8> data) {
    CheckMagic(data);
    const Bytes b{data, Little(data)};
    std::size_t p = b.U16(6);
    const std::size_t count = b.U16(0x10);
    std::map<std::string, TextBox, std::less<>> out;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string magic = Magic(data, p);
        const std::size_t size = b.U32(p + 4);
        if (size < 8) {
            break;
        }
        if (magic == "txt1") {
            const std::size_t pb = p + 8;
            const std::string name = AsciiName(data, pb + 4, 24);
            const std::size_t o = pb + 0x4C; // after the pane header
            TextBox t;
            b.U16(o);
            b.U16(o + 2);
            t.material = b.U16(o + 4);
            t.font = b.U16(o + 6);
            const u8 pos = b.U8(o + 8);
            t.position = {pos & 3, pos >> 2 & 3};
            t.tilt = b.F32(o + 12);
            b.U32(o + 16);
            t.top = Color(b, o + 20);
            t.bottom = Color(b, o + 24);
            t.font_size = {b.F32(o + 28), b.F32(o + 32)};
            t.char_space = b.F32(o + 36);
            t.line_space = b.F32(o + 40);
            out[name] = t;
        }
        p += size;
    }
    return out;
}

} // namespace CompanionAssets::Bflyt
