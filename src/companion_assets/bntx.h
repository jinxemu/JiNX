// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// BNTX textures: header parsing, Tegra X1 block-linear deswizzle and decoding to RGBA8 (bntx.py).
// BC1 to BC5 and BC7 decode through bc_decoder, ASTC (Tears of the Kingdom) through astc.h.

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "companion_assets/image.h"

namespace CompanionAssets::Bntx {

struct Texture {
    std::string name;
    int width = 0;
    int height = 0;
    u32 fmt = 0;
    std::vector<u64> mips; // offsets of the mip levels from the start of the BNTX
    int block_height_log2 = 0;
    int tile_mode = 0;
    u32 comp_sel = 0;
    u32 image_size = 0;
    int depth = 0;
    u32 array_length = 0;
    int dim = 0;

    std::shared_ptr<const std::vector<u8>> file; // the bytes holding the BNTX
    std::size_t base = 0;                        // where it starts in file

    /// "BC1", "R8G8B8A8_SRGB", ...
    std::string FormatName() const;
};

/// The textures of the BNTX starting at file[base].
std::vector<Texture> Parse(std::shared_ptr<const std::vector<u8>> file, std::size_t base = 0);
/// The textures of the first BNTX embedded anywhere in file (BFRES, SARC member...).
std::vector<Texture> Find(std::shared_ptr<const std::vector<u8>> file);

/// Block-linear (GOBs of 64 bytes x 8 rows) to linear rows. Units are pixels or 4x4 blocks.
std::vector<u8> Deswizzle(int width_units, int height_units, int bytes_per_unit, int block_height,
                          const u8* src, std::size_t src_size);

/// One mip level in linear form, ready to decode any part of it.
struct LinearMip {
    u32 fmt = 0;
    u32 comp_sel = 0;
    int w = 0, h = 0;   // pixels
    int uw = 0, uh = 0; // units (pixels, or blocks)
    int bpu = 0;        // bytes per unit
    bool block = false; // BCn or ASTC
    bool astc = false;
    int bw = 4, bh = 4; // the block's pixels
    std::vector<u8> lin;
};

/// Mip `mip` of layer `layer` deswizzled (or unpitched). Throws FormatError for formats that
/// cannot be decoded.
LinearMip RawMip(const Texture& tex, int mip = 0, int layer = 0);

/// Pixels x0..x0+w-1, y0..y0+h-1 of a mip as RGBA8, component selection applied: the same
/// pixels as that part of bntx.decode.
Image DecodeRegion(const LinearMip& mip, int x0, int y0, int w, int h);
/// The whole mip (bntx.decode).
Image Decode(const LinearMip& mip);

} // namespace CompanionAssets::Bntx
