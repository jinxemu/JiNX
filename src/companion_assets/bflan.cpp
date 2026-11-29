// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <cstring>

#include "companion_assets/bflan.h"
#include "companion_assets/bflyt.h"
#include "companion_assets/formats.h"

namespace CompanionAssets::Bflan {

namespace {

bool Little(std::span<const u8> data) {
    return data.size() >= 6 && data[4] == 0xFF && data[5] == 0xFE;
}

void CheckMagic(std::span<const u8> data) {
    if (data.size() < 4 || std::memcmp(data.data(), "FLAN", 4) != 0) {
        throw FormatError("not BFLAN");
    }
}

bool MagicAt(std::span<const u8> data, std::size_t p, const char* magic) {
    return p + 4 <= data.size() && std::memcmp(data.data() + p, magic, 4) == 0;
}

// max(0, min(255, int(round(v)))): round() is half to even
int Channel(double v) {
    const double r = std::nearbyint(v);
    return static_cast<int>(std::clamp(r, 0.0, 255.0));
}

} // Anonymous namespace

std::map<std::string, MaterialCurves, std::less<>> ReadMaterialCurves(std::span<const u8> data) {
    CheckMagic(data);
    const Bytes b{data, Little(data)};
    std::size_t p = b.U16(6);
    const std::size_t count = b.U16(0x10);
    std::map<std::string, MaterialCurves, std::less<>> out;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t size = b.U32(p + 4);
        if (MagicAt(data, p, "pai1")) {
            // pai1: frame size u16, loop u8, pad u8, file count u16, entry count u16, entry
            // offsets offset u32
            const std::size_t nentries = b.U16(p + 0x0E);
            const std::size_t offs_at = b.U32(p + 0x10);
            for (std::size_t e = 0; e < nentries; ++e) {
                const std::size_t ent = p + b.U32(p + offs_at + 4 * e);
                const std::string name = Bflyt::AsciiName(data, ent, 28);
                const std::size_t ntags = b.U8(ent + 28);
                for (std::size_t k = 0; k < ntags; ++k) {
                    const std::size_t tag = ent + b.U32(ent + 32 + 4 * k);
                    if (!MagicAt(data, tag, "FLMC")) {
                        continue;
                    }
                    const std::size_t nt = b.U8(tag + 4);
                    for (std::size_t g = 0; g < nt; ++g) {
                        const std::size_t t = tag + b.U32(tag + 8 + 4 * g);
                        const int target = b.U8(t + 1);
                        const int ctype = b.U8(t + 2);
                        const std::size_t nkeys = b.U16(t + 4);
                        const std::size_t koff = b.U32(t + 8);
                        Curve keys;
                        for (std::size_t n = 0; n < nkeys; ++n) {
                            if (ctype == 2) {
                                const std::size_t at = t + koff + 12 * n;
                                keys.push_back({b.F32(at), b.F32(at + 4), b.F32(at + 8)});
                            } else {
                                const std::size_t at = t + koff + 8 * n;
                                keys.push_back(
                                    {b.F32(at), static_cast<double>(b.U16(at + 4)), 0.0});
                            }
                        }
                        out[name][target] = std::move(keys);
                    }
                }
            }
        }
        p += size;
    }
    return out;
}

std::optional<double> Sample(const Curve* keys, double frame) {
    if (keys == nullptr || keys->empty()) {
        return std::nullopt;
    }
    const Curve& k = *keys;
    std::optional<double> hit;
    for (const auto& key : k) {
        if (std::abs(key.frame - frame) < 1e-6) {
            hit = key.value; // a step: the value after it
        }
    }
    if (hit) {
        return hit;
    }
    if (frame <= k.front().frame) {
        return k.front().value;
    }
    if (frame >= k.back().frame) {
        return k.back().value;
    }
    for (std::size_t i = 0; i + 1 < k.size(); ++i) {
        const auto& a = k[i];
        const auto& c = k[i + 1];
        if (a.frame <= frame && frame <= c.frame) {
            return a.value + (c.value - a.value) * (frame - a.frame) / (c.frame - a.frame);
        }
    }
    return k.back().value;
}

std::array<int, 4> WhiteAt(const std::map<std::string, MaterialCurves, std::less<>>& curves,
                           std::string_view material, double frame, std::array<int, 4> base) {
    const auto it = curves.find(material);
    for (int i = 0; i < 4; ++i) {
        const Curve* c = nullptr;
        if (it != curves.end()) {
            const auto ct = it->second.find(4 + i);
            if (ct != it->second.end()) {
                c = &ct->second;
            }
        }
        if (const auto v = Sample(c, frame)) {
            base[static_cast<std::size_t>(i)] = Channel(*v);
        }
    }
    return base;
}

std::map<std::string, std::vector<std::pair<double, std::string>>, std::less<>> TexturePattern(
    std::span<const u8> data) {
    CheckMagic(data);
    const Bytes b{data, Little(data)};
    std::size_t p = b.U16(6);
    const std::size_t count = b.U16(0x10);
    bool found = false;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t size = b.U32(p + 4);
        if (MagicAt(data, p, "pai1")) {
            found = true;
            break;
        }
        p += size;
    }
    std::map<std::string, std::vector<std::pair<double, std::string>>, std::less<>> out;
    if (!found) {
        return out;
    }
    const std::size_t nfiles = b.U16(p + 12);
    const std::size_t nent = b.U16(p + 14);
    const std::size_t offs = b.U32(p + 16);
    std::vector<std::string> names;
    for (std::size_t i = 0; i < nfiles; ++i) {
        const std::size_t s = p + 20 + b.U32(p + 20 + 4 * i);
        if (s > data.size()) {
            throw FormatError("subsection not found");
        }
        const auto* nul = static_cast<const u8*>(std::memchr(data.data() + s, 0, data.size() - s));
        if (nul == nullptr) {
            throw FormatError("subsection not found");
        }
        names.push_back(
            Bflyt::AsciiName(data, s, static_cast<std::size_t>(nul - (data.data() + s))));
    }
    for (std::size_t e = 0; e < nent; ++e) {
        const std::size_t ent = p + b.U32(p + offs + 4 * e);
        const std::string pane = Bflyt::AsciiName(data, ent, 28);
        const std::size_t ntags = b.U8(ent + 28);
        for (std::size_t k = 0; k < ntags; ++k) {
            const std::size_t tag = ent + b.U32(ent + 32 + 4 * k);
            if (!MagicAt(data, tag, "FLTP")) {
                continue;
            }
            const std::size_t t = tag + b.U32(tag + 8);
            const std::size_t cnt = b.U16(t + 4);
            const std::size_t ko = b.U32(t + 8);
            auto& keys = out[pane];
            for (std::size_t i = 0; i < cnt; ++i) {
                const double f = b.F32(t + ko + 8 * i);
                const std::size_t idx = b.U16(t + ko + 8 * i + 4);
                if (idx >= names.size()) {
                    throw FormatError("list index out of range");
                }
                keys.emplace_back(f, names[idx]);
            }
        }
    }
    return out;
}

} // namespace CompanionAssets::Bflan
