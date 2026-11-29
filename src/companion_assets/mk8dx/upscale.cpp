// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The course map picture at a larger size with crisp edges: see mk8dx.h (CrispUpscale).
//
// The game's map pictures are small (480 or 512 px, BC3), so their edges are 4 x 4 block steps once
// they are enlarged. The pictures have the course's road (opaque, light) and, around it, a soft dark
// glow whose alpha falls from the road outward over about ten pixels. They are enlarged in parts:
//  - the road: the opaque source pixels. Their color is carried a few pixels outward and filtered
//    with Catmull-Rom (bicubic); the filtered road indicator at one half is the outline at the large
//    size, and a signed distance field of that mask (exact Euclidean distance in output pixels, a
//    little smoothed) gives the edge alpha, a smoothstep over 1.5 output pixels: an anti-aliased curve;
//  - the glow: the source's own alpha and color of the pixels that are not road (the road pixels
//    take their neighbors' values for the filter), premultiplied, bicubic filtered; it is smooth
//    because the source's is, and it does not touch the edge, which comes from the distance field.
// The result is the edge over the glow: alpha = edge + (1 - edge) * glow. Inside the outline the alpha
// is 255 and far outside it is the glow's, which is the source's.
// Float arithmetic in a fixed order: the same input gives the same bytes.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>

#include "companion_assets/mk8dx/mk8dx.h"

namespace CompanionAssets::Mk8dx {

namespace {

constexpr float Inf = 1e20f;
// Road pixels of the source: this opaque or more (the pixels along its edge are mixed with the
// glow's color and would show as dashes along the outline)
constexpr int OpaqueAlpha = 250;
// The outline's anti-aliasing: alpha runs from 0 to 1 over this many output pixels, centered on it
constexpr float EdgeWidth = 1.5f;

struct Taps {
    int first = 0; // source index of the first of four taps
    std::array<float, 4> w{};
};

// Catmull-Rom taps for each output pixel of a `factor` times larger line of n source pixels
std::vector<Taps> MakeTaps(int n, int factor) {
    std::vector<Taps> out(static_cast<std::size_t>(n) * factor);
    for (std::size_t o = 0; o < out.size(); ++o) {
        const float pos = (static_cast<float>(o) + 0.5f) / static_cast<float>(factor) - 0.5f;
        const float base = std::floor(pos);
        const float f = pos - base;
        const float f2 = f * f, f3 = f2 * f;
        out[o].first = static_cast<int>(base) - 1;
        out[o].w = {-0.5f * f3 + f2 - 0.5f * f, 1.5f * f3 - 2.5f * f2 + 1.0f,
                    -1.5f * f3 + 2.0f * f2 + 0.5f * f, 0.5f * f3 - 0.5f * f2};
    }
    return out;
}

int Clamp(int v, int n) {
    return v < 0 ? 0 : (v >= n ? n - 1 : v);
}

// Felzenszwalb's squared distance transform of one line: d[q] = min over p of (q - p)^2 + f[p]
void Edt1d(const float* f, int n, float* d, int* v, float* z) {
    int k = 0;
    v[0] = 0;
    z[0] = -Inf;
    z[1] = Inf;
    for (int q = 1; q < n; ++q) {
        float s;
        while (true) {
            const int p = v[k];
            s = ((f[q] + static_cast<float>(q) * q) - (f[p] + static_cast<float>(p) * p)) /
                (2.0f * static_cast<float>(q - p));
            if (s <= z[k]) {
                --k; // z[0] is -Inf, so k stays at 0 or more
            } else {
                break;
            }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = Inf;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < static_cast<float>(q)) {
            ++k;
        }
        const float dx = static_cast<float>(q - v[k]);
        d[q] = dx * dx + f[v[k]];
    }
}

// Squared distance of every pixel to the nearest pixel where `feature` is true (Inf when none)
void Edt2d(const std::vector<u8>& mask, u8 feature, int w, int h, std::vector<float>& out) {
    out.assign(static_cast<std::size_t>(w) * h, 0.0f);
    const int n = std::max(w, h);
    std::vector<float> line(static_cast<std::size_t>(n)), res(static_cast<std::size_t>(n)),
        z(static_cast<std::size_t>(n) + 1);
    std::vector<int> v(static_cast<std::size_t>(n));
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            line[static_cast<std::size_t>(y)] = mask[static_cast<std::size_t>(y) * w + x] == feature ? 0.0f : Inf;
        }
        Edt1d(line.data(), h, res.data(), v.data(), z.data());
        for (int y = 0; y < h; ++y) {
            out[static_cast<std::size_t>(y) * w + x] = res[static_cast<std::size_t>(y)];
        }
    }
    for (int y = 0; y < h; ++y) {
        Edt1d(out.data() + static_cast<std::size_t>(y) * w, w, res.data(), v.data(), z.data());
        std::copy(res.begin(), res.begin() + w, out.begin() + static_cast<std::ptrdiff_t>(y) * w);
    }
}

