// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// RGBA8 images and the few operations the builder needs. The arithmetic of every operation is
// the one of image.py, so the pixels match the Python builder's exactly.

#pragma once

#include <vector>

#include "common/common_types.h"

namespace CompanionAssets {

struct Image {
    Image() = default;
    Image(int w_, int h_) : w{w_}, h{h_}, data(static_cast<std::size_t>(w_) * h_ * 4) {}

    u8* Row(int y) {
        return data.data() + static_cast<std::size_t>(y) * w * 4;
    }
    const u8* Row(int y) const {
        return data.data() + static_cast<std::size_t>(y) * w * 4;
    }
    bool Empty() const {
        return w == 0 || h == 0;
    }

    int w = 0;
    int h = 0;
    std::vector<u8> data; // rows top to bottom, 4 bytes per pixel
};

/// True when every pixel is fully transparent.
bool IsBlank(const Image& img);
/// True when every pixel is fully opaque.
bool IsOpaque(const Image& img);

Image Crop(const Image& img, int x, int y, int w, int h);
/// Copies src at (x, y), clipped to dst (no blending).
void Paste(Image& dst, const Image& src, int x, int y);

/// 2x box downscale (odd sizes lose the last row/column): per byte, the floor average of each
/// horizontal pair, then the ceiling average of the two rows (image.half).
Image Half(const Image& img);
/// Half() of the (2 * w2) x (2 * h2) pixels at src, written as w2 x h2 pixels at dst.
void HalfInto(const u8* src, std::size_t src_stride, int w2, int h2, u8* dst,
              std::size_t dst_stride);
/// 2x downscale that weighs color by alpha (image.premultiplied_half).
Image PremultipliedHalf(const Image& img);
/// Area-average resize with alpha weighting, nearest when upscaling (image.resize).
Image Resize(const Image& img, int w, int h);

} // namespace CompanionAssets
