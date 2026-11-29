// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "companion_assets/png.h"
#include "companion_assets/pyramid.h"
#include "companion_assets/workers.h"

namespace CompanionAssets {

namespace {

// The deepest level a unit sits at: a unit is one tile of this level with all its descendants.
constexpr int UnitLevel = 4;

// Python's float floor division (CPython float_floor_div), so cells match at exact borders.
double PyFloorDiv(double vx, double wx) {
    double mod = std::fmod(vx, wx);
    double div = (vx - mod) / wx;
    if (mod != 0.0) {
        if ((wx < 0) != (mod < 0)) {
            mod += wx;
            div -= 1.0;
        }
    }
    if (div != 0.0) {
        double floordiv = std::floor(div);
        if (div - floordiv > 0.5) {
            floordiv += 1.0;
        }
        return floordiv;
    }
    return std::copysign(0.0, vx / wx);
}

// A parent tile from up to four children (q[qy * 2 + qx], nullptr = none), or an empty image
// when it would be blank.
Image Compose(const std::array<const Image*, 4>& q, int tile) {
    if (std::all_of(q.begin(), q.end(), [](const Image* i) { return i == nullptr; })) {
        return {};
    }
    Image out(tile, tile);
    const int half = tile / 2;
    const std::size_t stride = static_cast<std::size_t>(tile) * 4;
    for (int i = 0; i < 4; ++i) {
        if (q[i] == nullptr) {
            continue;
        }
        const int qx = i % 2, qy = i / 2;
        HalfInto(q[i]->data.data(), stride, half, half,
                 out.data.data() + static_cast<std::size_t>(qy * half) * stride +
                     static_cast<std::size_t>(qx * half) * 4,
                 stride);
    }
    if (IsBlank(out)) {
        return {};
    }
    return out;
}

} // Anonymous namespace

// ---------------------------------------------------------------------------------------------
// Cell pictures

std::shared_ptr<const Bntx::LinearMip> LoadCellTexture(GameFiles& files, const std::string& rel) {
    if (rel.empty() || !files.Exists(rel)) {
        return nullptr;
    }
    auto data = std::make_shared<const std::vector<u8>>(files.Read(rel));
    const auto textures = Bntx::Find(data);
    if (textures.empty()) {
        throw FormatError(rel + ": no texture");
    }
    return std::make_shared<const Bntx::LinearMip>(Bntx::RawMip(textures[0], 0, 0));
}

CellCache::CellCache(GameFiles& files_, std::size_t capacity_)
    : files{files_}, capacity{std::max<std::size_t>(4, capacity_)} {}

CellCache::Value CellCache::Get(const std::string& rel) {
    std::promise<Value> promise;
    std::shared_future<Value> future;
    bool load = false;
    {
        std::scoped_lock lk{mutex};
        auto it = entries.find(rel);
        if (it == entries.end()) {
            future = promise.get_future().share();
            it = entries.emplace(rel, Entry{future, 0}).first;
            load = true;
            // Drop the least recently used finished entries beyond the capacity
            while (entries.size() > capacity) {
                auto oldest = entries.end();
                for (auto e = entries.begin(); e != entries.end(); ++e) {
                    if (e != it &&
                        e->second.value.wait_for(std::chrono::seconds(0)) ==
                            std::future_status::ready &&
                        (oldest == entries.end() || e->second.used < oldest->second.used)) {
                        oldest = e;
                    }
                }
                if (oldest == entries.end()) {
                    break;
                }
                entries.erase(oldest);
            }
        }
        it->second.used = ++clock;
        future = it->second.value;
    }
    if (load) {
        try {
            promise.set_value(LoadCellTexture(files, rel));
        } catch (...) {
            promise.set_exception(std::current_exception());
        }
    }
    return future.get();
}

// ---------------------------------------------------------------------------------------------
// Pyramid

Pyramid::Pyramid(PyramidSpec spec_, CellCache& cache_) : spec{std::move(spec_)}, cache{cache_} {
    const auto& g = spec.grid;
    const int L = spec.level;
    const int n = 1 << L;
    world_per_px = g.side / (g.tile * n);
    rows_used = static_cast<int>((g.bounds[3] - g.bounds[1]) / (g.tile * world_per_px) + 0.999999);
    cols_used = static_cast<int>((g.bounds[2] - g.bounds[0]) / (g.tile * world_per_px) + 0.999999);
    unit_level = std::min(L, UnitLevel);
    k = 1 << (L - unit_level);
    ucols = (cols_used + k - 1) / k;
    urows = (rows_used + k - 1) / k;
    needs_low = spec.write_min < unit_level || (spec.count_min >= 0 && spec.count_min < unit_level);
    const int units = ucols * urows;
    states.assign(static_cast<std::size_t>(units), UnitState::Pending);
    written.assign(static_cast<std::size_t>(units), 0);
    masks.assign(static_cast<std::size_t>(units), std::nullopt);
    images.resize(static_cast<std::size_t>(units));
    have_image.assign(static_cast<std::size_t>(units), false);
    unit_cols.resize(static_cast<std::size_t>(units));
    unit_rows.resize(static_cast<std::size_t>(units));
    // The cells each unit samples
    for (int u = 0; u < units; ++u) {
        const int ux = u % ucols, uy = u / ucols;
        auto& cs = unit_cols[static_cast<std::size_t>(u)];
        auto& rs = unit_rows[static_cast<std::size_t>(u)];
        for (int tx = ux * k; tx < std::min(ux * k + k, cols_used); ++tx) {
            for (int x = 0; x < g.tile; ++x) {
                const auto s = Sample(tx, x, g.bounds[0], g.bounds[2]);
                if (s.cell >= 0 && std::find(cs.begin(), cs.end(), s.cell) == cs.end()) {
                    cs.push_back(s.cell);
                }
            }
        }
        for (int ty = uy * k; ty < std::min(uy * k + k, rows_used); ++ty) {
            for (int y = 0; y < g.tile; ++y) {
                const auto s = Sample(ty, y, g.bounds[1], g.bounds[3]);
                if (s.cell >= 0 && std::find(rs.begin(), rs.end(), s.cell) == rs.end()) {
                    rs.push_back(s.cell);
                }
            }
        }
    }
}

Pyramid::AxisSample Pyramid::Sample(int t, int i, double b0, double b1) const {
    // The same operations as tiles.build (int and float mixing included)
    const auto& g = spec.grid;
    const double w = b0 + (static_cast<double>(t * g.tile + i) + 0.5) * world_per_px;
    if (w >= b1) {
        return {-1, 0};
    }
    const int c = static_cast<int>(PyFloorDiv(w - b0, g.cell));
    const int spx = spec.source.Pixels();
    const int px = std::min(spx - 1, static_cast<int>((w - b0 - c * g.cell) / g.cell * spx));
    return {c, px};
}

bool Pyramid::Touches(int unit, const std::vector<CellId>& cells) const {
    const auto& cs = unit_cols[static_cast<std::size_t>(unit)];
    const auto& rs = unit_rows[static_cast<std::size_t>(unit)];
    return std::any_of(cells.begin(), cells.end(), [&](const CellId& id) {
        return std::find(cs.begin(), cs.end(), id.c) != cs.end() &&
               std::find(rs.begin(), rs.end(), id.r) != rs.end();
    });
}

void Pyramid::LoadState(Context& ctx) {
    const Json state = ctx.StateCopy().value(spec.state_key, Json::object());
    // A named copy: items() of the temporary value() returns would dangle inside the loop
    const Json units = state.value("units", Json::object());
    std::scoped_lock lk{mutex};
    for (const auto& [key, count] : units.items()) {
        const auto u = static_cast<std::size_t>(std::atoi(key.c_str()));
        if (u < states.size()) {
            states[u] = UnitState::Done;
            written[u] = static_cast<u64>(JsonInt(count));
        }
    }
    const Json saved_masks = state.value("masks", Json::object());
    for (const auto& [key, hex] : saved_masks.items()) {
        const auto u = static_cast<std::size_t>(std::atoi(key.c_str()));
        if (u < masks.size() && hex.is_string()) {
            masks[u] = TileMask::FromHex(hex.get<std::string>(),
                                         UnitTiles(static_cast<int>(u)).size());
        }
    }
    const auto low = state.value("low", Json(nullptr));
    if (low.is_number()) {
        low_done = true;
        low_written = static_cast<u64>(JsonInt(low));
        const Json lf = state.value("lowFiles", Json(nullptr));
        if (lf.is_array()) {
            low_files.emplace();
            for (const auto& f : lf) {
                if (f.is_string()) {
                    low_files->push_back(f.get<std::string>());
                }
            }
        }
    }
}

bool Pyramid::Done() const {
    std::scoped_lock lk{mutex};
    return std::all_of(states.begin(), states.end(),
                       [](UnitState s) { return s == UnitState::Done; }) &&
           (low_done || !needs_low);
}

u64 Pyramid::Tiles() const {
    std::scoped_lock lk{mutex};
    u64 n = low_written;
    for (const u64 w : written) {
        n += w;
    }
    return n;
}

void Pyramid::SaveUnit(Context& ctx, int unit, u64 count, const TileMask& mask) {
    ctx.UpdateState([&](Json& state) {
        auto& p = state[spec.state_key];
        if (!p.is_object()) {
            p = Json::object();
        }
        p["units"][std::to_string(unit)] = count;
        p["masks"][std::to_string(unit)] = mask.Hex();
    });
}

std::vector<Pyramid::TilePos> Pyramid::UnitTiles(int unit) const {
    // The same walk as ProcessUnit: the unit's tiles of the deepest level, then each level above
    // up to the unit's own, row by row; only the levels written
    std::vector<TilePos> out;
    const int ux = unit % ucols, uy = unit / ucols;
    int x0 = ux * k, y0 = uy * k;
    int w = std::min(x0 + k, cols_used) - x0, h = std::min(y0 + k, rows_used) - y0;
    for (int z = spec.level; z >= unit_level; --z) {
        if (z < spec.level) {
            w = (w + 1) / 2;
            h = (h + 1) / 2;
            x0 /= 2;
            y0 /= 2;
        }
        if (z < spec.write_min || z > spec.write_max) {
            continue;
        }
        for (int i = 0; i < w * h; ++i) {
            out.push_back({z, x0 + i % w, y0 + i / w});
        }
    }
    return out;
}

std::optional<std::vector<std::string>> Pyramid::Files() const {
    if (!Done()) {
        return std::nullopt;
    }
    std::vector<std::string> out;
    const auto name = [&](int z, int x, int y) {
        return spec.folder + "/" + std::to_string(z) + "/" + std::to_string(x) + "/" +
               std::to_string(y) + ".png";
    };
    std::scoped_lock lk{mutex};
    for (int u = 0; u < ucols * urows; ++u) {
        const auto& m = masks[static_cast<std::size_t>(u)];
        if (!m) {
            return std::nullopt;
        }
        const auto tiles = UnitTiles(u);
        for (std::size_t i = 0; i < tiles.size(); ++i) {
            if (m->Get(i)) {
                out.push_back(name(tiles[i].z, tiles[i].x, tiles[i].y));
            }
        }
    }
    if (needs_low && spec.write_min < unit_level) {
        if (!low_files) {
            return std::nullopt;
        }
        for (const auto& f : *low_files) {
            out.push_back(spec.folder + "/" + f + ".png");
        }
    }
    return out;
}

void Pyramid::Report(Context& ctx, bool final) {
    u64 done = 0, total = 0;
    {
        std::scoped_lock lk{mutex};
        for (const auto s : states) {
            done += s == UnitState::Done ? 1 : 0;
        }
        total = states.size();
        if (needs_low) {
            ++total;
            done += low_done ? 1 : 0;
        }
    }
    ctx.Progress(spec.label, done, total, final);
}

void Pyramid::WriteTile(Context& ctx, int z, int x, int y, const Image& img) const {
    const auto path = ctx.Out() / spec.folder / std::to_string(z) / std::to_string(x) /
                      (std::to_string(y) + ".png");
    if (!WritePng(path, img, ctx.PngLevel())) {
        throw std::runtime_error("cannot write " + path.string());
    }
}

Pyramid::UnitResult Pyramid::ProcessUnit(Context& ctx, int unit, bool write) {
    const auto& g = spec.grid;
    const int T = g.tile;
    const int L = spec.level;
    const int ux = unit % ucols, uy = unit / ucols;
    const int tx0 = ux * k, tx1 = std::min(tx0 + k, cols_used);
    const int ty0 = uy * k, ty1 = std::min(ty0 + k, rows_used);
    const int nx = tx1 - tx0, ny = ty1 - ty0;

    // Output columns and rows -> (cell, pixel in the cell picture)
    std::vector<AxisSample> colmap(static_cast<std::size_t>(nx) * T);
    std::vector<AxisSample> rowmap(static_cast<std::size_t>(ny) * T);
    for (int i = 0; i < nx * T; ++i) {
        colmap[static_cast<std::size_t>(i)] = Sample(tx0 + i / T, i % T, g.bounds[0], g.bounds[2]);
    }
    for (int i = 0; i < ny * T; ++i) {
        rowmap[static_cast<std::size_t>(i)] = Sample(ty0 + i / T, i % T, g.bounds[1], g.bounds[3]);
    }
    // The part of each cell picture the unit reads
    std::map<int, std::pair<int, int>> crange, rrange;
    for (const auto& s : colmap) {
        if (s.cell >= 0) {
            auto [it, fresh] = crange.try_emplace(s.cell, s.px, s.px);
            it->second.first = std::min(it->second.first, s.px);
            it->second.second = std::max(it->second.second, s.px);
        }
    }
    for (const auto& s : rowmap) {
        if (s.cell >= 0) {
            auto [it, fresh] = rrange.try_emplace(s.cell, s.px, s.px);
            it->second.first = std::min(it->second.first, s.px);
            it->second.second = std::max(it->second.second, s.px);
        }
    }
    struct Region {
        Image img;
        int x0 = 0, y0 = 0;
    };
    const int h = spec.source.halvings;
    const int spx = spec.source.Pixels();
    std::map<std::pair<int, int>, Region> regions;
    for (const auto& [r, ry] : rrange) {
        for (const auto& [c, cx] : crange) {
            ctx.CheckCancel();
            const auto mip = cache.Get(spec.source.path(c, r));
            if (!mip) {
                continue;
            }
            if ((mip->w >> h) != spx) {
                char msg[96];
                std::snprintf(msg, sizeof(msg), "map cell %s is %d px, expected %d",
                              g.CellName(c, r).c_str(), mip->w >> h, spx);
                throw FormatError(msg);
            }
            const int fx0 = cx.first << h, fx1 = (cx.second + 1) << h;
            const int fy0 = ry.first << h, fy1 = (ry.second + 1) << h;
            if (fy1 > mip->h) {
                throw FormatError("map cell " + g.CellName(c, r) + " has too few rows");
            }
            Image img = Bntx::DecodeRegion(*mip, fx0, fy0, fx1 - fx0, fy1 - fy0);
            for (int i = 0; i < h; ++i) {
                img = Half(img);
            }
            regions.emplace(std::pair{c, r}, Region{std::move(img), cx.first, ry.first});
        }
    }

    // The deepest level: nearest samples
    std::vector<Image> level(static_cast<std::size_t>(nx) * ny);
    std::vector<const Region*> by_col(static_cast<std::size_t>(g.Cols()), nullptr);
    for (int ty = 0; ty < ny; ++ty) {
        for (int tx = 0; tx < nx; ++tx) {
            Image t(T, T);
            int last_row_cell = INT_MIN;
            for (int y = 0; y < T; ++y) {
                const auto rs = rowmap[static_cast<std::size_t>(ty) * T + y];
                if (rs.cell < 0) {
                    continue;
                }
                if (rs.cell != last_row_cell) {
                    last_row_cell = rs.cell;
                    for (int c = 0; c < g.Cols(); ++c) {
                        const auto it = regions.find({c, rs.cell});
                        by_col[static_cast<std::size_t>(c)] = it == regions.end() ? nullptr : &it->second;
                    }
                }
                u8* o = t.Row(y);
                for (int x = 0; x < T; ++x) {
                    const auto cs = colmap[static_cast<std::size_t>(tx) * T + x];
                    if (cs.cell < 0) {
                        continue;
                    }
                    const Region* reg = by_col[static_cast<std::size_t>(cs.cell)];
                    if (reg == nullptr) {
                        continue;
                    }
                    std::memcpy(o + 4 * x,
                                reg->img.Row(rs.px - reg->y0) +
                                    static_cast<std::size_t>(cs.px - reg->x0) * 4,
                                4);
                }
            }
            if (!IsBlank(t)) {
                level[static_cast<std::size_t>(ty) * nx + tx] = std::move(t);
            }
        }
    }
    regions.clear();

    UnitResult result;
    result.mask = TileMask(write ? UnitTiles(unit).size() : 0);
    std::size_t bit = 0; // the position in UnitTiles(unit)
    const auto write_level = [&](int z, const std::vector<Image>& tiles, int w, int x0, int y0) {
        if (!write || z > spec.write_max) {
            return;
        }
        if (z < spec.write_min) {
            // Counted only
            if (spec.count_min >= 0 && z >= spec.count_min) {
                for (const auto& t : tiles) {
                    result.written += t.Empty() ? 0 : 1;
                }
            }
            return;
        }
        for (std::size_t i = 0; i < tiles.size(); ++i, ++bit) {
            if (!tiles[i].Empty()) {
                ctx.CheckCancel();
                WriteTile(ctx, z, x0 + static_cast<int>(i) % w, y0 + static_cast<int>(i) / w,
                          tiles[i]);
                ++result.written;
                result.mask.Set(bit);
            }
        }
    };
    write_level(L, level, nx, tx0, ty0);
    // Up to the unit's own level
    int w = nx, hh = ny, x0 = tx0, y0 = ty0;
    for (int z = L - 1; z >= unit_level; --z) {
        const int pw = (w + 1) / 2, ph = (hh + 1) / 2;
        std::vector<Image> parent(static_cast<std::size_t>(pw) * ph);
        for (int py = 0; py < ph; ++py) {
            for (int px = 0; px < pw; ++px) {
                std::array<const Image*, 4> q{};
                for (int i = 0; i < 4; ++i) {
                    const int cx = 2 * px + i % 2, cy = 2 * py + i / 2;
                    if (cx < w && cy < hh) {
                        const auto& child = level[static_cast<std::size_t>(cy) * w + cx];
                        q[i] = child.Empty() ? nullptr : &child;
                    }
                }
                parent[static_cast<std::size_t>(py) * pw + px] = Compose(q, T);
            }
        }
        level = std::move(parent);
        w = pw;
        hh = ph;
        x0 /= 2;
        y0 /= 2;
        write_level(z, level, w, x0, y0);
    }
    result.image = std::move(level.front());
    return result;
}

void Pyramid::BuildUnits(Context& ctx, bool priority_only) {
    const int units = ucols * urows;
    std::vector<int> order;
    u64 seen_version = ~u64{0};
    std::size_t next = 0;
    // Rebuilds the order of the pending units after the priority changed (under the mutex)
    const auto reorder = [&] {
        seen_version = ctx.PriorityVersion();
        const auto cells =
            spec.priority_layer.empty() ? ctx.Priority() : ctx.Priority(spec.priority_layer);
        std::vector<std::pair<int, int>> keyed;
        for (int u = 0; u < units; ++u) {
            if (states[static_cast<std::size_t>(u)] != UnitState::Pending) {
                continue;
            }
            int score = INT_MAX;
            for (std::size_t i = 0; i < cells.size(); ++i) {
                if (Touches(u, {cells[i]})) {
                    score = static_cast<int>(i);
                    break;
                }
            }
            if (priority_only && score == INT_MAX) {
                continue;
            }
            keyed.emplace_back(score, u);
        }
        std::stable_sort(keyed.begin(), keyed.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        order.clear();
        for (const auto& [score, u] : keyed) {
            order.push_back(u);
        }
        next = 0;
    };
    {
        std::scoped_lock lk{mutex};
        reorder();
        if (order.empty()) {
            return;
        }
    }
    RunWorkers(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), [&](int) {
        for (;;) {
            int unit = -1;
            {
                std::scoped_lock lk{mutex};
                if (seen_version != ctx.PriorityVersion()) {
                    reorder();
                }
                while (next < order.size() &&
                       states[static_cast<std::size_t>(order[next])] != UnitState::Pending) {
                    ++next;
                }
                if (next == order.size()) {
                    return;
                }
                unit = order[next++];
                states[static_cast<std::size_t>(unit)] = UnitState::Running;
            }
            UnitResult res;
            try {
                res = ProcessUnit(ctx, unit, true);
            } catch (...) {
                std::scoped_lock lk{mutex};
                states[static_cast<std::size_t>(unit)] = UnitState::Pending;
                throw;
            }
            {
                std::scoped_lock lk{mutex};
                states[static_cast<std::size_t>(unit)] = UnitState::Done;
                written[static_cast<std::size_t>(unit)] = res.written;
                masks[static_cast<std::size_t>(unit)] = res.mask;
                if (needs_low && !low_done) {
                    images[static_cast<std::size_t>(unit)] = std::move(res.image);
                    have_image[static_cast<std::size_t>(unit)] = true;
                }
            }
            SaveUnit(ctx, unit, res.written, res.mask);
            Report(ctx, false);
        }
    });
    Report(ctx, true);
}

void Pyramid::BuildLow(Context& ctx) {
    {
        std::scoped_lock lk{mutex};
        if (!needs_low || low_done) {
            return;
        }
    }
    // Every unit's own tile; the ones not kept are computed again without writing
    std::vector<int> missing;
    {
        std::scoped_lock lk{mutex};
        for (int u = 0; u < ucols * urows; ++u) {
            if (!have_image[static_cast<std::size_t>(u)]) {
                missing.push_back(u);
            }
        }
    }
    ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), static_cast<int>(missing.size()),
                [&](int i) {
                    const int u = missing[static_cast<std::size_t>(i)];
                    auto res = ProcessUnit(ctx, u, false);
                    std::scoped_lock lk{mutex};
                    images[static_cast<std::size_t>(u)] = std::move(res.image);
                    have_image[static_cast<std::size_t>(u)] = true;
                });
    const int T = spec.grid.tile;
    std::vector<Image> level;
    {
        std::scoped_lock lk{mutex};
        level = std::move(images);
        images.clear();
        images.resize(static_cast<std::size_t>(ucols) * urows);
        have_image.assign(have_image.size(), false);
    }
    u64 count = 0;
    std::vector<std::string> files;
    int w = ucols, hh = urows;
    for (int z = unit_level - 1; z >= 0; --z) {
        const int pw = (w + 1) / 2, ph = (hh + 1) / 2;
        std::vector<Image> parent(static_cast<std::size_t>(pw) * ph);
        for (int py = 0; py < ph; ++py) {
            for (int px = 0; px < pw; ++px) {
                std::array<const Image*, 4> q{};
                for (int i = 0; i < 4; ++i) {
                    const int cx = 2 * px + i % 2, cy = 2 * py + i / 2;
                    if (cx < w && cy < hh) {
                        const auto& child = level[static_cast<std::size_t>(cy) * w + cx];
                        q[i] = child.Empty() ? nullptr : &child;
                    }
                }
                auto& out = parent[static_cast<std::size_t>(py) * pw + px];
                out = Compose(q, T);
                if (!out.Empty() && z >= spec.write_min && z <= spec.write_max) {
                    WriteTile(ctx, z, px, py, out);
                    ++count;
                    files.push_back(std::to_string(z) + "/" + std::to_string(px) + "/" +
                                    std::to_string(py));
                } else if (!out.Empty() && spec.count_min >= 0 && z >= spec.count_min &&
                           z < spec.write_min) {
                    ++count;
                }
            }
        }
        level = std::move(parent);
        w = pw;
        hh = ph;
    }
    {
        std::scoped_lock lk{mutex};
        low_done = true;
        low_written = count;
        low_files = files;
    }
    ctx.UpdateState([&](Json& state) {
        auto& p = state[spec.state_key];
        if (!p.is_object()) {
            p = Json::object();
        }
        p["low"] = count;
        p["lowFiles"] = files;
    });
    Report(ctx, true);
}