// The smoothing of the distance field: three box blurs of width 2 * SmoothRadius + 1, sigma 8.5 pixels
constexpr int SmoothRadius = 8;

// A box blur of width 2 * radius + 1 along rows, then along columns; the edges repeat the last value
void BoxBlur(std::vector<float>& field, int w, int h, int radius) {
    const float scale = 1.0f / static_cast<float>(2 * radius + 1);
    const int n = std::max(w, h);
    std::vector<float> line(static_cast<std::size_t>(n));
    for (int y = 0; y < h; ++y) {
        float* row = field.data() + static_cast<std::size_t>(y) * w;
        float sum = 0;
        for (int t = -radius; t <= radius; ++t) {
            sum += row[Clamp(t, w)];
        }
        for (int x = 0; x < w; ++x) {
            line[static_cast<std::size_t>(x)] = sum * scale;
            sum += row[Clamp(x + radius + 1, w)] - row[Clamp(x - radius, w)];
        }
        std::copy(line.begin(), line.begin() + w, row);
    }
    for (int x = 0; x < w; ++x) {
        float* col = field.data() + x;
        const auto at = [&](int y) { return col[static_cast<std::size_t>(Clamp(y, h)) * w]; };
        float sum = 0;
        for (int t = -radius; t <= radius; ++t) {
            sum += at(t);
        }
        for (int y = 0; y < h; ++y) {
            line[static_cast<std::size_t>(y)] = sum * scale;
            sum += at(y + radius + 1) - at(y - radius);
        }
        for (int y = 0; y < h; ++y) {
            col[static_cast<std::size_t>(y) * w] = line[static_cast<std::size_t>(y)];
        }
    }
}

