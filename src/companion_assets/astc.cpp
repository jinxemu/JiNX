// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

#include "companion_assets/astc.h"
#include "companion_assets/astc_tables.h"

namespace CompanionAssets::Astc {

namespace {

constexpr std::array<u8, 4> Error{255, 0, 255, 255};

// A 128-bit value (the block, least significant bit first) with the few operations needed.
struct U128 {
    u64 lo = 0;
    u64 hi = 0;

    U128 Shr(int n) const {
        if (n <= 0) {
            return *this;
        }
        if (n >= 128) {
            return {};
        }
        if (n >= 64) {
            return {hi >> (n - 64), 0};
        }
        return {(lo >> n) | (hi << (64 - n)), hi >> n};
    }
    U128 Low(int n) const { // & ((1 << n) - 1)
        if (n <= 0) {
            return {};
        }
        if (n >= 128) {
            return *this;
        }
        if (n >= 64) {
            return {lo, n == 64 ? 0 : hi & ((u64{1} << (n - 64)) - 1)};
        }
        return {lo & ((u64{1} << n) - 1), 0};
    }
    // (v >> pos) & ((1 << n) - 1), n <= 32
    u32 Bits(int pos, int n) const {
        if (n <= 0) {
            return 0;
        }
        return static_cast<u32>(Shr(pos).lo & ((u64{1} << n) - 1));
    }
};

// (levels, trits, quints, extra bits), ascending
struct LevelInfo {
    int levels, trits, quints, bits;
};
constexpr LevelInfo Levels[] = {
    {2, 0, 0, 1},   {3, 1, 0, 0},   {4, 0, 0, 2},   {5, 0, 1, 0},   {6, 1, 0, 1},   {8, 0, 0, 3},
    {10, 0, 1, 1},  {12, 1, 0, 2},  {16, 0, 0, 4},  {20, 0, 1, 2},  {24, 1, 0, 3},  {32, 0, 0, 5},
    {40, 0, 1, 3},  {48, 1, 0, 4},  {64, 0, 0, 6},  {80, 0, 1, 4},  {96, 1, 0, 5},  {128, 0, 0, 7},
    {160, 0, 1, 5}, {192, 1, 0, 6}, {256, 0, 0, 8}};
// (levels, scale, divisor): bits = ceil(scale * count / (2 * divisor + 1))
constexpr int IseSize[][3] = {{2, 1, 0},    {3, 8, 2},    {4, 2, 0},   {5, 7, 1},   {6, 13, 2},
                              {8, 3, 0},    {10, 10, 1},  {12, 18, 2}, {16, 4, 0},  {20, 13, 1},
                              {24, 23, 2},  {32, 5, 0},   {40, 16, 1}, {48, 28, 2}, {64, 6, 0},
                              {80, 19, 1},  {96, 33, 2},  {128, 7, 0}, {160, 22, 1}, {192, 38, 2},
                              {256, 8, 0}};

const LevelInfo& InfoOf(int levels) {
    for (const auto& l : Levels) {
        if (l.levels == levels) {
            return l;
        }
    }
    return Levels[0];
}

using Digits5 = std::array<u8, 5>;
using Digits3 = std::array<u8, 3>;

Digits5 Trits(u32 t) {
    u32 c, t0, t1, t2, t3, t4;
    if (((t >> 2) & 7) == 7) {
        c = (((t >> 5) & 7) << 2) | (t & 3);
        t4 = 2;
        t3 = 2;
    } else {
        c = t & 0x1F;
        if (((t >> 5) & 3) == 3) {
            t4 = 2;
            t3 = (t >> 7) & 1;
        } else {
            t4 = (t >> 7) & 1;
            t3 = (t >> 5) & 3;
        }
    }
    if ((c & 3) == 3) {
        t2 = 2;
        t1 = (c >> 4) & 1;
        t0 = (((c >> 3) & 1) << 1) | (((c >> 2) & 1) & (~(c >> 3) & 1));
    } else if (((c >> 2) & 3) == 3) {
        t2 = 2;
        t1 = 2;
        t0 = c & 3;
    } else {
        t2 = (c >> 4) & 1;
        t1 = (c >> 2) & 3;
        t0 = (((c >> 1) & 1) << 1) | ((c & 1) & (~(c >> 1) & 1));
    }
    return {static_cast<u8>(t0), static_cast<u8>(t1), static_cast<u8>(t2), static_cast<u8>(t3),
            static_cast<u8>(t4)};
}

Digits3 Quints(u32 q) {
    if (((q >> 1) & 3) == 3 && ((q >> 5) & 3) == 0) {
        const u32 n0 = ~q & 1;
        return {4, 4,
                static_cast<u8>(((q & 1) << 2) | ((((q >> 4) & 1) & n0) << 1) |
                                (((q >> 3) & 1) & n0))};
    }
    u32 q2, c;
    if (((q >> 1) & 3) == 3) {
        q2 = 4;
        c = (((q >> 3) & 3) << 3) | (((~(q >> 5)) & 3) << 1) | (q & 1);
    } else {
        q2 = (q >> 5) & 3;
        c = q & 0x1F;
    }
    u32 q0, q1;
    if ((c & 7) == 5) {
        q1 = 4;
        q0 = (c >> 3) & 3;
    } else {
        q1 = (c >> 3) & 3;
        q0 = c & 7;
    }
    return {static_cast<u8>(q0), static_cast<u8>(q1), static_cast<u8>(q2)};
}

const std::array<Digits5, 256>& TritTable() {
    static const auto table = [] {
        std::array<Digits5, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            t[i] = Trits(i);
        }
        return t;
    }();
    return table;
}

const std::array<Digits3, 128>& QuintTable() {
    static const auto table = [] {
        std::array<Digits3, 128> t{};
        for (u32 i = 0; i < 128; ++i) {
            t[i] = Quints(i);
        }
        return t;
    }();
    return table;
}

// The first `count` values of the integer sequence held in bits (LSB first), each as
// (trit or quint << extra bits | extra bits)
void DecodeIse(U128 bits, int count, int levels, int* out) {
    const auto& info = InfoOf(levels);
    const int nbits = IseBits(count, levels);
    bits = bits.Low(nbits);
    const int b = info.bits;
    int pos = 0;
    int n_out = 0;
    if (info.trits) {
        static constexpr int Fields[5][2] = {{0, 2}, {2, 2}, {4, 1}, {5, 2}, {7, 1}};
        while (n_out < count) {
            const int n = std::min(5, count - n_out);
            int ms[5]{};
            u32 packed = 0;
            for (int i = 0; i < 5; ++i) {
                if (i < n) {
                    ms[i] = static_cast<int>(bits.Bits(pos, b));
                    pos += b;
                    packed |= bits.Bits(pos, Fields[i][1]) << Fields[i][0];
                    pos += Fields[i][1];
                }
            }
            const auto& tr = TritTable()[packed];
            for (int i = 0; i < n; ++i) {
                out[n_out++] = (tr[static_cast<std::size_t>(i)] << b) | ms[i];
            }
        }
    } else if (info.quints) {
        static constexpr int Fields[3][2] = {{0, 3}, {3, 2}, {5, 2}};
        while (n_out < count) {
            const int n = std::min(3, count - n_out);
            int ms[3]{};
            u32 packed = 0;
            for (int i = 0; i < 3; ++i) {
                if (i < n) {
                    ms[i] = static_cast<int>(bits.Bits(pos, b));
                    pos += b;
                    packed |= bits.Bits(pos, Fields[i][1]) << Fields[i][0];
                    pos += Fields[i][1];
                }
            }
            const auto& qs = QuintTable()[packed];
            for (int i = 0; i < n; ++i) {
                out[n_out++] = (qs[static_cast<std::size_t>(i)] << b) | ms[i];
            }
        }
    } else {
        for (int i = 0; i < count; ++i) {
            out[i] = static_cast<int>(bits.Bits(i * b, b));
        }
    }
}

u32 Hash52(u32 p) {
    p ^= p >> 15;
    p *= 0xEEDE0891u;
    p ^= p >> 5;
    p += p << 16;
    p ^= p >> 7;
    p ^= p >> 3;
    p ^= p << 6;
    p ^= p >> 17;
    return p;
}

int SelectPartition(int seed, int x, int y, int count, bool small) {
    if (small) {
        x <<= 1;
        y <<= 1;
    }
    seed += (count - 1) * 1024;
    const u32 r = Hash52(static_cast<u32>(seed));
    static constexpr int Shifts[11] = {0, 4, 8, 12, 16, 20, 24, 28, 18, 22, 26};
    s64 s[12];
    for (int i = 0; i < 11; ++i) {
        s[i] = (r >> Shifts[i]) & 0xF;
    }
    s[11] = ((r >> 30) | (r << 2)) & 0xF;
    for (auto& v : s) {
        v = v * v;
    }
    int sh1, sh2;
    if (seed & 1) {
        sh1 = (seed & 2) ? 4 : 5;
        sh2 = count == 3 ? 6 : 5;
    } else {
        sh1 = count == 3 ? 6 : 5;
        sh2 = (seed & 2) ? 4 : 5;
    }
    const s64 s1 = s[0] >> sh1, s2 = s[1] >> sh2, s3 = s[2] >> sh1, s4 = s[3] >> sh2;
    const s64 s5 = s[4] >> sh1, s6 = s[5] >> sh2, s7 = s[6] >> sh1, s8 = s[7] >> sh2;
    s64 a = (s1 * x + s2 * y + (r >> 14)) & 0x3F;
    s64 b = (s3 * x + s4 * y + (r >> 10)) & 0x3F;
    s64 c = (s5 * x + s6 * y + (r >> 6)) & 0x3F;
    s64 d = (s7 * x + s8 * y + (r >> 2)) & 0x3F;
    if (count <= 3) {
        d = 0;
    }
    if (count <= 2) {
        c = 0;
    }
    if (count <= 1) {
        b = 0;
    }
    if (a >= b && a >= c && a >= d) {
        return 0;
    }
    if (b >= c && b >= d) {
        return 1;
    }
    if (c >= d) {
        return 2;
    }
    return 3;
}

struct Infill {
    int v0, w00, w01, w10, w11;
};

// Caches of the per-texel tables, keyed as astc.py's; one per thread (no locking per block)
thread_local std::map<std::tuple<int, int, int, int>, std::vector<Infill>> infill_cache;
thread_local std::map<std::tuple<int, int, int, int>, std::vector<u8>> partition_cache;

const std::vector<Infill>& InfillOf(int bw, int bh, int wx, int wy) {
    auto& t = infill_cache[{bw, bh, wx, wy}];
    if (t.empty()) {
        const int ds = (1024 + bw / 2) / (bw - 1);
        const int dt = (1024 + bh / 2) / (bh - 1);
        for (int y = 0; y < bh; ++y) {
            for (int x = 0; x < bw; ++x) {
                const int gs = (ds * x * (wx - 1) + 32) >> 6;
                const int gt = (dt * y * (wy - 1) + 32) >> 6;
                const int js = gs >> 4, fs = gs & 15;
                const int jt = gt >> 4, ft = gt & 15;
                const int w11 = (fs * ft + 8) >> 4;
                t.push_back({js + jt * wx, 16 - fs - ft + w11, fs - w11, ft - w11, w11});
            }
        }
    }
    return t;
}

const std::vector<u8>& PartitionsOf(int count, int index, int bw, int bh) {
    auto& p = partition_cache[{count, index, bw, bh}];
    if (p.empty()) {
        const bool small = bw * bh < 31;
        for (int y = 0; y < bh; ++y) {
            for (int x = 0; x < bw; ++x) {
                p.push_back(static_cast<u8>(SelectPartition(index, x, y, count, small)));
            }
        }
    }
    return p;
}

struct BlockMode {
    int wx, wy;
    bool dual;
    int levels;
};

bool DecodeMode(u32 m, BlockMode& out) {
    u32 base = (m >> 4) & 1;
    u32 h = (m >> 9) & 1;
    u32 d = (m >> 10) & 1;
    const u32 a = (m >> 5) & 3;
    u32 wx, wy;
    if (m & 3) {
        base |= (m & 3) << 1;
        u32 b = (m >> 7) & 3;
        const u32 lay = (m >> 2) & 3;
        if (lay == 0) {
            wx = b + 4;
            wy = a + 2;
        } else if (lay == 1) {
            wx = b + 8;
            wy = a + 2;
        } else if (lay == 2) {
            wx = a + 2;
            wy = b + 8;
        } else {
            b &= 1;
            if (m & 0x100) {
                wx = b + 2;
                wy = a + 2;
            } else {
                wx = a + 2;
                wy = b + 6;
            }
        }
    } else {
        base |= ((m >> 2) & 3) << 1;
        if (((m >> 2) & 3) == 0) {
            return false;
        }
        const u32 b = (m >> 9) & 3;
        const u32 lay = (m >> 7) & 3;
        if (lay == 0) {
            wx = 12;
            wy = a + 2;
        } else if (lay == 1) {
            wx = a + 2;
            wy = 12;
        } else if (lay == 2) {
            wx = a + 6;
            wy = b + 6;
            d = 0;
            h = 0;
        } else {
            if (a == 0) {
                wx = 6;
                wy = 10;
            } else if (a == 1) {
                wx = 10;
                wy = 6;
            } else {
                return false;
            }
        }
    }
    const int qi = static_cast<int>(base) - 2 + 6 * static_cast<int>(h);
    static constexpr int WeightLevels[12] = {2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32};
    if (qi < 0 || qi >= 12) {
        return false;
    }
    out = {static_cast<int>(wx), static_cast<int>(wy), d != 0, WeightLevels[qi]};
    return true;
}

using Color = std::array<int, 4>;

Color Uncontract(const Color& c) {
    return {(c[0] + c[2]) >> 1, (c[1] + c[2]) >> 1, c[2], c[3]};
}

Color Clamp(const Color& c) {
    Color o;
    for (int i = 0; i < 4; ++i) {
        o[i] = c[i] < 0 ? 0 : c[i] > 255 ? 255 : c[i];
    }
    return o;
}

void BitTransfer(int& delta, int& base) {
    base = (base >> 1) | (delta & 0x80);
    delta = (delta >> 1) & 0x3F;
    if (delta & 0x20) {
        delta -= 0x40;
    }
}

// (low, high) 8-bit endpoints; false for the HDR modes
bool Endpoints(int fmt, const int* v, Color& lo, Color& hi) {
    switch (fmt) {
    case 0:
        lo = {v[0], v[0], v[0], 255};
        hi = {v[1], v[1], v[1], 255};
        return true;
    case 1: {
        const int l0 = (v[0] >> 2) | (v[1] & 0xC0);
        const int l1 = std::min(l0 + (v[1] & 0x3F), 255);
        lo = {l0, l0, l0, 255};
        hi = {l1, l1, l1, 255};
        return true;
    }
    case 4:
        lo = {v[0], v[0], v[0], v[2]};
        hi = {v[1], v[1], v[1], v[3]};
        return true;
    case 5: {
        int l0 = v[0], l1 = v[1], a0 = v[2], a1 = v[3];
        l0 |= (l1 & 0x80) << 1;
        a0 |= (a1 & 0x80) << 1;
        l1 &= 0x7F;
        a1 &= 0x7F;
        if (l1 & 0x40) {
            l1 -= 0x80;
        }
        if (a1 & 0x40) {
            a1 -= 0x80;
        }
        l0 >>= 1;
        l1 >>= 1;
        a0 >>= 1;
        a1 >>= 1;
        l1 = std::min(std::max(l1 + l0, 0), 255);
        a1 = std::min(std::max(a1 + a0, 0), 255);
        lo = {l0, l0, l0, a0};
        hi = {l1, l1, l1, a1};
        return true;
    }
    case 6: {
        const int s = v[3];
        lo = {(v[0] * s) >> 8, (v[1] * s) >> 8, (v[2] * s) >> 8, 255};
        hi = {v[0], v[1], v[2], 255};
        return true;
    }
    case 10: {
        const int s = v[3];
        lo = {(v[0] * s) >> 8, (v[1] * s) >> 8, (v[2] * s) >> 8, v[4]};
        hi = {v[0], v[1], v[2], v[5]};
        return true;
    }
    case 8:
    case 12: {
        Color l{v[0], v[2], v[4], fmt == 12 ? v[6] : 255};
        Color h{v[1], v[3], v[5], fmt == 12 ? v[7] : 255};
        if (l[0] + l[1] + l[2] > h[0] + h[1] + h[2]) {
            const Color nl = Uncontract(h), nh = Uncontract(l);
            l = nl;
            h = nh;
        }
        lo = l;
        hi = h;
        return true;
    }
    case 9:
    case 13: {
        Color base{v[0], v[2], v[4], fmt == 13 ? v[6] : 0};
        Color delta{v[1], v[3], v[5], fmt == 13 ? v[7] : 0};
        for (int i = 0; i < 4; ++i) {
            BitTransfer(delta[i], base[i]);
        }
        const int s = delta[0] + delta[1] + delta[2];
        Color h;
        for (int i = 0; i < 4; ++i) {
            h[i] = base[i] + delta[i];
        }
        Color l = base;
        if (s < 0) {
            const Color nl = Uncontract(h), nh = Uncontract(l);
            l = nl;
            h = nh;
        }
        if (fmt == 9) {
            l[3] = 255;
            h[3] = 255;
        }
        lo = Clamp(l);
        hi = Clamp(h);
        return true;
    }
    default:
        return false;
    }
}

U128 BitReverse(const U128& v) {
    U128 r;
    for (int i = 0; i < 16; ++i) {
        const u64 src = i < 8 ? v.lo : v.hi;
        u8 byte = static_cast<u8>(src >> (8 * (i % 8)));
        u8 rev = 0;
        for (int k = 0; k < 8; ++k) {
            rev = static_cast<u8>((rev << 1) | ((byte >> k) & 1));
        }
        const int at = 15 - i; // byte position in the result
        if (at < 8) {
            r.lo |= u64{rev} << (8 * at);
        } else {
            r.hi |= u64{rev} << (8 * (at - 8));
        }
    }
    return r;
}

void Fill(u8* out, int n, const std::array<u8, 4>& px) {
    for (int i = 0; i < n; ++i) {
        std::memcpy(out + 4 * i, px.data(), 4);
    }
}

} // Anonymous namespace

