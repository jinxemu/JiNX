// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "companion_assets/bffnt.h"
#include "companion_assets/bntx.h"
#include "companion_assets/formats.h"
#include "companion_assets/pymath.h"

namespace CompanionAssets::Bffnt {

namespace {

bool MagicAt(std::span<const u8> d, std::size_t p, const char* magic) {
    return p + 4 <= d.size() && std::memcmp(d.data() + p, magic, 4) == 0;
}

// The unorm BC4 channel of bcn._alpha_block for one 8-byte block.
void Bc4Block(const u8* block, u8* out) {
    const int a0 = block[0], a1 = block[1];
    std::array<int, 8> pal{a0, a1, 0, 0, 0, 0, 0, 0};
    if (a0 > a1) {
        for (int i = 1; i <= 6; ++i) {
            pal[static_cast<std::size_t>(i + 1)] = ((7 - i) * a0 + i * a1) / 7;
        }
    } else {
        for (int i = 1; i <= 4; ++i) {
            pal[static_cast<std::size_t>(i + 1)] = ((5 - i) * a0 + i * a1) / 5;
        }
        pal[6] = 0;
        pal[7] = 255;
    }
    u64 bits = 0;
    for (int i = 0; i < 6; ++i) {
        bits |= static_cast<u64>(block[2 + i]) << (8 * i);
    }
    for (int i = 0; i < 16; ++i) {
        out[i] = static_cast<u8>(pal[(bits >> (3 * i)) & 7]);
    }
}

int InkWidth(const std::vector<u8>& cov, int sw, int sh, int x0, int y0, int cw, int ch) {
    int lo = 999, hi = -1;
    for (int y = 0; y < ch; ++y) {
        const long long yy = (y0 + y) % sh;
        const auto [a, b] = PySlice(yy * sw + x0, yy * sw + x0 + cw, cov.size());
        for (std::size_t i = a; i < b; ++i) {
            if (cov[i] > 96) {
                const int k = static_cast<int>(i - a);
                lo = std::min(lo, k);
                hi = std::max(hi, k);
            }
        }
    }
    return hi >= 0 ? hi - lo + 1 : 0;
}

// ---------------------------------------------------------------------------------------------
// TrueType writer

void Put16(std::vector<u8>& o, long long v) {
    const auto u = static_cast<u16>(v);
    o.push_back(static_cast<u8>(u >> 8));
    o.push_back(static_cast<u8>(u));
}

void Put32(std::vector<u8>& o, long long v) {
    const auto u = static_cast<u32>(v);
    o.push_back(static_cast<u8>(u >> 24));
    o.push_back(static_cast<u8>(u >> 16));
    o.push_back(static_cast<u8>(u >> 8));
    o.push_back(static_cast<u8>(u));
}

void Put64(std::vector<u8>& o, long long v) {
    Put32(o, static_cast<long long>(static_cast<u64>(v) >> 32));
    Put32(o, v);
}

void Pad4(std::vector<u8>& o) {
    while (o.size() % 4) {
        o.push_back(0);
    }
}

void Append(std::vector<u8>& o, const std::vector<u8>& b) {
    o.insert(o.end(), b.begin(), b.end());
}

u32 Checksum(std::vector<u8> b) {
    Pad4(b);
    u32 sum = 0;
    for (std::size_t i = 0; i < b.size(); i += 4) {
        sum += static_cast<u32>(b[i]) << 24 | static_cast<u32>(b[i + 1]) << 16 |
               static_cast<u32>(b[i + 2]) << 8 | b[i + 3];
    }
    return sum;
}

int BitLength(long long v) {
    int n = 0;
    for (; v > 0; v >>= 1) {
        ++n;
    }
    return n;
}

struct Bbox {
    int xmin = 0, ymin = 0, xmax = 0, ymax = 0;
};

// _glyf: glyf bytes and bbox of straight-line contours (y up)
std::vector<u8> GlyfData(const std::vector<Contour>& contours, Bbox& bb) {
    std::vector<u8> out;
    bb = {};
    if (contours.empty()) {
        return out;
    }
    bb = {std::numeric_limits<int>::max(), std::numeric_limits<int>::max(),
          std::numeric_limits<int>::min(), std::numeric_limits<int>::min()};
    for (const auto& c : contours) {
        for (const auto& [x, y] : c) {
            bb.xmin = std::min(bb.xmin, x);
            bb.ymin = std::min(bb.ymin, y);
            bb.xmax = std::max(bb.xmax, x);
            bb.ymax = std::max(bb.ymax, y);
        }
    }
    Put16(out, static_cast<long long>(contours.size()));
    Put16(out, bb.xmin);
    Put16(out, bb.ymin);
    Put16(out, bb.xmax);
    Put16(out, bb.ymax);
    long long n = 0;
    for (const auto& c : contours) {
        n += static_cast<long long>(c.size());
        Put16(out, n - 1);
    }
    Put16(out, 0);
    std::vector<u8> flags, xd, yd;
    int px = 0, py = 0;
    for (const auto& c : contours) {
        for (const auto& [x, y] : c) {
            const int dx = x - px, dy = y - py;
            px = x;
            py = y;
            u8 f = 0x01;
            if (dx == 0) {
                f |= 0x10;
            } else if (dx >= -255 && dx <= 255) {
                f |= 0x02 | (dx > 0 ? 0x10 : 0);
                xd.push_back(static_cast<u8>(std::abs(dx)));
            } else {
                Put16(xd, dx);
            }
            if (dy == 0) {
                f |= 0x20;
            } else if (dy >= -255 && dy <= 255) {
                f |= 0x04 | (dy > 0 ? 0x20 : 0);
                yd.push_back(static_cast<u8>(std::abs(dy)));
            } else {
                Put16(yd, dy);
            }
            flags.push_back(f);
        }
    }
    Append(out, flags);
    Append(out, xd);
    Append(out, yd);
    Pad4(out);
    return out;
}

void PutUtf16Be(std::vector<u8>& o, const std::string& s) {
    // the names are ASCII (the family and style)
    for (const char ch : s) {
        o.push_back(0);
        o.push_back(static_cast<u8>(ch));
    }
}

// An insertion-ordered map of edge -> edge with Python dict semantics for the tracer
struct EdgeMap {
    struct Entry {
        u32 key;
        u32 value;
        bool alive;
    };
    std::vector<Entry> entries;
    std::unordered_map<u32, std::size_t> index;
    std::size_t first = 0;
    std::size_t live = 0;

