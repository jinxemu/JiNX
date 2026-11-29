// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <cstdio>

#include "companion_assets/formats.h"

namespace CompanionAssets {

namespace {

void AppendCodePoint(std::string& out, u32 cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

} // Anonymous namespace

std::string Utf8Replace(std::span<const u8> bytes) {
    // One U+FFFD per maximal ill-formed subsequence, as Python's "replace" handler does.
    std::string out;
    out.reserve(bytes.size());
    std::size_t i = 0;
    const std::size_t n = bytes.size();
    while (i < n) {
        const u8 lead = bytes[i];
        if (lead < 0x80) {
            out.push_back(static_cast<char>(lead));
            ++i;
            continue;
        }
        std::size_t need = 0;
        u8 lo = 0x80, hi = 0xBF;
        u32 cp = 0;
        if (lead >= 0xC2 && lead <= 0xDF) {
            need = 1;
            cp = lead & 0x1F;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            need = 2;
            cp = lead & 0x0F;
            lo = lead == 0xE0 ? 0xA0 : 0x80;
            hi = lead == 0xED ? 0x9F : 0xBF;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            need = 3;
            cp = lead & 0x07;
            lo = lead == 0xF0 ? 0x90 : 0x80;
            hi = lead == 0xF4 ? 0x8F : 0xBF;
        } else {
            AppendCodePoint(out, 0xFFFD);
            ++i;
            continue;
        }
        std::size_t j = i + 1;
        bool ok = true;
        for (std::size_t k = 0; k < need; ++k, ++j) {
            const u8 min = k == 0 ? lo : 0x80;
            const u8 max = k == 0 ? hi : 0xBF;
            if (j >= n || bytes[j] < min || bytes[j] > max) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (bytes[j] & 0x3F);
        }
        if (!ok) {
            AppendCodePoint(out, 0xFFFD);
            i = j; // the lead and the valid continuation bytes so far
            continue;
        }
        AppendCodePoint(out, cp);
        i = j;
    }
    return out;
}

std::string Bytes::CString(std::size_t offset) const {
    Need(offset, 0);
    const auto* begin = data.data() + offset;
    const auto* nul = static_cast<const u8*>(std::memchr(begin, 0, data.size() - offset));
    if (nul == nullptr) {
        throw FormatError("string without an end");
    }
    return Utf8Replace({begin, static_cast<std::size_t>(nul - begin)});
}

// ---------------------------------------------------------------------------------------------
// Yaz0

bool IsYaz0(std::span<const u8> data) {
    return data.size() >= 4 && std::memcmp(data.data(), "Yaz0", 4) == 0;
}

std::vector<u8> Yaz0Decompress(std::span<const u8> data) {
    if (!IsYaz0(data)) {
        throw FormatError("not Yaz0");
    }
    const Bytes in{data, false};
    const std::size_t size = in.U32(4);
    std::vector<u8> out(size);
    std::size_t src = 16;
    std::size_t dst = 0;
    const std::size_t n_in = data.size();
    while (dst < size) {
        if (src >= n_in) {
            throw FormatError("Yaz0 stream ends early");
        }
        const u8 code = data[src++];
        if (code == 0xFF && dst + 8 <= size && src + 8 <= n_in) {
            // Eight literals in a row
            std::memcpy(out.data() + dst, data.data() + src, 8);
            src += 8;
            dst += 8;
            continue;
        }
        for (u32 mask = 0x80; mask != 0 && dst < size; mask >>= 1) {
            if (code & mask) {
                if (src >= n_in) {
                    throw FormatError("Yaz0 stream ends early");
                }
                out[dst++] = data[src++];
                continue;
            }
            if (src + 2 > n_in) {
                throw FormatError("Yaz0 stream ends early");
            }
            const u8 b1 = data[src];
            const u8 b2 = data[src + 1];
            src += 2;
            const std::size_t dist = (static_cast<std::size_t>(b1 & 0x0F) << 8 | b2) + 1;
            std::size_t count = b1 >> 4;
            if (count == 0) {
                if (src >= n_in) {
                    throw FormatError("Yaz0 stream ends early");
                }
                count = static_cast<std::size_t>(data[src++]) + 0x12;
            } else {
                count += 2;
            }
            if (dist > dst) {
                throw FormatError("Yaz0 back-reference before start");
            }
            count = std::min(count, size - dst);
            const std::size_t from = dst - dist;
            for (std::size_t k = 0; k < count; ++k) {
                out[dst + k] = out[from + k];
            }
            dst += count;
        }
    }
    return out;
}

std::vector<u8> MaybeYaz0(std::vector<u8> data) {
    if (IsYaz0(data)) {
        return Yaz0Decompress(data);
    }
    return data;
}

// ---------------------------------------------------------------------------------------------
// SARC

Sarc::Sarc(std::vector<u8> data_) : data{MaybeYaz0(std::move(data_))} {
    if (data.size() < 8 || std::memcmp(data.data(), "SARC", 4) != 0) {
        throw FormatError("not SARC");
    }
    const bool little = data[6] == 0xFF && data[7] == 0xFE;
    const Bytes b{data, little};
    const std::size_t hdr_len = b.U16(4);
    const std::size_t data_off = b.U32(12);
    const std::size_t sfat = hdr_len;
    if (!b.Magic(sfat, "SFAT")) {
        throw FormatError("SARC without SFAT");
    }
    const std::size_t sfat_len = b.U16(sfat + 4);
    const std::size_t count = b.U16(sfat + 6);
    const std::size_t nodes = sfat + sfat_len;
    const std::size_t sfnt = nodes + count * 16;
    if (!b.Magic(sfnt, "SFNT")) {
        throw FormatError("SARC without SFNT");
    }
    const std::size_t names_off = sfnt + b.U16(sfnt + 4);
    for (std::size_t i = 0; i < count; ++i) {
        const u32 hash = b.U32(nodes + i * 16);
        const u32 attr = b.U32(nodes + i * 16 + 4);
        const std::size_t start = b.U32(nodes + i * 16 + 8);
        const std::size_t end = b.U32(nodes + i * 16 + 12);
        std::string name;
        if (attr >> 24) {
            name = b.CString(names_off + (attr & 0xFFFF) * 4);
        } else {
            char hex[16];
            std::snprintf(hex, sizeof(hex), "%08x", hash);
            name = hex;
        }
        if (files.find(name) == files.end()) {
            names.push_back(name);
        }
        files[name] = {data_off + start, data_off + end};
    }
}

bool Sarc::Contains(std::string_view name) const {
    return files.find(name) != files.end();
}

std::span<const u8> Sarc::Get(std::string_view name) const {
    const auto it = files.find(name);
    if (it == files.end()) {
        throw FormatError("no " + std::string{name} + " in the archive");
    }
    const auto [a, b] = it->second;
    const std::size_t end = std::min(b, data.size());
    if (a > end) {
        return {};
    }
    return {data.data() + a, end - a};
}

// ---------------------------------------------------------------------------------------------
// BYML

namespace {

class BymlReader {
public:
    BymlReader(std::span<const u8> data_, bool little_) : b{data_, little_} {}

