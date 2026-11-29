// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <vector>

#include "companion_assets/formats.h"
#include "companion_assets/msbt.h"

namespace CompanionAssets::Msbt {

namespace {

void AppendUtf16Unit(std::string& out, u32 unit) {
    // Python decodes each code unit on its own here, so both halves of a pair become U+FFFD.
    if (unit >= 0xD800 && unit <= 0xDFFF) {
        unit = 0xFFFD;
    }
    if (unit < 0x80) {
        out.push_back(static_cast<char>(unit));
    } else if (unit < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (unit >> 6)));
        out.push_back(static_cast<char>(0x80 | (unit & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xE0 | (unit >> 12)));
        out.push_back(static_cast<char>(0x80 | ((unit >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (unit & 0x3F)));
    }
}

std::string Text(std::span<const u8> raw, bool little, u8 encoding) {
    const Bytes b{raw, little};
    std::string out;
    std::size_t i = 0;
    if (encoding == 0) { // UTF-8
        while (i < raw.size()) {
            const u8 c = raw[i];
            if (c == 0x0E) {
                i += 7 + b.U16(i + 5);
            } else if (c == 0x0F) {
                i += 5;
            } else if (c == 0) {
                break;
            } else {
                std::size_t j = i;
                while (j < raw.size() && raw[j] != 0 && raw[j] != 0x0E && raw[j] != 0x0F) {
                    ++j;
                }
                out += Utf8Replace(raw.subspan(i, j - i));
                i = j;
            }
        }
        return out;
    }
    while (i + 1 < raw.size()) {
        const u16 c = b.U16(i);
        if (c == 0x0E) {
            i += 8 + b.U16(i + 6);
        } else if (c == 0x0F) {
            i += 6;
        } else if (c == 0) {
            break;
        } else {
            AppendUtf16Unit(out, c);
            i += 2;
        }
    }
    return out;
}

} // Anonymous namespace

std::map<std::string, std::string, std::less<>> Parse(std::span<const u8> data) {
    if (data.size() < 0x20 || std::memcmp(data.data(), "MsgStdBn", 8) != 0) {
        throw FormatError("not MSBT");
    }
    const bool little = data[8] == 0xFF && data[9] == 0xFE;
    const Bytes b{data, little};
    const u8 encoding = data[0x0C];
    const std::size_t sections = b.U16(0x0E);
    std::size_t p = 0x20;
    std::map<std::string, u32, std::less<>> labels;
    std::vector<std::string> texts;
    for (std::size_t s = 0; s < sections; ++s) {
        const std::size_t size = b.U32(p + 4);
        const std::size_t body = p + 16;
        if (b.Magic(p, "LBL1")) {
            const std::size_t slots = b.U32(body);
            for (std::size_t i = 0; i < slots; ++i) {
                const std::size_t n = b.U32(body + 4 + 8 * i);
                std::size_t q = body + b.U32(body + 8 + 8 * i);
                for (std::size_t k = 0; k < n; ++k) {
                    const std::size_t len = b.U8(q);
                    std::string name = Utf8Replace({b.Ptr(q + 1, len), len});
                    labels[std::move(name)] = b.U32(q + 1 + len);
                    q += 1 + len + 4;
                }
            }
        } else if (b.Magic(p, "TXT2")) {
            const std::size_t n = b.U32(body);
            std::vector<std::size_t> offs(n + 1);
            for (std::size_t i = 0; i < n; ++i) {
                offs[i] = b.U32(body + 4 + 4 * i);
            }
            offs[n] = size;
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t a = body + offs[i];
                const std::size_t end = std::min(body + offs[i + 1], data.size());
                texts.push_back(a < end ? Text(data.subspan(a, end - a), little, encoding)
                                        : std::string{});
            }
        }
        p = (body + size + 15) & ~std::size_t{15};
    }
    std::map<std::string, std::string, std::less<>> out;
    for (const auto& [label, index] : labels) {
        if (index < texts.size()) {
            out[label] = texts[index];
        }
    }
    return out;
}

} // namespace CompanionAssets::Msbt
