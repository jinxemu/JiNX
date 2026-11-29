// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstring>

#include "companion_assets/image.h"

namespace CompanionAssets {

bool IsBlank(const Image& img) {
    for (std::size_t i = 3; i < img.data.size(); i += 4) {
        if (img.data[i] != 0) {
            return false;
        }
    }
    return true;
}

bool IsOpaque(const Image& img) {
    for (std::size_t i = 3; i < img.data.size(); i += 4) {
        if (img.data[i] != 255) {
            return false;
        }
    }
    return true;
}

Image Crop(const Image& img, int x, int y, int w, int h) {
    Image out(w, h);
    for (int r = 0; r < h; ++r) {
        std::memcpy(out.Row(r), img.Row(y + r) + static_cast<std::size_t>(x) * 4,
                    static_cast<std::size_t>(w) * 4);
    }
    return out;
}

void Paste(Image& dst, const Image& src, int x, int y) {
    const int x0 = std::max(0, x), y0 = std::max(0, y);
    const int x1 = std::min(dst.w, x + src.w), y1 = std::min(dst.h, y + src.h);
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (int yy = y0; yy < y1; ++yy) {
        std::memcpy(dst.Row(yy) + static_cast<std::size_t>(x0) * 4,
                    src.Row(yy - y) + static_cast<std::size_t>(x0 - x) * 4,
                    static_cast<std::size_t>(x1 - x0) * 4);
    }
}

void HalfInto(const u8* src, std::size_t src_stride, int w2, int h2, u8* dst,
              std::size_t dst_stride) {
    for (int y = 0; y < h2; ++y) {
        const u8* r0 = src + static_cast<std::size_t>(2 * y) * src_stride;
        const u8* r1 = r0 + src_stride;
        u8* o = dst + static_cast<std::size_t>(y) * dst_stride;
        for (int x = 0; x < w2; ++x) {
            for (int c = 0; c < 4; ++c) {
                const unsigned a = (r0[8 * x + c] + r0[8 * x + 4 + c]) >> 1;
                const unsigned b = (r1[8 * x + c] + r1[8 * x + 4 + c]) >> 1;
                o[4 * x + c] = static_cast<u8>((a + b + 1) >> 1);
            }
        }
    }
}

Image Half(const Image& img) {
    Image out(img.w / 2, img.h / 2);
    HalfInto(img.data.data(), static_cast<std::size_t>(img.w) * 4, out.w, out.h, out.data.data(),
             static_cast<std::size_t>(out.w) * 4);
    return out;
}

Image PremultipliedHalf(const Image& img) {
    Image out(img.w / 2, img.h / 2);
    const std::size_t s = static_cast<std::size_t>(img.w) * 4;
    for (int y = 0; y < out.h; ++y) {
        for (int x = 0; x < out.w; ++x) {
            const u8* rows[2] = {img.data.data() + 2 * y * s + 8 * static_cast<std::size_t>(x),
                                 img.data.data() + (2 * y + 1) * s + 8 * static_cast<std::size_t>(x)};
            u64 at = 0, r = 0, g = 0, b = 0;
            for (const u8* row : rows) {
                for (int k = 0; k < 8; k += 4) {
                    const u64 a = row[k + 3];
                    at += a;
                    r += row[k] * a;
                    g += row[k + 1] * a;
                    b += row[k + 2] * a;
                }
            }
            u8* o = out.Row(y) + static_cast<std::size_t>(x) * 4;
            if (at) {
                o[0] = static_cast<u8>((r + at / 2) / at);
                o[1] = static_cast<u8>((g + at / 2) / at);
                o[2] = static_cast<u8>((b + at / 2) / at);
                o[3] = static_cast<u8>((at + 2) / 4);
            }
        }
    }
    return out;
}

Image Resize(const Image& src, int w, int h) {
    if (w == src.w && h == src.h) {
        return src;
    }
    Image tmp;
    const Image* img = &src;
    while (img->w >= 2 * w && img->h >= 2 * h && img->w % 2 == 0 && img->h % 2 == 0) {
        tmp = PremultipliedHalf(*img);
        img = &tmp;
    }
    if (w == img->w && h == img->h) {
        return *img;
    }
    Image out(w, h);
    const u8* d = img->data.data();
    const int sw = img->w;
    // The same double operations in the same order as image.resize, so the results match.
    const double fx = static_cast<double>(img->w) / w;
    const double fy = static_cast<double>(img->h) / h;
    for (int y = 0; y < h; ++y) {
        const double y0 = y * fy, y1 = (y + 1) * fy;
        for (int x = 0; x < w; ++x) {
            const double x0 = x * fx, x1 = (x + 1) * fx;
            double at = 0.0, r = 0.0, g = 0.0, b = 0.0, area = 0.0;
            for (int yy = static_cast<int>(y0); yy < y1 && yy < img->h; ++yy) {
                const double wy = std::min(y1, static_cast<double>(yy + 1)) -
                                  std::max(y0, static_cast<double>(yy));
                for (int xx = static_cast<int>(x0); xx < x1 && xx < img->w; ++xx) {
                    const double wgt = wy * (std::min(x1, static_cast<double>(xx + 1)) -
                                             std::max(x0, static_cast<double>(xx)));
                    const std::size_t i = (static_cast<std::size_t>(yy) * sw + xx) * 4;
                    const double a = d[i + 3] * wgt;
                    at += a;
                    r += d[i] * a;
                    g += d[i + 1] * a;
                    b += d[i + 2] * a;
                    area += wgt;
                }
            }
            u8* o = out.Row(y) + static_cast<std::size_t>(x) * 4;
            if (at > 0) {
                o[0] = static_cast<u8>(std::min(255, static_cast<int>(r / at + 0.5)));
                o[1] = static_cast<u8>(std::min(255, static_cast<int>(g / at + 0.5)));
                o[2] = static_cast<u8>(std::min(255, static_cast<int>(b / at + 0.5)));
                o[3] = static_cast<u8>(std::min(255, static_cast<int>(at / area + 0.5)));
            }
        }
    }
    return out;
}

} // namespace CompanionAssets