    Json Load() {
        const u16 version = b.U16(2);
        const std::size_t keys_off = b.U32(4);
        const std::size_t strs_off = b.U32(8);
        const std::size_t root_off = version == 1 ? b.U32(16) : b.U32(12);
        if (keys_off) {
            keys = StringTable(keys_off);
        }
        if (strs_off) {
            strs = StringTable(strs_off);
        }
        if (!root_off) {
            return nullptr;
        }
        return Node(b.U8(root_off), root_off, 0);
    }

private:
    std::vector<std::string> StringTable(std::size_t off) const {
        if (b.U8(off) != 0xC2) {
            throw FormatError("BYML string table expected");
        }
        const std::size_t n = b.U24(off + 1);
        std::vector<std::string> out;
        out.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(b.CString(off + b.U32(off + 4 + 4 * i)));
        }
        return out;
    }

    Json Value(u8 type, std::size_t off, int depth) const {
        switch (type) {
        case 0xC0:
        case 0xC1:
            return Node(type, b.U32(off), depth + 1);
        case 0xA0: {
            const std::size_t index = b.U32(off);
            if (index >= strs.size()) {
                throw FormatError("BYML string index out of range");
            }
            return strs[index];
        }
        case 0xD0:
            return b.U32(off) != 0;
        case 0xD1:
            return b.S32(off);
        case 0xD2:
            return static_cast<double>(b.F32(off));
        case 0xD3:
            return b.U32(off);
        case 0xD4:
            return static_cast<s64>(b.U64(b.U32(off)));
        case 0xD5:
            return b.U64(b.U32(off));
        case 0xD6:
            return b.F64(b.U32(off));
        case 0xA1: {
            const std::size_t p = b.U32(off);
            // A stated length that runs past the end of the file is cut there, as a Python slice is
            // (Mario Kart 8 Deluxe's course_muunt.byaml has such a node).
            const std::size_t n = std::min<std::size_t>(b.U32(p), b.Size() - (p + 4));
            const u8* bytes = b.Ptr(p + 4, n);
            return Json::binary(std::vector<u8>(bytes, bytes + n));
        }
        case 0xA2: {
            // Binary with an alignment: size, alignment, then the data aligned to it
            const std::size_t p = b.U32(off);
            const std::size_t stated = b.U32(p);
            const std::size_t align = std::max<std::size_t>(1, b.U32(p + 4));
            const std::size_t start = std::min((p + 8 + align - 1) / align * align, b.Size());
            const std::size_t n = std::min(stated, b.Size() - start);
            const u8* bytes = b.Ptr(start, n);
            return Json::binary(std::vector<u8>(bytes, bytes + n));
        }
        case 0xFF:
            return nullptr;
        default: {
            char msg[48];
            std::snprintf(msg, sizeof(msg), "BYML node type 0x%02x", type);
            throw FormatError(msg);
        }
        }
    }