float SmoothStep(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // Anonymous namespace

Image CrispUpscale(const Image& src, int factor) {
    if (factor < 1 || src.Empty()) {
        return src;
    }
    const int w = src.w, h = src.h, ow = w * factor, oh = h * factor;
    const std::size_t sn = static_cast<std::size_t>(w) * h;
    // Planes of the source: the road color (R, G, B), the road indicator, the glow's premultiplied
    // color (R, G, B) and its alpha (0..1)
    constexpr int Planes = 8;
    std::array<std::vector<float>, Planes> plane;
    for (auto& p : plane) {
        p.assign(sn, 0.0f);
    }
    std::vector<u8> road_set(sn), glow_set(sn);
    for (std::size_t i = 0; i < sn; ++i) {
        const u8* px = src.data.data() + 4 * i;
        road_set[i] = px[3] >= OpaqueAlpha ? 1 : 0;
        glow_set[i] = road_set[i] ? 0 : 1;
        const float a = static_cast<float>(px[3]) / 255.0f;
        for (int c = 0; c < 3; ++c) {
            if (road_set[i]) {
                plane[static_cast<std::size_t>(c)][i] = static_cast<float>(px[c]);
            } else {
                plane[static_cast<std::size_t>(4 + c)][i] = static_cast<float>(px[c]) * a;
            }
        }
        plane[3][i] = static_cast<float>(road_set[i]);
        plane[7][i] = road_set[i] ? 0.0f : a;
    }
    // Carry the road color outward (4 passes) and the glow inward (3 passes) by averaging the
    // neighbors that have a value
    const auto spread = [&](std::vector<u8>& has, int first_plane, int count, int passes) {
        for (int pass = 0; pass < passes; ++pass) {
            std::vector<u8> next = has;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = static_cast<std::size_t>(y) * w + x;
                    if (has[i]) {
                        continue;
                    }
                    float sum[4] = {0, 0, 0, 0};
                    int n = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int xx = x + dx, yy = y + dy;
                            if (xx < 0 || yy < 0 || xx >= w || yy >= h) {
                                continue;
                            }
                            const std::size_t j = static_cast<std::size_t>(yy) * w + xx;
                            if (has[j]) {
                                for (int c = 0; c < count; ++c) {
                                    sum[c] += plane[static_cast<std::size_t>(first_plane + c)][j];
                                }
                                ++n;
                            }
                        }
                    }
                    if (n > 0) {
                        for (int c = 0; c < count; ++c) {
                            plane[static_cast<std::size_t>(first_plane + c)][i] = sum[c] / static_cast<float>(n);
                        }
                        next[i] = 1;
                    }
                }
            }
            has = std::move(next);
        }
    };
    {
        std::vector<u8> has = road_set;
        spread(has, 0, 3, 4);
        has = glow_set;
        spread(has, 4, 4, 3);
    }
    // The glow next to the road follows the road's pixel staircase (a different value on each step); a
    // small Gaussian blur of the glow planes (sigma 1.5 source pixels) takes that out before it is
    // enlarged, and leaves its slow fall away from the road
    {
        constexpr int Radius = 4;
        std::array<float, 2 * Radius + 1> k{};
        float total = 0;
        for (int t = -Radius; t <= Radius; ++t) {
            k[static_cast<std::size_t>(t + Radius)] = std::exp(-static_cast<float>(t * t) / (2.0f * 1.5f * 1.5f));
            total += k[static_cast<std::size_t>(t + Radius)];
        }
        for (auto& v : k) {
            v /= total;
        }
        std::vector<float> tmp(sn);
        for (int c = 4; c < 8; ++c) {
            auto& f = plane[static_cast<std::size_t>(c)];
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    float sum = 0;
                    for (int t = -Radius; t <= Radius; ++t) {
                        sum += k[static_cast<std::size_t>(t + Radius)] * f[static_cast<std::size_t>(y) * w + Clamp(x + t, w)];
                    }
                    tmp[static_cast<std::size_t>(y) * w + x] = sum;
                }
            }
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    float sum = 0;
                    for (int t = -Radius; t <= Radius; ++t) {
                        sum += k[static_cast<std::size_t>(t + Radius)] * tmp[static_cast<std::size_t>(Clamp(y + t, h)) * w + x];
                    }
                    f[static_cast<std::size_t>(y) * w + x] = sum;
                }
            }
        }
    }
    const auto xt = MakeTaps(w, factor);
    const auto yt = MakeTaps(h, factor);
    // Horizontal pass: h rows of ow
    std::array<std::vector<float>, Planes> wide;
    for (int c = 0; c < Planes; ++c) {
        wide[static_cast<std::size_t>(c)].resize(static_cast<std::size_t>(ow) * h);
        for (int y = 0; y < h; ++y) {
            const float* row = plane[static_cast<std::size_t>(c)].data() + static_cast<std::size_t>(y) * w;
            float* dst = wide[static_cast<std::size_t>(c)].data() + static_cast<std::size_t>(y) * ow;
            for (int x = 0; x < ow; ++x) {
                const auto& t = xt[static_cast<std::size_t>(x)];
                float sum = 0;
                for (int k = 0; k < 4; ++k) {
                    sum += t.w[static_cast<std::size_t>(k)] * row[Clamp(t.first + k, w)];
                }
                dst[x] = sum;
            }
        }
    }
    plane = {};
    // Vertical pass, a row of the result at a time: road color, outline mask, glow
    Image out(ow, oh);
    std::vector<u8> mask(static_cast<std::size_t>(ow) * oh);
    std::vector<float> glow_alpha(mask.size());
    std::vector<u8> glow_rgb(mask.size() * 3);
    for (int y = 0; y < oh; ++y) {
        const auto& t = yt[static_cast<std::size_t>(y)];
        int rows[4];
        for (int k = 0; k < 4; ++k) {
            rows[k] = Clamp(t.first + k, h);
        }
        u8* o = out.Row(y);
        for (int x = 0; x < ow; ++x) {
            float v[Planes];
            for (int c = 0; c < Planes; ++c) {
                const float* base = wide[static_cast<std::size_t>(c)].data();
                float sum = 0;
                for (int k = 0; k < 4; ++k) {
                    sum += t.w[static_cast<std::size_t>(k)] * base[static_cast<std::size_t>(rows[k]) * ow + x];
                }
                v[c] = sum;
            }
            const std::size_t i = static_cast<std::size_t>(y) * ow + x;
            for (int c = 0; c < 3; ++c) {
                o[4 * x + c] = static_cast<u8>(std::clamp(v[c], 0.0f, 255.0f) + 0.5f);
            }
            mask[i] = v[3] >= 0.5f ? 1 : 0;
            const float g = std::clamp(v[7], 0.0f, 1.0f);
            glow_alpha[i] = g;
            for (int c = 0; c < 3; ++c) {
                glow_rgb[3 * i + static_cast<std::size_t>(c)] =
                    static_cast<u8>((g > 1e-4f ? std::clamp(v[4 + c] / g, 0.0f, 255.0f) : 0.0f) + 0.5f);
            }
        }
    }
    wide = {};
    // Signed distance to the outline in output pixels (positive inside; the outline lies half a
    // pixel from the centers of the nearest pixels on either side)
    std::vector<float> dist;
    std::vector<float> signed_d(mask.size());
    Edt2d(mask, 0, ow, oh, dist);
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i]) {
            signed_d[i] = std::sqrt(dist[i]) - 0.5f;
        }
    }
    Edt2d(mask, 1, ow, oh, dist);
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (!mask[i]) {
            signed_d[i] = -(std::sqrt(dist[i]) - 0.5f);
        }
    }
    // The outline of the source's road follows its 4 x 4 pixel blocks (the game's alpha is block
    // coded), so the distance field has a sawtooth along an edge with the period of a block, 16 output
    // pixels. Smoothing the field with a Gaussian of sigma about 2 source pixels (three box blurs, each
    // 17 wide, per axis) takes the sawtooth out (a straight or gently curved edge keeps its position;
    // a corner is rounded by about that much).
    for (int pass = 0; pass < 3; ++pass) {
        BoxBlur(signed_d, ow, oh, SmoothRadius);
    }
    for (std::size_t i = 0; i < mask.size(); ++i) {
        const float edge = SmoothStep(signed_d[i] / EdgeWidth + 0.5f);
        const float glow = glow_alpha[i];
        const float alpha = edge + (1.0f - edge) * glow;
        u8* px = out.data.data() + 4 * i;
        if (alpha > 0.0f && edge < 1.0f) {
            for (int c = 0; c < 3; ++c) {
                const float color = (edge * px[c] + (1.0f - edge) * glow * glow_rgb[3 * i + static_cast<std::size_t>(c)]) / alpha;
                px[c] = static_cast<u8>(std::clamp(color, 0.0f, 255.0f) + 0.5f);
            }
        }
        px[3] = static_cast<u8>(alpha * 255.0f + 0.5f);
    }
    return out;
}

} // namespace CompanionAssets::Mk8dx
