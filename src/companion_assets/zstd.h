// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Zstandard frames with the game's dictionaries (zstd.py): Tears of the Kingdom stores most of
// its files as "<name>.zs", compressed with one of the three dictionaries of
// Pack/ZsDic.pack.zs. Decoding goes through the zstd library JiNX links (externals).

#pragma once

#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace CompanionAssets::Zstd {

/// True when data starts with the zstd frame magic.
bool IsZstd(std::span<const u8> data);

/// Decompresses one or more frames, with a dictionary (raw content or a trained one; empty: none).
/// Throws FormatError("zstd: ...") as zstd.py does.
std::vector<u8> Decompress(std::span<const u8> data, std::span<const u8> dictionary = {});

/// The three dictionaries of Pack/ZsDic.pack.zs (a SARC, itself plain zstd), and the one a file's
/// name asks for, as the game's loader picks it: *.bcett.byml.zs -> bcett.byml.zsdic, *.pack.zs ->
/// pack.zsdic, anything else -> zs.zsdic. Safe to use from several threads.
class ZsDic {
public:
    explicit ZsDic(std::vector<u8> dic_pack);
    ~ZsDic();

    ZsDic(const ZsDic&) = delete;
    ZsDic& operator=(const ZsDic&) = delete;

    /// The dictionary name for a ".zs" file name.
    static std::string_view DictFor(std::string_view name);
    /// Decompresses the ".zs" file `name` (its RomFS path, with ".zs").
    std::vector<u8> Decompress(std::string_view name, std::span<const u8> data) const;

private:
    struct Dict;
    std::map<std::string, std::unique_ptr<Dict>, std::less<>> dicts;
};

} // namespace CompanionAssets::Zstd