void PrunePyramidFolder(Context& ctx, const std::string& folder,
                        const std::vector<const Pyramid*>& pyramids,
                        const std::set<std::string>& extra) {
    std::set<std::string> keep = extra;
    for (const Pyramid* p : pyramids) {
        const auto files = p->Files();
        if (!files) {
            ctx.Log(folder + ": not pruned (the tile list of an earlier version is not known)");
            return;
        }
        keep.insert(files->begin(), files->end());
    }
    PruneFolder(ctx.Out(), folder, keep, [&](const std::string& line) { ctx.Log(line); });
}

void PruneCellFolder(Context& ctx, const std::string& folder, const Json& masks,
                     const std::vector<std::string>& variants, int max_level, int vmin) {
    const auto tiles = CellVariantTiles(max_level, vmin);
    std::set<std::string> keep;
    for (const auto& v : variants) {
        const auto it = masks.is_object() ? masks.find(v) : masks.end();
        const auto mask = it != masks.end() && it->is_string()
                              ? TileMask::FromHex(it->get<std::string>(), tiles.size())
                              : std::nullopt;
        if (!mask) {
            ctx.Log(folder + ": not pruned (the tile list of " + v + " is not known)");
            return;
        }
        for (std::size_t i = 0; i < tiles.size(); ++i) {
            if (mask->Get(i)) {
                keep.insert(folder + "/" + v + "/" + tiles[i]);
            }
        }
    }
    PruneFolder(ctx.Out(), folder, keep, [&](const std::string& line) { ctx.Log(line); });
}

} // namespace CompanionAssets