    Json Node(u8 type, std::size_t off, int depth) const {
        if (depth > 256) {
            throw FormatError("BYML nesting too deep");
        }
        if (b.U8(off) != type) {
            char msg[48];
            std::snprintf(msg, sizeof(msg), "BYML node mismatch at 0x%zx", off);
            throw FormatError(msg);
        }
        const std::size_t n = b.U24(off + 1);
        if (type == 0xC0) {
            Json out = Json::array();
            const std::size_t vals = off + 4 + ((n + 3) & ~std::size_t{3});
            for (std::size_t i = 0; i < n; ++i) {
                out.push_back(Value(b.U8(off + 4 + i), vals + 4 * i, depth));
            }
            return out;
        }
        if (type == 0xC1) {
            Json out = Json::object();
            std::size_t p = off + 4;
            for (std::size_t i = 0; i < n; ++i, p += 8) {
                const std::size_t k = b.U24(p);
                if (k >= keys.size()) {
                    throw FormatError("BYML key index out of range");
                }
                out[keys[k]] = Value(b.U8(p + 3), p + 4, depth);
            }
            return out;
        }
        char msg[48];
        std::snprintf(msg, sizeof(msg), "BYML container type 0x%02x", type);
        throw FormatError(msg);
    }

    Bytes b;
    std::vector<std::string> keys;
    std::vector<std::string> strs;
};

} // Anonymous namespace

Json BymlLoad(std::span<const u8> data) {
    std::vector<u8> plain;
    if (IsYaz0(data)) {
        plain = Yaz0Decompress(data);
        data = plain;
    }
    bool little;
    if (data.size() >= 2 && data[0] == 'B' && data[1] == 'Y') {
        little = false;
    } else if (data.size() >= 2 && data[0] == 'Y' && data[1] == 'B') {
        little = true;
    } else {
        throw FormatError("not BYML");
    }
    return BymlReader{data, little}.Load();
}

s64 JsonInt(const Json& value, s64 fallback) {
    if (value.is_number_integer()) {
        return value.get<s64>();
    }
    if (value.is_number_unsigned()) {
        return static_cast<s64>(value.get<u64>());
    }
    if (value.is_number_float()) {
        return static_cast<s64>(std::trunc(value.get<double>()));
    }
    if (value.is_boolean()) {
        return value.get<bool>() ? 1 : 0;
    }
    return fallback;
}

double JsonFloat(const Json& value, double fallback) {
    if (value.is_number()) {
        return value.get<double>();
    }
    if (value.is_boolean()) {
        return value.get<bool>() ? 1.0 : 0.0;
    }
    return fallback;
}

} // namespace CompanionAssets