    void Set(u32 key, u32 value) {
        const auto it = index.find(key);
        if (it != index.end() && entries[it->second].alive) {
            entries[it->second].value = value;
            return;
        }
        index[key] = entries.size();
        entries.push_back({key, value, true});
        ++live;
    }
    bool Contains(u32 key) const {
        const auto it = index.find(key);
        return it != index.end() && entries[it->second].alive;
    }
    u32 Pop(u32 key) {
        auto& e = entries[index.at(key)];
        e.alive = false;
        --live;
        return e.value;
    }
    Entry& Front() {
        while (!entries[first].alive) {
            ++first;
        }
        return entries[first];
    }
};

} // Anonymous namespace

Font::Font(std::vector<u8> data) : d{std::move(data)} {
    if (!MagicAt(d, 0, "FFNT")) {
        throw FormatError("not BFFNT");
    }
    const Bytes b{d, true};
    const std::size_t hs = b.U16(6);
    const std::size_t nblocks = b.U16(0x10);
    std::size_t p = hs;
    for (std::size_t i = 0; i < nblocks; ++i) {
        const std::size_t size = b.U32(p + 4);
        if (MagicAt(d, p, "FINF")) {
            height = b.U8(p + 9);
            width = b.U8(p + 10);
            ascent = b.U8(p + 11);
            linefeed = b.U16(p + 12);
            default_width = {static_cast<s8>(b.U8(p + 16)), b.U8(p + 17), b.U8(p + 18)};
            b.U8(p + 19);
        } else if (MagicAt(d, p, "TGLP")) {
            cw = b.U8(p + 8);
            ch = b.U8(p + 9);
            nsheets = b.U8(p + 10);
            sheet_size = b.U32(p + 12);
            baseline = b.U16(p + 16);
            fmt = b.U16(p + 18);
            cpr = b.U16(p + 20);
            cpc = b.U16(p + 22);
            sw = b.U16(p + 24);
            sh = b.U16(p + 26);
            sheet_off = b.U32(p + 28);
            has_tglp = true;
        } else if (MagicAt(d, p, "CWDH")) {
            const int s = b.U16(p + 8), e = b.U16(p + 10);
            for (int k = 0; k < e - s + 1; ++k) {
                const std::size_t at = p + 16 + 3 * static_cast<std::size_t>(k);
                widths[s + k] = {static_cast<s8>(b.U8(at)), b.U8(at + 1), b.U8(at + 2)};
            }
        } else if (MagicAt(d, p, "CMAP")) {
            const u32 lo = b.U32(p + 8), hi = b.U32(p + 12);
            const int method = b.U16(p + 16);
            std::size_t q = p + 8 + 16;
            if (method == 0) {
                const int first = b.U16(q);
                for (u64 c = lo; c <= hi; ++c) {
                    cmap[static_cast<u32>(c)] = first + static_cast<int>(c - lo);
                }
            } else if (method == 1) {
                for (u64 c = lo; c <= hi; ++c) {
                    const int g = b.U16(q + 2 * (c - lo));
                    if (g != 0xFFFF) {
                        cmap[static_cast<u32>(c)] = g;
                    }
                }
            } else if (method == 2) {
                const std::size_t n = b.U16(q);
                q += 4;
                for (std::size_t k = 0; k < n; ++k) {
                    const u32 c = b.U32(q + 8 * k);
                    const int g = b.U16(q + 8 * k + 4);
                    if (g != 0xFFFF) {
                        cmap[c] = g;
                    }
                }
            }
        }
        if (size == 0) {
            break;
        }
        p += size;
    }
    if (!has_tglp) {
        throw FormatError("BFFNT without TGLP");
    }
}

std::array<int, 3> Font::Width(int glyph) const {
    const auto it = widths.find(glyph);
    return it != widths.end() ? it->second : default_width;
}

std::vector<u8> Font::Sheet(int s, int shift_gobs) const {
    if ((fmt & 0x3FFF) != 0x0C) {
        char msg[64];
        std::snprintf(msg, sizeof(msg), "font sheet format 0x%x not supported", fmt);
        throw FormatError(msg);
    }
    if (sw % 4 || sh % 4) {
        throw FormatError("image size mismatch");
    }
    const int bw = sw / 4, bh = sh / 4;
    const std::size_t n = static_cast<std::size_t>(bw) * bh * 8;
    const long long start = static_cast<long long>(sheet_off) + shift_gobs * 512LL +
                            static_cast<long long>(s) * static_cast<long long>(n);
    const auto [a, e] = PySlice(start, start + static_cast<long long>(n), d.size());
    std::vector<u8> raw(n);
    std::copy(d.begin() + static_cast<std::ptrdiff_t>(a),
              d.begin() + static_cast<std::ptrdiff_t>(e), raw.begin());
    const auto lin = Bntx::Deswizzle(bw, bh, 8, 16, raw.data(), raw.size());
    // BC4 to one byte per pixel, the sheet upside down
    std::vector<u8> cov(static_cast<std::size_t>(sw) * sh);
    std::array<u8, 16> px{};
    for (int by = 0; by < bh; ++by) {
        for (int bx = 0; bx < bw; ++bx) {
            Bc4Block(lin.data() + (static_cast<std::size_t>(by) * bw + bx) * 8, px.data());
            for (int y = 0; y < 4; ++y) {
                const int row = sh - 1 - (by * 4 + y);
                std::memcpy(cov.data() + static_cast<std::size_t>(row) * sw + bx * 4,
                            px.data() + y * 4, 4);
            }
        }
    }
    return cov;
}

LayoutGuess FindLayout(const Font& font, int pitch) {
    if (font.cpr == 0) {
        throw FormatError("integer division or modulo by zero");
    }
    const int pitch_x = pitch > 0 ? pitch : font.sw / font.cpr;
    std::vector<int> want;
    for (int i = 0; i < 2 * font.cpr; ++i) {
        want.push_back(font.Width(i)[1]);
    }
    std::vector<int> order{8, 0};
    for (int i = 1; i <= 16; ++i) {
        for (const int j : {i, -i}) {
            if (j != 8) {
                order.push_back(j);
            }
        }
    }
    bool have = false;
    LayoutGuess best{};
    for (const int k : order) {
        const auto cov = font.Sheet(0, k);
        for (int y0 = 0; y0 < 4; ++y0) {
            int score = 0;
            for (int i = 0; i < 2 * font.cpr; ++i) {
                const int got = InkWidth(cov, font.sw, font.sh, (i % font.cpr) * pitch_x,
                                         y0 + (i / font.cpr) * (font.ch + 1), font.cw, font.ch);
                score += std::abs(got - want[static_cast<std::size_t>(i)]);
            }
            if (!have || score < best.mismatch) {
                best = {k, y0, score};
                have = true;
            }
        }
        if (best.mismatch <= font.cpr) {
            break;
        }
    }
    return best;
}

std::vector<Poly> TraceCoverage(const std::vector<u8>& cov, int w, int h, int iso) {
    const int W = w + 2, H = h + 2;
    const auto v = [&](int x, int y) -> int {
        x -= 1;
        y -= 1;
        return (x >= 0 && x < w && y >= 0 && y < h) ? cov[static_cast<std::size_t>(y) * w + x] : 0;
    };
    // an edge: kind (0 "h", 1 "v"), x, y
    const auto key = [](u32 kind, int x, int y) {
        return kind << 30 | static_cast<u32>(x) << 15 | static_cast<u32>(y);
    };
    EdgeMap nxt;
    for (int y = 0; y < H - 1; ++y) {
        for (int x = 0; x < W - 1; ++x) {
            const std::array<bool, 4> ins{v(x, y) >= iso, v(x + 1, y) >= iso,
                                          v(x + 1, y + 1) >= iso, v(x, y + 1) >= iso};
            const bool all = ins[0] && ins[1] && ins[2] && ins[3];
            const bool any = ins[0] || ins[1] || ins[2] || ins[3];
            if (all || !any) {
                continue;
            }
            // top, right, bottom, left
            const std::array<u32, 4> edges{key(0, x, y), key(1, x + 1, y), key(0, x, y + 1),
                                           key(1, x, y)};
            std::vector<int> enters, exits;
            for (int k = 0; k < 4; ++k) {
                const bool a = ins[static_cast<std::size_t>(k)];
                const bool b = ins[static_cast<std::size_t>((k + 1) % 4)];
                if (!a && b) {
                    enters.push_back(k);
                } else if (a && !b) {
                    exits.push_back(k);
                }
            }
            for (const int en : enters) {
                // the first exit after en, going clockwise
                int ex = exits.front();
                for (const int e : exits) {
                    if (((e - en) % 4 + 4) % 4 < ((ex - en) % 4 + 4) % 4) {
                        ex = e;
                    }
                }
                nxt.Set(edges[static_cast<std::size_t>(ex)], edges[static_cast<std::size_t>(en)]);
            }
        }
    }
    const auto point = [&](u32 e) -> Point {
        const u32 kind = e >> 30;
        const int x = static_cast<int>((e >> 15) & 0x7FFF);
        const int y = static_cast<int>(e & 0x7FFF);
        if (kind == 0) {
            const int a = v(x, y), b = v(x + 1, y);
            const double t = static_cast<double>(iso - a) / static_cast<double>(b - a);
            return {x + t - 0.5, y - 0.5};
        }
        const int a = v(x, y), b = v(x, y + 1);
        const double t = static_cast<double>(iso - a) / static_cast<double>(b - a);
        return {x - 0.5, y + t - 0.5};
    };
    std::vector<Poly> contours;
    while (nxt.live > 0) {
        auto& front = nxt.Front();
        const u32 start = front.key;
        u32 cur = front.value;
        front.alive = false;
        --nxt.live;
        std::vector<u32> loop{start};
        while (cur != start && nxt.Contains(cur)) {
            loop.push_back(cur);
            cur = nxt.Pop(cur);
        }
        if (loop.size() >= 3) {
            Poly p;
            p.reserve(loop.size());
            for (const u32 e : loop) {
                p.push_back(point(e));
            }
            contours.push_back(std::move(p));
        }
    }
    return contours;
}

namespace {

Poly Rdp(const Poly& pts, double tol) {
    if (pts.size() < 3) {
        return pts;
    }
    const auto [x0, y0] = pts.front();
    const auto [x1, y1] = pts.back();
    const double dx = x1 - x0, dy = y1 - y0;
    double n = std::pow(dx * dx + dy * dy, 0.5);
    if (n == 0.0) {
        n = 1e-9;
    }
    double best = -1;
    std::size_t bi = 0;
    for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
        const double dd = std::fabs(dy * (pts[i].first - x0) - dx * (pts[i].second - y0)) / n;
        if (dd > best) {
            best = dd;
            bi = i;
        }
    }
    if (best <= tol) {
        return {pts.front(), pts.back()};
    }
    Poly a = Rdp(Poly(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(bi) + 1), tol);
    const Poly b = Rdp(Poly(pts.begin() + static_cast<std::ptrdiff_t>(bi), pts.end()), tol);
    a.pop_back();
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

} // Anonymous namespace

Poly Simplify(const Poly& poly, double tol) {
    if (poly.size() < 4) {
        return poly;
    }
    // split at the point farthest from the first one
    std::size_t far = 0;
    double far_d = 0;
    for (std::size_t i = 0; i < poly.size(); ++i) {
        const double dd = std::pow(poly[i].first - poly[0].first, 2.0) +
                          std::pow(poly[i].second - poly[0].second, 2.0);
        if (i == 0 || dd > far_d) {
            far = i;
            far_d = dd;
        }
    }
    Poly a = Rdp(Poly(poly.begin(), poly.begin() + static_cast<std::ptrdiff_t>(far) + 1), tol);
    Poly tail(poly.begin() + static_cast<std::ptrdiff_t>(far), poly.end());
    tail.push_back(poly[0]);
    Poly b = Rdp(tail, tol);
    a.pop_back();
    b.pop_back();
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

double Area(const Poly& poly) {
    const std::size_t n = poly.size();
    std::vector<std::size_t> idx(n);
    for (std::size_t i = 0; i < n; ++i) {
        idx[i] = i;
    }
    return PySum(idx.begin(), idx.end(),
                 [&](std::size_t i) {
                     const auto& p = poly[i];
                     const auto& q = poly[(i + 1) % n];
                     return p.first * q.second - q.first * p.second;
                 }) /
           2;
}

namespace {

// area() of an integer contour: exact integer sum, then / 2
double IntArea(const Contour& c) {
    long long s = 0;
    const std::size_t n = c.size();
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p = c[i];
        const auto& q = c[(i + 1) % n];
        s +=
            static_cast<long long>(p.first) * q.second - static_cast<long long>(q.first) * p.second;
    }
    return static_cast<double>(s) / 2;
}

} // Anonymous namespace

std::vector<u8> WriteTtf(const std::vector<Glyph>& glyphs, const std::map<u32, int>& cmap, int upm,
                         int ascent, int descent, const std::string& family,
                         const std::string& style) {
    std::vector<u8> glyf, hmtx;
    std::vector<long long> loca;
    int xmin = 1 << 30, ymin = 1 << 30, xmax = -(1 << 30), ymax = -(1 << 30);
    long long maxpts = 0, maxc = 0;
    int adv_max = 0;
    for (const auto& g : glyphs) {
        loca.push_back(static_cast<long long>(glyf.size()));
        Bbox bb;
        Append(glyf, GlyfData(g.contours, bb));
        if (!g.contours.empty()) {
            xmin = std::min(xmin, bb.xmin);
            ymin = std::min(ymin, bb.ymin);
            xmax = std::max(xmax, bb.xmax);
            ymax = std::max(ymax, bb.ymax);
            long long pts = 0;
            for (const auto& c : g.contours) {
                pts += static_cast<long long>(c.size());
            }
            maxpts = std::max(maxpts, pts);
            maxc = std::max(maxc, static_cast<long long>(g.contours.size()));
        }
        Put16(hmtx, g.advance);
        Put16(hmtx, g.contours.empty() ? 0 : bb.xmin);
        adv_max = std::max(adv_max, g.advance);
    }
    loca.push_back(static_cast<long long>(glyf.size()));
    if (xmin > xmax) {
        xmin = ymin = xmax = ymax = 0;
    }
    const long long n = static_cast<long long>(glyphs.size());
    std::vector<u8> head;
    Put32(head, 0x00010000);
    Put32(head, 0x00010000);
    Put32(head, 0);
    Put32(head, 0x5F0F3CF5);
    Put16(head, 0x000B);
    Put16(head, upm);
    Put64(head, 0);
    Put64(head, 0);
    for (const int v : {xmin, ymin, xmax, ymax}) {
        Put16(head, v);
    }
    for (const int v : {0, 8, 2, 1, 0}) {
        Put16(head, v);
    }
    std::vector<u8> hhea;
    Put32(hhea, 0x00010000);
    for (const long long v :
         {static_cast<long long>(ascent), static_cast<long long>(-descent), 0LL,
          static_cast<long long>(adv_max), 0LL, 0LL, static_cast<long long>(xmax), 1LL, 0LL, 0LL,
          0LL, 0LL, 0LL, 0LL, 0LL, n}) {
        Put16(hhea, v);
    }
    std::vector<u8> maxp;
    Put32(maxp, 0x00010000);
    for (const long long v :
         {n, maxpts, maxc, 0LL, 0LL, 2LL, 0LL, 0LL, 0LL, 0LL, 0LL, 0LL, 0LL, 0LL}) {
        Put16(maxp, v);
    }
    std::vector<u8> loca_b;
    for (const long long v : loca) {
        Put32(loca_b, v);
    }
    // cmap: format 4 (BMP) + format 12 (all)
    std::vector<u32> codes;
    for (const auto& [c, g] : cmap) {
        if (c <= 0xFFFF) {
            codes.push_back(c);
        }
    }
    std::vector<std::array<long long, 2>> segs;
    for (const u32 c : codes) {
        if (!segs.empty() && segs.back()[1] == static_cast<long long>(c) - 1 &&
            cmap.at(c) - static_cast<long long>(c) ==
                cmap.at(static_cast<u32>(segs.back()[0])) - segs.back()[0]) {
            segs.back()[1] = c;
        } else {
            segs.push_back({static_cast<long long>(c), static_cast<long long>(c)});
        }
    }
    segs.push_back({0xFFFF, 0xFFFF});
    const long long sc = static_cast<long long>(segs.size());
    const long long sr = (1LL << (BitLength(sc) - 1)) * 2;
    std::vector<u8> body;
    Put16(body, sc * 2);
    Put16(body, sr);
    Put16(body, BitLength(sr / 2) - 1);
    Put16(body, sc * 2 - sr);
    for (const auto& s : segs) {
        Put16(body, s[1]);
    }
    Put16(body, 0);
    for (const auto& s : segs) {
        Put16(body, s[0]);
    }
    for (const auto& s : segs) {
        Put16(body, s[0] != 0xFFFF ? ((cmap.at(static_cast<u32>(s[0])) - s[0]) & 0xFFFF) : 1);
    }
    for (long long i = 0; i < sc; ++i) {
        Put16(body, 0);
    }
    std::vector<u8> sub4;
    Put16(sub4, 4);
    Put16(sub4, 6 + static_cast<long long>(body.size()));
    Put16(sub4, 0);
    Append(sub4, body);
    std::vector<std::array<long long, 3>> groups;
    for (const auto& [c, g] : cmap) {
        if (!groups.empty() && groups.back()[1] == static_cast<long long>(c) - 1 &&
            groups.back()[2] + (static_cast<long long>(c) - groups.back()[0]) == g) {
            groups.back()[1] = c;
        } else {
            groups.push_back({static_cast<long long>(c), static_cast<long long>(c), g});
        }
    }
    std::vector<u8> sub12;
    Put16(sub12, 12);
    Put16(sub12, 0);
    Put32(sub12, 16 + 12 * static_cast<long long>(groups.size()));
    Put32(sub12, 0);
    Put32(sub12, static_cast<long long>(groups.size()));
    for (const auto& g : groups) {
        Put32(sub12, g[0]);
        Put32(sub12, g[1]);
        Put32(sub12, g[2]);
    }
    std::vector<u8> cmap_t;
    Put16(cmap_t, 0);
    Put16(cmap_t, 2);
    Put16(cmap_t, 3);
    Put16(cmap_t, 1);
    Put32(cmap_t, 4 + 16);
    Put16(cmap_t, 3);
    Put16(cmap_t, 10);
    Put32(cmap_t, 4 + 16 + static_cast<long long>(sub4.size()));
    Append(cmap_t, sub4);
    Append(cmap_t, sub12);
    // name
    std::string ps = family;
    ps.erase(std::remove(ps.begin(), ps.end(), ' '), ps.end());
    const std::vector<std::pair<int, std::string>> names{{1, family},
                                                         {2, style},
                                                         {3, family + " " + style},
                                                         {4, family + " " + style},
                                                         {6, ps + "-" + style}};
    std::vector<u8> recs, strs;
    for (const auto& [nid, s] : names) {
        std::vector<u8> b;
        PutUtf16Be(b, s);
        for (const long long v :
             {3LL, 1LL, 0x409LL, static_cast<long long>(nid), static_cast<long long>(b.size()),
              static_cast<long long>(strs.size())}) {
            Put16(recs, v);
        }
        Append(strs, b);
    }
    std::vector<u8> name;
    Put16(name, 0);
    Put16(name, static_cast<long long>(names.size()));
    Put16(name, 6 + 12 * static_cast<long long>(names.size()));
    Append(name, recs);
    Append(name, strs);
    std::vector<u8> post;
    Put32(post, 0x00030000);
    Put32(post, 0);
    Put16(post, FloorDiv(-descent, 2));
    Put16(post, FloorDiv(upm, 20));
    for (int i = 0; i < 5; ++i) {
        Put32(post, 0);
    }
    long long adv_sum = 0;
    for (const auto& g : glyphs) {
        adv_sum += g.advance;
    }
    const auto avg = static_cast<long long>(static_cast<double>(adv_sum) /
                                            static_cast<double>(std::max<long long>(1, n)));
    const long long first = codes.empty() ? 0x20 : codes.front();
    const long long last = std::min<long long>(0xFFFF, cmap.empty() ? 0x7E : cmap.rbegin()->first);
    std::vector<u8> os2;
    Put16(os2, 4);
    Put16(os2, avg);
    Put16(os2, 400);
    Put16(os2, 5);
    Put16(os2, 0);
    for (const long long v :
         {FloorDiv(upm, 2), FloorDiv(upm, 2), 0LL, FloorDiv(upm, 7), FloorDiv(upm, 2),
          FloorDiv(upm, 2), 0LL, FloorDiv(upm, 3), FloorDiv(upm, 20), FloorDiv(upm, 4)}) {
        Put16(os2, v);
    }
    Put16(os2, 0);
    os2.insert(os2.end(), 26, 0);
    for (const char c : {'W', 'A', 'Y', 'F'}) {
        os2.push_back(static_cast<u8>(c));
    }
    Put16(os2, 0x40);
    Put16(os2, first);
    Put16(os2, last);
    Put16(os2, ascent);
    Put16(os2, -descent);
    Put16(os2, 0);
    Put16(os2, ascent);
    Put16(os2, descent);
    Put32(os2, 1);
    Put32(os2, 0);
    Put16(os2, static_cast<long long>(ascent * 0.55));
    Put16(os2, static_cast<long long>(ascent * 0.75));
    Put16(os2, 0);
    Put16(os2, 0x20);
    Put16(os2, 1);
    // tables in tag order
    const std::vector<std::pair<std::string, const std::vector<u8>*>> tables{
        {"OS/2", &os2},  {"cmap", &cmap_t}, {"glyf", &glyf}, {"head", &head}, {"hhea", &hhea},
        {"hmtx", &hmtx}, {"loca", &loca_b}, {"maxp", &maxp}, {"name", &name}, {"post", &post}};
    const long long nt = static_cast<long long>(tables.size());
    const long long es = 1LL << (BitLength(nt) - 1);
    std::vector<u8> font;
    Put32(font, 0x00010000);
    Put16(font, nt);
    Put16(font, es * 16);
    Put16(font, BitLength(es) - 1);
    Put16(font, nt * 16 - es * 16);
    long long off = 12 + 16 * nt;
    std::vector<u8> blobs;
    std::size_t head_off = 0;
    for (const auto& [tag, data] : tables) {
        for (const char c : tag) {
            font.push_back(static_cast<u8>(c));
        }
        Put32(font, Checksum(*data));
        Put32(font, off);
        Put32(font, static_cast<long long>(data->size()));
        if (tag == "head") {
            head_off = static_cast<std::size_t>(off);
        }
        std::vector<u8> blob = *data;
        Pad4(blob);
        off += static_cast<long long>(blob.size());
        Append(blobs, blob);
    }
    Append(font, blobs);
    // head.checkSumAdjustment
    const u32 adj = 0xB1B0AFBAu - Checksum(font);
    font[head_off + 8] = static_cast<u8>(adj >> 24);
    font[head_off + 9] = static_cast<u8>(adj >> 16);
    font[head_off + 10] = static_cast<u8>(adj >> 8);
    font[head_off + 11] = static_cast<u8>(adj);
    return font;
}

std::pair<std::vector<u8>, int> Convert(
    std::vector<u8> bffnt, const std::function<void(const std::string&)>& log,
    const std::function<void(int, const std::function<void(int)>&)>& parallel,
    const ConvertOptions& options) {
    const Font f{std::move(bffnt)};
    const auto t0 = std::chrono::steady_clock::now();
    const auto layout = FindLayout(f, options.pitch_x);
    const int rot = layout.shift, y0 = layout.y0, score = layout.mismatch;
    {
        char msg[200];
        std::snprintf(msg, sizeof(msg),
                      "fonts: %s sheet data shifted %d GOBs, first row at y=%d (width mismatch "
                      "%d px over 2 rows)",
                      FontFile, rot, y0, score);
        log(msg);
    }
    std::vector<std::vector<u8>> sheets(static_cast<std::size_t>(f.nsheets));
    parallel(f.nsheets, [&](int s) { sheets[static_cast<std::size_t>(s)] = f.Sheet(s, rot); });
    if (options.check_layout && score > 2 * f.cpr) {
        throw FormatError("font sheet layout not recognized (width mismatch " +
                          std::to_string(score) + ")");
    }
    const int pitch_x = options.pitch_x > 0 ? options.pitch_x : f.sw / f.cpr;
    const int pitch_y = f.ch + 1;
    const int per_sheet = f.cpr * f.cpc;
    if (f.height == 0 || per_sheet == 0) {
        throw FormatError("division by zero");
    }
    const double scale = 2048.0 / f.height; // font units per pixel; em = cell height
    const int upm = 2048;
    const int asc = static_cast<int>(PyRoundInt(f.baseline * scale));
    const int desc = upm - asc;

    // The glyphs in the order the Python makes them: by code, each glyph index once
    struct Job {
        int gi;
        int sheet;
        int row;
        int col;
    };
    std::vector<Job> jobs;
    std::map<u32, int> code_job; // code -> job
    std::map<int, int> index;    // glyph index -> job
    for (const auto& [code, gi] : f.cmap) {
        if (const auto it = index.find(gi); it != index.end()) {
            code_job[code] = it->second;
            continue;
        }
        const int sheet = static_cast<int>(FloorDiv(gi, per_sheet));
        const int r = gi - sheet * per_sheet;
        if (sheet >= f.nsheets) {
            continue;
        }
        index[gi] = static_cast<int>(jobs.size());
        code_job[code] = static_cast<int>(jobs.size());
        jobs.push_back({gi, sheet, r / f.cpr, r % f.cpr});
    }
    std::vector<Glyph> glyphs(jobs.size() + 1);
    glyphs[0] = {static_cast<int>(f.default_width[2] * scale), {}}; // .notdef (empty)
    parallel(static_cast<int>(jobs.size()), [&](int j) {
        const auto& job = jobs[static_cast<std::size_t>(j)];
        const auto& cov = sheets[static_cast<std::size_t>(job.sheet)];
        const int x0 = job.col * pitch_x;
        const long long cy = (y0 + static_cast<long long>(job.row) * pitch_y) % f.sh;
        std::vector<u8> cell(static_cast<std::size_t>(f.cw) * f.ch);
        for (int yy = 0; yy < f.ch; ++yy) {
            const long long sy = (cy + yy) % f.sh;
            const auto [a, b] = PySlice(sy * f.sw + x0, sy * f.sw + x0 + f.cw, cov.size());
            std::copy(cov.begin() + static_cast<std::ptrdiff_t>(a),
                      cov.begin() + static_cast<std::ptrdiff_t>(b),
                      cell.begin() + static_cast<std::ptrdiff_t>(yy) * f.cw);
        }
        const auto [left, gw, adv] = f.Width(job.gi);
        Glyph g{static_cast<int>(PyRoundInt(adv * scale)), {}};
        for (const auto& traced : TraceCoverage(cell, f.cw, f.ch, options.iso)) {
            const Poly p = Simplify(traced);
            if (p.size() < 3 || std::fabs(Area(p)) < 0.3) {
                continue;
            }
            Contour pts;
            for (const auto& [x, y] : p) {
                const IPoint q{static_cast<int>(PyRoundInt((x + left) * scale)),
                               static_cast<int>(PyRoundInt((f.baseline - y) * scale))};
                if (pts.empty() || pts.back() != q) {
                    pts.push_back(q);
                }
            }
            if (pts.size() >= 3) {
                g.contours.push_back(std::move(pts));
            }
        }
        glyphs[static_cast<std::size_t>(j) + 1] = std::move(g);
    });
    std::map<u32, int> cmap;
    for (const auto& [code, j] : code_job) {
        cmap[code] = j + 1;
    }
    if (options.fold_fullwidth) {
        for (u32 code = 0xFF01; code <= 0xFF5E; ++code) {
            const auto it = cmap.find(code);
            if (it != cmap.end()) {
                cmap.emplace(code - 0xFEE0, it->second);
            }
        }
    }
    // TrueType: outer contours clockwise (y up). The tracing is consistent; fix the sign once.
    const Contour* big = nullptr;
    double big_area = 0;
    for (const auto& g : glyphs) {
        for (const auto& c : g.contours) {
            const double a = std::fabs(IntArea(c));
            if (big == nullptr || a > big_area) {
                big = &c;
                big_area = a;
            }
        }
    }
    if (big != nullptr && IntArea(*big) > 0) {
        for (auto& g : glyphs) {
            for (auto& c : g.contours) {
                std::reverse(c.begin(), c.end());
            }
        }
    }
    auto data = WriteTtf(glyphs, cmap, upm, asc, desc, options.family);
    {
        const double secs =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        char msg[96];
        std::snprintf(msg, sizeof(msg), "fonts: %d glyphs traced in %.0fs",
                      static_cast<int>(glyphs.size()), secs);
        log(msg);
    }
    return {std::move(data), static_cast<int>(glyphs.size())};
}

} // namespace CompanionAssets::Bffnt
