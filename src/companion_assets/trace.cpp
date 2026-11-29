// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <cstdlib>
#include <set>
#include <unordered_map>
#include <utility>

#include "companion_assets/trace.h"

namespace CompanionAssets::Trace {

namespace {

u64 Key(int x, int y) {
    return static_cast<u64>(static_cast<u32>(x)) << 32 | static_cast<u32>(y);
}

Point FromKey(u64 key) {
    return {static_cast<int>(key >> 32), static_cast<int>(static_cast<u32>(key))};
}

// Corner -> the corners its edges lead to, in the order Python's dict keeps them (by the first
// edge leaving a corner).
struct EdgeMap {
    std::unordered_map<u64, u32> index;
    std::vector<u64> order;
    std::vector<std::vector<u64>> next;

    void Add(int x0, int y0, int x1, int y1) {
        const u64 a = Key(x0, y0);
        auto [it, inserted] = index.try_emplace(a, static_cast<u32>(order.size()));
        if (inserted) {
            order.push_back(a);
            next.emplace_back();
        }
        next[it->second].push_back(Key(x1, y1));
    }
};

// Calls fn(start, end) for each run of 1s in v[0..n).
template <typename Fn>
void Runs(const u8* v, int n, Fn&& fn) {
    int x = 0;
    while (x < n) {
        if (!v[x]) {
            ++x;
            continue;
        }
        const int start = x;
        while (x < n && v[x]) {
            ++x;
        }
        fn(start, x);
    }
}

} // Anonymous namespace

std::vector<Ring> Rings(const std::vector<u8>& raster, int w, int h) {
    EdgeMap edges;
    const std::vector<u8> zero(static_cast<std::size_t>(w), 0);
    std::vector<u8> top(w), bottom(w), left(w + 1), right(w + 1);
    for (int y = 0; y <= h; ++y) {
        const u8* above = y ? raster.data() + static_cast<std::size_t>(y - 1) * w : zero.data();
        const u8* below = y < h ? raster.data() + static_cast<std::size_t>(y) * w : zero.data();
        for (int x = 0; x < w; ++x) {
            const u8 a = above[x], b = below[x];
            top[x] = b & (a ^ b);
            bottom[x] = a & (a ^ b);
        }
        Runs(top.data(), w, [&](int s, int e) { edges.Add(s, y, e, y); });
        Runs(bottom.data(), w, [&](int s, int e) { edges.Add(e, y, s, y); });
        if (y < h) {
            const u8* row = below;
            for (int x = 0; x <= w; ++x) {
                const u8 l = x ? row[x - 1] : 0; // b"\x00" + row
                const u8 r = x < w ? row[x] : 0;  // row + b"\x00"
                left[x] = l & (l ^ r);
                right[x] = r & (l ^ r);
            }
            Runs(left.data(), w + 1, [&](int s, int) { edges.Add(s, y, s, y + 1); });
            Runs(right.data(), w + 1, [&](int s, int) { edges.Add(s, y + 1, s, y); });
        }
    }
    std::vector<Ring> out;
    for (std::size_t i = 0; i < edges.order.size(); ++i) {
        const u64 start = edges.order[i];
        while (!edges.next[i].empty()) {
            Ring ring{FromKey(start)};
            u64 cur = edges.next[i].back();
            edges.next[i].pop_back();
            while (cur != start) {
                ring.push_back(FromKey(cur));
                auto& list = edges.next[edges.index.at(cur)];
                cur = list.back();
                list.pop_back();
            }
            out.push_back(std::move(ring));
        }
    }
    return out;
}

double Area(const Ring& ring) {
    s64 s = 0;
    const std::size_t n = ring.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Point& p0 = ring[(i + n - 1) % n];
        const Point& p1 = ring[i];
        s += static_cast<s64>(p0.x) * p1.y - static_cast<s64>(p1.x) * p0.y;
    }
    return static_cast<double>(s) / 2.0;
}

Ring Simplify(const Ring& ring, double eps) {
    const std::size_t n = ring.size();
    if (n < 8) {
        return ring;
    }
    const std::size_t a = 0;
    std::size_t b = 0;
    s64 best_d = -1;
    for (std::size_t i = 0; i < n; ++i) {
        const s64 dx = ring[i].x - ring[a].x, dy = ring[i].y - ring[a].y;
        const s64 d = dx * dx + dy * dy;
        if (d > best_d) { // the first of equal maxima, as Python's max()
            best_d = d;
            b = i;
        }
    }
    std::set<std::size_t> keep{a, b};
    const auto run = [&](std::size_t i0, std::size_t i1) {
        std::vector<std::pair<std::size_t, std::size_t>> stack{{i0, i1}};
        while (!stack.empty()) {
            const auto [lo, hi] = stack.back();
            stack.pop_back();
            if (hi < lo + 2) {
                continue;
            }
            const Point p0 = ring[lo % n], p1 = ring[hi % n];
            const s64 dx = p1.x - p0.x, dy = p1.y - p0.y;
            double norm = std::pow(static_cast<double>(dx * dx + dy * dy), 0.5);
            if (norm == 0.0) {
                norm = 1.0;
            }
            double best = -1.0;
            std::size_t bi = 0;
            bool found = false;
            for (std::size_t i = lo + 1; i < hi; ++i) {
                const Point p = ring[i % n];
                const double d =
                    static_cast<double>(std::llabs(dy * (p.x - p0.x) - dx * (p.y - p0.y))) / norm;
                if (d > best) {
                    best = d;
                    bi = i;
                    found = true;
                }
            }
            if (found && best > eps) {
                keep.insert(bi % n);
                stack.emplace_back(lo, bi);
                stack.emplace_back(bi, hi);
            }
        }
    };
    run(a, b);
    run(b, a + n);
    Ring out;
    out.reserve(keep.size());
    for (const std::size_t i : keep) {
        out.push_back(ring[i]);
    }
    return out;
}

} // namespace CompanionAssets::Trace
