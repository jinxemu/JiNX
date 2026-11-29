// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Removing what an earlier build left in a pyramid's folders. A pyramid's folders fill in place,
// so a build with other options (or of another game version) would leave old levels, cells and
// variants behind. When a part's build is complete, every file of its folders that the build did
// not produce goes, and the folders left empty.
//
// What a build produces is its final tile set: the tile positions of its layout (grid and options)
// that are not blank. Which positions are blank is found while building and kept, per unit of
// work, as a bit mask in the resume state, so a build stopped and resumed (in another process)
// knows its whole set without reading any tile.

#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "common/common_types.h"

namespace CompanionAssets {

/// One bit per tile position of a unit of work (set: the tile is written), kept as hex.
class TileMask {
public:
    explicit TileMask(std::size_t n = 0) : bits(n, false) {}

    void Set(std::size_t i) {
        if (i < bits.size()) {
            bits[i] = true;
        }
    }
    bool Get(std::size_t i) const {
        return i < bits.size() && bits[i];
    }
    std::size_t Size() const {
        return bits.size();
    }
    std::string Hex() const;
    /// nullopt when hex is not a mask of n bits.
    static std::optional<TileMask> FromHex(const std::string& hex, std::size_t n);

private:
    std::vector<bool> bits;
};

/// The tiles of one cell picture's pyramid (tiles_cells/<cell>_<s>/), relative to its folder,
/// in the order they are made: levels max_level..0 row by row (x, then y), then -1..vmin.
std::vector<std::string> CellVariantTiles(int max_level, int vmin);

/// Removes every file under out/folder whose path relative to out is not in keep (the folder's
/// meta.json is always kept), then the empty folders under it. Never goes outside out/folder.
/// Returns the number of files removed.
u64 PruneFolder(const std::filesystem::path& out, const std::string& folder,
                const std::set<std::string>& keep,
                const std::function<void(const std::string&)>& log = {});

} // namespace CompanionAssets
