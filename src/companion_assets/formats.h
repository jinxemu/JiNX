// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Container formats of the game's RomFS: Yaz0, SARC and BYML (v1 to v7). Ported from the Wayfarer
// asset builder's formats.py; the behavior (errors included) follows it.

#pragma once

#include <cstring>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "common/common_types.h"

namespace CompanionAssets {

using Json = nlohmann::ordered_json;

/// A file that is not what the builder expects. The part that reads it fails with this message.
class FormatError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// Bounds-checked little/big-endian reads from a byte span.
class Bytes {
public:
    Bytes(std::span<const u8> data_, bool little_) : data{data_}, little{little_} {}

    std::size_t Size() const {
        return data.size();
    }
    const u8* Ptr(std::size_t offset, std::size_t count) const {
        Need(offset, count);
        return data.data() + offset;
    }
    u8 U8(std::size_t offset) const {
        Need(offset, 1);
        return data[offset];
    }
    u16 U16(std::size_t offset) const {
        return static_cast<u16>(Uint(offset, 2));
    }
    u32 U24(std::size_t offset) const {
        return static_cast<u32>(Uint(offset, 3));
    }
    u32 U32(std::size_t offset) const {
        return static_cast<u32>(Uint(offset, 4));
    }
    u64 U64(std::size_t offset) const {
        return Uint(offset, 8);
    }
    s32 S32(std::size_t offset) const {
        return static_cast<s32>(U32(offset));
    }
    f32 F32(std::size_t offset) const {
        const u32 bits = U32(offset);
        f32 value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    f64 F64(std::size_t offset) const {
        const u64 bits = U64(offset);
        f64 value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    bool Magic(std::size_t offset, std::string_view magic) const {
        return offset + magic.size() <= data.size() &&
               std::memcmp(data.data() + offset, magic.data(), magic.size()) == 0;
    }
    /// The NUL-terminated string at offset (UTF-8, invalid bytes replaced).
    std::string CString(std::size_t offset) const;

private:
    void Need(std::size_t offset, std::size_t count) const {
        if (offset > data.size() || count > data.size() - offset) {
            throw FormatError("read past the end of the data");
        }
    }
    u64 Uint(std::size_t offset, std::size_t count) const {
        Need(offset, count);
        u64 value = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const u64 byte = data[offset + (little ? count - 1 - i : i)];
            value = (value << 8) | byte;
        }
        return value;
    }

    std::span<const u8> data;
    bool little;
};

/// Decodes bytes as UTF-8 the way Python's decode("utf-8", "replace") does.
std::string Utf8Replace(std::span<const u8> bytes);

bool IsYaz0(std::span<const u8> data);
std::vector<u8> Yaz0Decompress(std::span<const u8> data);
/// The data itself, or its decompressed form when it is Yaz0.
std::vector<u8> MaybeYaz0(std::vector<u8> data);

/// A SARC archive (decompressed from Yaz0 when needed): member name -> bytes.
class Sarc {
public:
    explicit Sarc(std::vector<u8> data);

    const std::vector<std::string>& Names() const {
        return names;
    }
    bool Contains(std::string_view name) const;
    std::span<const u8> Get(std::string_view name) const;

private:
    std::vector<u8> data;
    std::vector<std::string> names;
    std::map<std::string, std::pair<std::size_t, std::size_t>, std::less<>> files;
};

/// A BYML document (either byte order, Yaz0 allowed) as JSON: dictionaries keep the file's key
/// order, s32/s64 are integers, u32/u64 unsigned integers, f32/f64 floats, binary values binary.
Json BymlLoad(std::span<const u8> data);

/// Python's int() of a JSON number (floats truncate); fallback for anything else.
s64 JsonInt(const Json& value, s64 fallback = 0);
/// Python's float() of a JSON number; fallback for anything else.
double JsonFloat(const Json& value, double fallback = 0.0);

} // namespace CompanionAssets