int IseBits(int count, int levels) {
    for (const auto& s : IseSize) {
        if (s[0] == levels) {
            const int d = (s[2] << 1) + 1;
            return (s[1] * count + d - 1) / d;
        }
    }
    return 0;
}

void DecodeBlock(const u8* block, int bw, int bh, bool srgb, u8* out) {
    const int n = bw * bh;
    U128 v;
    std::memcpy(&v.lo, block, 8); // little-endian hosts only (all JiNX targets)
    std::memcpy(&v.hi, block + 8, 8);
    const u32 mode = static_cast<u32>(v.lo & 0x7FF);
    if ((mode & 0x1FF) == 0x1FC) { // void extent
        if (mode & 0x200) {
            Fill(out, n, Error);
            return;
        }
        std::array<u8, 4> px;
        for (int i = 0; i < 4; ++i) {
            px[static_cast<std::size_t>(i)] = static_cast<u8>(((v.hi >> (16 * i)) & 0xFFFF) >> 8);
        }
        Fill(out, n, px);
        return;
    }
    BlockMode bm;
    if (!DecodeMode(mode, bm) || bm.wx > bw || bm.wy > bh) {
        Fill(out, n, Error);
        return;
    }
    const int wcount = bm.wx * bm.wy * (bm.dual ? 2 : 1);
    const int wbits = IseBits(wcount, bm.levels);
    if (wbits < 24 || wbits > 96) {
        Fill(out, n, Error);
        return;
    }
    const int nparts = static_cast<int>((v.lo >> 11) & 3) + 1;
    if (bm.dual && nparts == 4) {
        Fill(out, n, Error);
        return;
    }
    // The weights are stored bit-reversed from the end of the block
    int widx[192];
    DecodeIse(BitReverse(v), wcount, bm.levels, widx);
    const u8* wtab = Tables::Find(Tables::WeightUnquant, std::size(Tables::WeightUnquant), bm.levels);
    int below = 128 - wbits;
    int fmts[4]{};
    int pindex = 0, cstart = 17, highsize = 0;
    if (nparts == 1) {
        fmts[0] = static_cast<int>((v.lo >> 13) & 15);
    } else {
        highsize = 3 * nparts - 4;
        below -= highsize;
        const u32 et = static_cast<u32>((v.lo >> 23) & 0x3F) | (v.Bits(below, highsize) << 6);
        u32 base = et & 3;
        pindex = static_cast<int>((v.lo >> 13) & 0x3FF);
        cstart = 29;
        if (base == 0) {
            for (int i = 0; i < nparts; ++i) {
                fmts[i] = static_cast<int>((et >> 2) & 15);
            }
            below += highsize;
            highsize = 0;
        } else {
            base -= 1;
            int bp = 2;
            for (int i = 0; i < nparts; ++i) {
                fmts[i] = static_cast<int>((((et >> bp) & 1) + base) << 2);
                bp += 1;
            }
            for (int i = 0; i < nparts; ++i) {
                fmts[i] |= static_cast<int>((et >> bp) & 3);
                bp += 2;
            }
        }
    }
    int ncolor = 0;
    for (int i = 0; i < nparts; ++i) {
        ncolor += ((fmts[i] >> 2) + 1) * 2;
    }
    if (ncolor > 18) {
        Fill(out, n, Error);
        return;
    }
    int cbits = (nparts == 1 ? 115 - 4 : 113 - 4 - 10) - wbits - highsize;
    if (bm.dual) {
        cbits -= 2;
    }
    if (cbits < 0) {
        cbits = 0;
    }
    int level = 0;
    for (const int lv : {256, 192, 160, 128, 96, 80, 64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6}) {
        if (IseBits(ncolor, lv) <= cbits) {
            level = lv;
            break;
        }
    }
    if (!level) {
        Fill(out, n, Error);
        return;
    }
    int cvals[18];
    DecodeIse(v.Shr(cstart), ncolor, level, cvals);
    const u8* ctab = Tables::Find(Tables::ColorUnquant, std::size(Tables::ColorUnquant), level);
    for (int i = 0; i < ncolor; ++i) {
        cvals[i] = ctab[cvals[i]];
    }
    const int plane2 = bm.dual ? static_cast<int>(v.Bits(below - 2, 2)) : -1;
    std::array<Color, 4> los{}, his{};
    int k = 0;
    for (int p = 0; p < nparts; ++p) {
        const int cnt = ((fmts[p] >> 2) + 1) * 2;
        Color lo, hi;
        if (!Endpoints(fmts[p], cvals + k, lo, hi)) {
            lo = {255, 0, 255, 255};
            hi = lo;
        }
        k += cnt;
        for (int i = 0; i < 4; ++i) {
            if (srgb && i < 3) {
                lo[i] = (lo[i] << 8) | 0x80;
                hi[i] = (hi[i] << 8) | 0x80;
            } else {
                lo[i] *= 257;
                hi[i] *= 257;
            }
        }
        los[static_cast<std::size_t>(p)] = lo;
        his[static_cast<std::size_t>(p)] = hi;
    }
    // Unquantized weights, then the infill to texels
    const int plane_n = bm.wx * bm.wy;
    int w1[96], w2[96];
    for (int i = 0; i < plane_n; ++i) {
        if (bm.dual) {
            w1[i] = wtab[widx[2 * i]];
            w2[i] = wtab[widx[2 * i + 1]];
        } else {
            w1[i] = wtab[widx[i]];
        }
    }
    const auto& inf = InfillOf(bw, bh, bm.wx, bm.wy);
    const std::vector<u8>* part = nparts > 1 ? &PartitionsOf(nparts, pindex, bw, bh) : nullptr;
    const int last = plane_n - 1;
    const auto interp = [&](const int* w, const Infill& f) {
        return (w[f.v0] * f.w00 + w[std::min(f.v0 + 1, last)] * f.w01 +
                w[std::min(f.v0 + bm.wx, last)] * f.w10 + w[std::min(f.v0 + bm.wx + 1, last)] * f.w11 +
                8) >>
               4;
    };
    for (int t = 0; t < n; ++t) {
        const auto& f = inf[static_cast<std::size_t>(t)];
        const int wt = interp(w1, f);
        const int w2t = bm.dual ? interp(w2, f) : 0;
        const int pi = part ? (*part)[static_cast<std::size_t>(t)] : 0;
        const auto& lo = los[static_cast<std::size_t>(pi)];
        const auto& hi = his[static_cast<std::size_t>(pi)];
        for (int ch = 0; ch < 4; ++ch) {
            const int w = (bm.dual && ch == plane2) ? w2t : wt;
            out[4 * t + ch] = static_cast<u8>(((lo[ch] * (64 - w) + hi[ch] * w + 32) >> 6) >> 8);
        }
    }
}

} // namespace CompanionAssets::Astc
