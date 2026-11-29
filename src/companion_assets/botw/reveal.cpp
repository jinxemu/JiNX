// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// What the game's map shows once towers are activated (botw/reveal.py). The game keeps a 15-bit
// mask (bit n-1 = tower n activated); each map cell has a finished picture for every subset of
// the towers that touch it: the plain one when all are on, "_0" when none is, "_<subset>"
// otherwise (cells and towers from UI/MapTex/MainFieldArea.byaml). This part writes:
//   tiles_hidden/  the "_0" pictures as a tile pyramid
//   tiles_cells/   per cell and proper subset s of its towers the picture "_<s>", a small pyramid
//                  each: <cell>_<s>/<z>/<x>/<y>.png, VTILE px tiles; meta.json has the masks
//   regions.json   per tower the outline of its region (where its picture differs from "_0")
//   labels.json    the area names with the region each lies in

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <system_error>

#include "companion_assets/botw/botw.h"
#include "companion_assets/msbt.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/trace.h"
#include "companion_assets/workers.h"

namespace CompanionAssets::Botw {

namespace {

constexpr int CellPx = 420;                  // a cell in the working raster: 2.4 units per pixel
constexpr double Unit = 1000.0 / CellPx;
constexpr int RasterW = 12 * CellPx, RasterH = 10 * CellPx;
constexpr int Threshold = 12;                // summed channel difference that counts as "differs"
constexpr int MinRing = 24;                  // pixels; smaller islands and holes are noise
constexpr double Eps = 1.0;                  // outline simplification, in raster pixels
constexpr int VTile = 375;                   // tile size of a cell's own pyramid
constexpr int VMin = -2;                     // the whole cell in one VTILE / 2^-z px tile
constexpr int Towers = 15;
constexpr const char* SourceText =
    "UI/MapTex/MainFieldArea.byaml, UI/MapTex/MainField/MapTex1_<cell>[_<subset>]";

using Cell = std::pair<int, int>; // (column, row)
using Diff = std::vector<u8>;     // CellPx * CellPx bytes, 1 = differs

std::string CellName(int c, int r) {
    return Grid().CellName(c, r);
}

// (column, row) sorted by row, then column
std::vector<std::pair<Cell, s64>> ByRow(const std::map<Cell, s64>& masks) {
    std::vector<std::pair<Cell, s64>> out(masks.begin(), masks.end());
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return std::pair{a.first.second, a.first.first} < std::pair{b.first.second, b.first.first};
    });
    return out;
}

// The proper nonempty subsets of a tower mask, as reveal.subsets lists them
std::vector<s64> Subsets(s64 mask) {
    std::vector<s64> out;
    for (s64 s = (mask - 1) & mask; s; s = (s - 1) & mask) {
        out.push_back(s);
    }
    return out;
}

std::string PyStr(const Json& v) {
    if (v.is_string()) {
        return v.get<std::string>();
    }
    if (v.is_null()) {
        return "None";
    }
    if (v.is_boolean()) {
        return v.get<bool>() ? "True" : "False";
    }
    if (v.is_number_float()) {
        return PyFloatRepr(v.get<double>());
    }
    return v.dump();
}

std::string Strip(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\n\r\f\v");
    if (a == std::string::npos) {
        return {};
    }
    const auto b = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(a, b - a + 1);
}

// A cell picture (840 px, halved to 420) as RGBA, or empty when the file is not there
Image LoadCell(GameFiles& files, int c, int r, const std::string& suffix) {
    const auto mip = LoadCellTexture(files, CellPath("MapTex1_", c, r, suffix));
    if (!mip) {
        return {};
    }
    Image img = Half(Bntx::Decode(*mip));
    if (img.w != CellPx) {
        char msg[96];
        std::snprintf(msg, sizeof(msg), "map cell %s is %d px, expected %d", CellName(c, r).c_str(),
                      mip->w, CellPx * 2);
        throw FormatError(msg);
    }
    return img;
}

Diff Differs(const Image& a, const Image& b) {
    Diff out(static_cast<std::size_t>(CellPx) * CellPx, 0);
    for (int y = 0; y < CellPx; ++y) {
        const u8* ra = a.Row(y);
        const u8* rb = b.Row(y);
        if (std::memcmp(ra, rb, static_cast<std::size_t>(CellPx) * 4) == 0) {
            continue;
        }
        for (int x = 0; x < CellPx; ++x) {
            const u8* p = ra + 4 * x;
            const u8* q = rb + 4 * x;
            if (std::memcmp(p, q, 4) != 0 &&
                std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2]) > Threshold) {
                out[static_cast<std::size_t>(y) * CellPx + x] = 1;
            }
        }
    }
    return out;
}

bool AnySet(const Diff& d) {
    return std::any_of(d.begin(), d.end(), [](u8 v) { return v != 0; });
}

u64 CountSet(const Diff& d) {
    return static_cast<u64>(std::count(d.begin(), d.end(), u8{1}));
}

// The towers in the order Python's dict has them (first appearance), each with its cells' diffs
using TowerDiffs = std::vector<std::pair<int, std::map<Cell, Diff>>>;

const std::map<Cell, Diff>* CellsOf(const TowerDiffs& diffs, int tower) {
    for (const auto& [t, cells] : diffs) {
        if (t == tower) {
            return &cells;
        }
    }
    return nullptr;
}

// The whole map for one tower, grown by a pixel (a 3 x 3 dilation) so neighboring regions overlap
std::vector<u8> Raster(const std::map<Cell, Diff>& cells) {
    std::vector<u8> g(static_cast<std::size_t>(RasterW) * RasterH, 0);
    for (const auto& [cell, d] : cells) {
        for (int y = 0; y < CellPx; ++y) {
            std::memcpy(g.data() + static_cast<std::size_t>(cell.second * CellPx + y) * RasterW +
                            cell.first * CellPx,
                        d.data() + static_cast<std::size_t>(y) * CellPx, CellPx);
        }
    }
    std::vector<u8> vert(g.size(), 0), out(g.size(), 0);
    for (int y = 0; y < RasterH; ++y) {
        const std::size_t o = static_cast<std::size_t>(y) * RasterW;
        for (int x = 0; x < RasterW; ++x) {
            u8 v = g[o + x];
            if (y) {
                v |= g[o - RasterW + x];
            }
            if (y + 1 < RasterH) {
                v |= g[o + RasterW + x];
            }
            vert[o + x] = v;
        }
        for (int x = 0; x < RasterW; ++x) {
            u8 v = vert[o + x];
            if (x) {
                v |= vert[o + x - 1];
            }
            if (x + 1 < RasterW) {
                v |= vert[o + x + 1];
            }
            out[o + x] = v;
        }
    }
    return out;
}

Json TowerPolygons(const std::map<Cell, Diff>* cells, u64& vertices) {
    Json out = Json::array();
    if (cells == nullptr) {
        return out;
    }
    for (const auto& ring : Trace::Rings(Raster(*cells), RasterW, RasterH)) {
        if (std::abs(Trace::Area(ring)) < MinRing) {
            continue;
        }
        const auto simple = Trace::Simplify(ring, Eps);
        if (simple.size() < 3) {
            continue;
        }
        Json flat = Json::array();
        for (const auto& p : simple) {
            flat.push_back(PyRound(-6000 + p.x * Unit, 1));
            flat.push_back(PyRound(-5000 + p.y * Unit, 1));
        }
        vertices += simple.size();
        out.push_back(std::move(flat));
    }
    return out;
}

std::string CellStates(const std::map<Cell, Diff>* cells) {
    std::string out;
    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 12; ++c) {
            u64 n = 0;
            if (cells != nullptr) {
                if (const auto it = cells->find({c, r}); it != cells->end()) {
                    n = CountSet(it->second);
                }
            }
            out.push_back(n == 0 ? '0' : n >= 0.98 * CellPx * CellPx ? '1' : '2');
        }
    }
    return out;
}

// The tower whose region holds world point (x, z): the nearest region pixel within `reach`
// pixels, else the tower with most pixels in the cell (reveal.region_at)
Json RegionAt(const TowerDiffs& diffs, double x, double z, int reach = 24) {
    const double fx = std::clamp((x + 6000) / Unit, -1e9, 1e9);
    const double fz = std::clamp((z + 5000) / Unit, -1e9, 1e9);
    const int px = std::clamp(static_cast<int>(fx), 0, RasterW - 1);
    const int pz = std::clamp(static_cast<int>(fz), 0, RasterH - 1);
    const int c = px / CellPx, r = pz / CellPx;
    int best = 0;
    double bd = 1e9;
    for (const auto& [tower, cells] : diffs) {
        for (int dc = -1; dc <= 1; ++dc) {
            for (int dr = -1; dr <= 1; ++dr) {
                const auto it = cells.find({c + dc, r + dr});
                if (it == cells.end()) {
                    continue;
                }
                const Diff& d = it->second;
                const int ox = (c + dc) * CellPx, oy = (r + dr) * CellPx;
                for (int yy = std::max(0, pz - reach); yy < std::min(RasterH, pz + reach + 1); ++yy) {
                    const int ly = yy - oy;
                    if (ly < 0 || ly >= CellPx) {
                        continue;
                    }
                    for (int xx = std::max(0, px - reach); xx < std::min(RasterW, px + reach + 1);
                         ++xx) {
                        const int lx = xx - ox;
                        if (lx >= 0 && lx < CellPx && d[static_cast<std::size_t>(ly) * CellPx + lx]) {
                            const int dist = (xx - px) * (xx - px) + (yy - pz) * (yy - pz);
                            if (dist < bd) {
                                best = tower;
                                bd = dist;
                            }
                        }
                    }
                }
            }
        }
    }
    if (best) {
        return best;
    }
    int cell_best = 0;
    s64 n_best = -1;
    for (const auto& [tower, cells] : diffs) {
        if (const auto it = cells.find({c, r}); it != cells.end()) {
            const auto n = static_cast<s64>(CountSet(it->second));
            if (n > n_best) {
                cell_best = tower;
                n_best = n;
            }
        }
    }
    return cell_best ? Json(cell_best) : Json(nullptr);
}

// The picture of a cell for tower subset s at px x px (reveal.load_variant)
Image LoadVariant(GameFiles& files, int c, int r, s64 s, int px) {
    static const SourceChoice sources[] = {{"MapTex1_", 840, 0}, {"MapTex_", 3000, 1}, {"MapTex_", 3000, 0}};
    const SourceChoice* pick = &sources[2];
    for (const auto& src : sources) {
        if ((src.px >> src.halvings) >= px) {
            pick = &src;
            break;
        }
    }
    const auto mip = LoadCellTexture(files, CellPath(pick->prefix, c, r, "_" + std::to_string(s)));
    if (!mip) {
        return {};
    }
    Image img = Bntx::Decode(*mip);
    for (int i = 0; i < pick->halvings; ++i) {
        img = Half(img);
    }
    return img.w == px ? img : Resize(img, px, px);
}

class RevealPart final : public Part {
public:
    RevealPart(int hidden_zoom_, int cells_zoom_)
        : hidden_zoom{hidden_zoom_}, cells_zoom{cells_zoom_} {}

    std::string_view Name() const override {
        return "reveal";
    }

    std::vector<std::string> Required() const override {
        return {"UI/MapTex/MainField", "Pack/Bootup.pack", "Pack/Bootup_USen.pack"};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out{"Pack/Bootup.pack", "Pack/Bootup_USen.pack"};
        const auto add = [&](std::string rel) {
            if (files.Exists(rel) && std::find(out.begin(), out.end(), rel) == out.end()) {
                out.push_back(std::move(rel));
            }
        };
        const auto table = CellTable(files);
        const int px = VTile << cells_zoom;
        for (const auto& [cell, mask] : ByRow(table)) {
            const auto [c, r] = cell;
            add(CellPath("MapTex1_", c, r, "_0"));
            std::vector<int> bits;
            for (int b = 0; b < Towers; ++b) {
                if (mask >> b & 1) {
                    bits.push_back(b);
                }
            }
            for (const int b : bits) {
                add(CellPath("MapTex1_", c, r, bits.size() == 1 ? "" : "_" + std::to_string(1 << b)));
            }
            for (const s64 s : Subsets(mask)) {
                const char* prefix = px <= 840 ? "MapTex1_" : "MapTex_";
                add(CellPath(prefix, c, r, "_" + std::to_string(s)));
            }
        }
        const auto g = Grid();
        for (int r = 0; r < g.rows; ++r) {
            for (int c = 0; c < g.Cols(); ++c) {
                add(CellPath(PickSource(std::min(5, hidden_zoom)).prefix, c, r, "_0"));
                if (hidden_zoom > 5) {
                    add(CellPath(PickSource(std::min(7, hidden_zoom + 1)).prefix, c, r, "_0"));
                }
            }
        }
        return out;
    }

    Json Options() const override {
        return Json{{"maxZoom", hidden_zoom}, {"cellsZoom", cells_zoom}};
    }

    void Build(Context& ctx, Stage stage) override {
        const auto t0 = std::chrono::steady_clock::now();
        switch (stage) {
        case Stage::Meta:
            BuildMeta(ctx);
            break;
        case Stage::Priority:
            break;
        case Stage::Main:
            hidden_lo->BuildUnits(ctx, false);
            hidden_lo->BuildLow(ctx);
            if (hidden_hi) {
                hidden_hi->BuildUnits(ctx, false);
            }
            break;
        case Stage::Rest: {
            BuildCells(ctx);
            // Complete: what an earlier build left (other zoom levels, cells, variants) goes
            std::vector<const Pyramid*> hp{hidden_lo.get()};
            if (hidden_hi) {
                hp.push_back(hidden_hi.get());
            }
            PrunePyramidFolder(ctx, "tiles_hidden", hp);
            const Json cell_masks = ctx.StateCopy().value("cellMasks", Json::object());
            PruneCellFolder(ctx, "tiles_cells", cell_masks, variants, cells_zoom, VMin);
            cache.reset();
            break;
        }
        }
        seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }

    Json Result() const override {
        u64 hidden = (hidden_lo ? hidden_lo->Tiles() : 0) + (hidden_hi ? hidden_hi->Tiles() : 0);
        return Json{{"regions", Towers},     {"vertices", vertices},  {"labels", label_count},
                    {"hiddenTiles", hidden}, {"hiddenMaxZoom", hidden_zoom},
                    {"cellPictures", variants.size()}, {"cellTiles", cell_tiles},
                    {"cellsMaxZoom", cells_zoom}};
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override;

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "tiles_hidden") + FolderBytes(out / "tiles_cells") +
               FileBytes(out / "regions.json") + FileBytes(out / "labels.json");
    }

private:
    static std::map<Cell, s64> CellTable(GameFiles& files);
    void BuildMeta(Context& ctx);
    TowerDiffs CellDiffs(Context& ctx, const std::map<Cell, s64>& masks);
    Json Labels(Context& ctx, const TowerDiffs& diffs);
    void BuildCells(Context& ctx);

    const int hidden_zoom;
    const int cells_zoom;
    double seconds = 0;
    u64 vertices = 0;
    u64 label_count = 0;
    u64 cell_tiles = 0;
    std::map<Cell, s64> masks;
    std::vector<std::string> variants; // "<cell>_<s>" with a picture, in the Python's order
    std::unique_ptr<CellCache> cache;
    std::unique_ptr<Pyramid> hidden_lo, hidden_hi;
};

std::map<Cell, s64> RevealPart::CellTable(GameFiles& files) {
    const Json doc = BymlLoad(files.Read("UI/MapTex/MainFieldArea.byaml"));
    if (!doc.is_object()) {
        throw FormatError("UI/MapTex/MainFieldArea.byaml: not a dictionary");
    }
    // name -> mask, in the order Python's dict gets them
    std::vector<std::pair<std::string, s64>> named;
    const auto set = [&](const std::string& name, s64 m, bool overwrite) {
        for (auto& [n, v] : named) {
            if (n == name) {
                if (overwrite) {
                    v = m;
                }
                return;
            }
        }
        named.emplace_back(name, m);
    };
    const Json mask = doc.value("Mask", Json(nullptr));
    if (mask.is_object()) {
        for (const auto& [name, m] : mask.items()) {
            set(name, JsonInt(m), true);
        }
    }
    const Json list = doc.value("List", Json(nullptr));
    if (list.is_array()) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (!list[i].is_array()) {
                continue;
            }
            for (const auto& name : list[i]) {
                set(PyStr(name), s64{1} << i, false);
            }
        }
    }
    std::map<Cell, s64> out;
    const auto g = Grid();
    for (const auto& [name, m] : named) {
        const auto col = name.empty() ? std::string::npos : g.columns.find(name[0]);
        int row = 0;
        bool ok = col != std::string::npos && name.size() > 2;
        for (std::size_t i = 2; ok && i < name.size(); ++i) {
            ok = name[i] >= '0' && name[i] <= '9';
            row = row * 10 + (name[i] - '0');
        }
        if (!ok) {
            throw FormatError("MainFieldArea.byaml: bad cell name " + name);
        }
        out[{static_cast<int>(col), row}] = m;
    }
    return out;
}

TowerDiffs RevealPart::CellDiffs(Context& ctx, const std::map<Cell, s64>& table) {
    const auto order = ByRow(table);
    std::vector<std::vector<std::pair<int, Diff>>> per_cell(order.size());
    ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), static_cast<int>(order.size()),
                [&](int i) {
                    const auto [cell, mask] = order[static_cast<std::size_t>(i)];
                    const auto [c, r] = cell;
                    const Image zero = LoadCell(ctx.Files(), c, r, "_0");
                    if (zero.Empty()) {
                        return;
                    }
                    std::vector<int> bits;
                    for (int b = 0; b < Towers; ++b) {
                        if (mask >> b & 1) {
                            bits.push_back(b);
                        }
                    }
                    for (const int b : bits) {
                        const Image pic = LoadCell(ctx.Files(), c, r,
                                                   bits.size() == 1 ? "" : "_" + std::to_string(1 << b));
                        if (pic.Empty()) {
                            ctx.Log("reveal: no picture for " + CellName(c, r) + " with tower " +
                                    std::to_string(b + 1) + " alone");
                            continue;
                        }
                        auto d = Differs(zero, pic);
                        if (AnySet(d)) {
                            per_cell[static_cast<std::size_t>(i)].emplace_back(b + 1, std::move(d));
                        }
                    }
                });
    TowerDiffs out;
    for (std::size_t i = 0; i < order.size(); ++i) {
        for (auto& [tower, d] : per_cell[i]) {
            auto it = std::find_if(out.begin(), out.end(),
                                   [&](const auto& e) { return e.first == tower; });
            if (it == out.end()) {
                out.emplace_back(tower, std::map<Cell, Diff>{});
                it = out.end() - 1;
            }
            it->second[order[i].first] = std::move(d);
        }
    }
    return out;
}

Json RevealPart::Labels(Context& ctx, const TowerDiffs& diffs) {
    const Json rec = BymlLoad(ctx.Files().Read("Map/MainField/Location.smubin"));
    const Sarc msgs{ctx.Files().Read("Message/Msg_USen.product.ssarc")};
    const auto names = Msbt::Parse(msgs.Get("StaticMsg/LocationMarker.msbt"));
    if (!rec.is_array()) {
        throw FormatError("Map/MainField/Location.smubin: not a list");
    }
    const auto lookup = [&](const std::string& key) -> std::string {
        const auto it = names.find(key);
        return it == names.end() ? std::string{} : it->second;
    };
    Json out = Json::array();
    for (std::size_t i = 0; i < rec.size(); ++i) {
        const Json& m = rec[i];
        if (!m.is_object()) {
            throw FormatError("Map/MainField/Location.smubin: an entry is not a dictionary");
        }
        const Json mid = m.value("MessageID", Json(nullptr));
        Json t = m.value("Translate", Json(nullptr));
        if (!t.is_object() || t.empty()) {
            t = Json::object();
        }
        std::string nm = mid.is_string() ? lookup(mid.get<std::string>()) : std::string{};
        if (nm.empty()) {
            nm = lookup(Strip(PyStr(mid)));
        }
        if (nm.empty()) {
            continue;
        }
        const double x = JsonFloat(t.value("X", Json(0.0)));
        const double z = JsonFloat(t.value("Z", Json(0.0)));
        out.push_back(Json{{"id", Strip(PyStr(mid)) + "#" + std::to_string(i)},
                           {"name", nm},
                           {"x", PyRound(x, 1)},
                           {"z", PyRound(z, 1)},
                           {"showLevel", JsonInt(m.value("ShowLevel", Json(0)))},
                           {"type", JsonInt(m.value("Type", Json(0)))},
                           {"region", RegionAt(diffs, x, z)}});
    }
    return out;
}

void RevealPart::BuildMeta(Context& ctx) {
    auto& files = ctx.Files();
    masks = CellTable(files);
    ctx.Log("reveal: " + std::to_string(masks.size()) + " cells");
    {
        const auto diffs = CellDiffs(ctx, masks);
        // The towers' outlines, one tower per worker
        std::vector<Json> polys(Towers);
        std::vector<u64> verts(Towers, 0);
        ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), Towers, [&](int i) {
            polys[static_cast<std::size_t>(i)] =
                TowerPolygons(CellsOf(diffs, i + 1), verts[static_cast<std::size_t>(i)]);
        });
        Json regions = Json::array();
        vertices = 0;
        for (int n = 1; n <= Towers; ++n) {
            char id[8];
            std::snprintf(id, sizeof(id), "rg:%02d", n);
            vertices += verts[static_cast<std::size_t>(n - 1)];
            regions.push_back(Json{{"id", id},
                                   {"tower", n},
                                   {"cells", CellStates(CellsOf(diffs, n))},
                                   {"polygons", std::move(polys[static_cast<std::size_t>(n - 1)])}});
        }
        const auto g = Grid();
        const Json doc{{"version", 1},
                       {"source", SourceText},
                       {"bounds", Json::array({-6000, -5000, 6000, 5000})},
                       {"grid", Json{{"columns", g.columns}, {"rows", 10}, {"cell", g.cell}}},
                       {"regions", std::move(regions)}};
        WritePyJson(ctx.Out() / "regions.json", doc, JsonStyle::Compact, false);
        ctx.Progress("regions", 1, 1, true);

        const Json labs = Labels(ctx, diffs);
        label_count = labs.size();
        const Json ldoc{
            {"version", 1},
            {"source", "Map/MainField/Location.smubin; names StaticMsg/LocationMarker.msbt (USen)"},
            {"showLevel", "bit k = shown at zoom step k (0 whole map .. 3 closest); the game "
                          "shows a 4 as 4|8"},
            {"labels", labs}};
        WritePyJson(ctx.Out() / "labels.json", ldoc, JsonStyle::Compact, false);
        ctx.Progress("labels", 1, 1, true);
    }

    // The hidden look's layout. Like the game, the coarse levels come from the 840 px pictures
    // (their grid lines stay bold), the finest from the big ones, built a level deeper and that
    // level not written, so it is a box average.
    const int lo_level = std::min(5, hidden_zoom);
    Json hmeta = TilesMeta(lo_level);
    if (hidden_zoom > 5) {
        hmeta["maxZoom"] = hidden_zoom;
        hmeta["source"] = hmeta["source"].get<std::string>() +
                          "; levels 6 and up from MapTex_ (3000 px per 1000 units)";
    }
    WritePyJson(ctx.Out() / "tiles_hidden" / "meta.json", hmeta, JsonStyle::Indent1, true);

    // The partly revealed cells' pictures: the list is known now, the tiles come last
    variants.clear();
    Json mjson = Json::object();
    for (const auto& [cell, m] : masks) {
        mjson[CellName(cell.first, cell.second)] = m;
    }
    const int px = VTile << cells_zoom;
    for (const auto& [cell, m] : ByRow(masks)) {
        for (const s64 s : Subsets(m)) {
            const char* prefix = px <= 840 ? "MapTex1_" : "MapTex_";
            if (files.Exists(CellPath(prefix, cell.first, cell.second, "_" + std::to_string(s)))) {
                variants.push_back(CellName(cell.first, cell.second) + "_" + std::to_string(s));
            }
        }
    }
    const Json cmeta{{"version", 1},      {"tileSize", VTile},       {"minZoom", VMin},
                     {"maxZoom", cells_zoom}, {"cell", 1000.0},      {"masks", mjson},
                     {"variants", variants},  {"source", SourceText}};
    WritePyJson(ctx.Out() / "tiles_cells" / "meta.json", cmeta, JsonStyle::Compact, false);

    cache = std::make_unique<CellCache>(files, static_cast<std::size_t>(ctx.Jobs()) * 4 + 8);
    const auto make = [&](int level, int wmin, int wmax, const std::string& key) {
        const auto s = PickSource(level);
        PyramidSpec spec;
        spec.folder = "tiles_hidden";
        spec.state_key = key;
        spec.label = "tiles_hidden";
        spec.grid = Grid();
        spec.source.path = [prefix = s.prefix](int c, int r) { return CellPath(prefix, c, r, "_0"); };
        spec.source.cell_px = s.px;
        spec.source.halvings = s.halvings;
        spec.level = level;
        spec.write_min = wmin;
        spec.write_max = wmax;
        auto p = std::make_unique<Pyramid>(std::move(spec), *cache);
        p->LoadState(ctx);
        return p;
    };
    hidden_lo = make(lo_level, 0, lo_level, "hidden");
    if (hidden_zoom > 5) {
        hidden_hi = make(std::min(7, hidden_zoom + 1), 6, hidden_zoom, "hidden_hi");
    }
}

void RevealPart::BuildCells(Context& ctx) {
    // Python's order, with the priority cells' pictures first
    struct Job {
        int c, r;
        s64 s;
        std::string key;
    };
    std::vector<Job> jobs;
    for (const auto& [cell, m] : ByRow(masks)) {
        for (const s64 s : Subsets(m)) {
            auto key = CellName(cell.first, cell.second) + "_" + std::to_string(s);
            if (std::find(variants.begin(), variants.end(), key) != variants.end()) {
                jobs.push_back({cell.first, cell.second, s, std::move(key)});
            }
        }
    }
    const auto prio = ctx.Priority();
    const auto rank = [&](const Job& j) {
        for (std::size_t i = 0; i < prio.size(); ++i) {
            if (prio[i].c == j.c && prio[i].r == j.r) {
                return static_cast<int>(i);
            }
        }
        return static_cast<int>(prio.size());
    };
    std::stable_sort(jobs.begin(), jobs.end(),
                     [&](const Job& a, const Job& b) { return rank(a) < rank(b); });

    const Json state = ctx.StateCopy().value("cells", Json::object());
    std::vector<std::size_t> todo;
    std::mutex mutex;
    u64 done = 0;
    cell_tiles = 0;
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        if (state.contains(jobs[i].key)) {
            cell_tiles += static_cast<u64>(JsonInt(state[jobs[i].key]));
            ++done;
        } else {
            todo.push_back(i);
        }
    }
    const int px = VTile << cells_zoom;
    const auto out = ctx.Out() / "tiles_cells";
    ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), static_cast<int>(todo.size()),
                [&](int t) {
                    const Job& job = jobs[todo[static_cast<std::size_t>(t)]];
                    Image img = LoadVariant(ctx.Files(), job.c, job.r, job.s, px);
                    u64 files = 0;
                    // The positions of CellVariantTiles, and which of them are written (for pruning)
                    TileMask mask(CellVariantTiles(cells_zoom, VMin).size());
                    std::size_t pos = 0;
                    const auto write = [&](const std::filesystem::path& path, const Image& tile) {
                        ctx.CheckCancel();
                        if (!WritePng(path, tile, ctx.PngLevel())) {
                            throw std::runtime_error("cannot write " + path.string());
                        }
                        ++files;
                        mask.Set(pos - 1);
                    };
                    if (!img.Empty()) {
                        Image base;
                        for (int z = cells_zoom; z >= 0; --z) {
                            const int k = 1 << z;
                            for (int ty = 0; ty < k; ++ty) {
                                for (int tx = 0; tx < k; ++tx) {
                                    const Image tile = Crop(img, tx * VTile, ty * VTile, VTile, VTile);
                                    ++pos;
                                    if (!IsBlank(tile)) {
                                        write(out / job.key / std::to_string(z) / std::to_string(tx) /
                                                  (std::to_string(ty) + ".png"),
                                              tile);
                                    }
                                }
                            }
                            if (z == 0) {
                                base = img;
                            } else {
                                img = Half(img);
                            }
                        }
                        for (int z = -1; z >= VMin; --z) {
                            const int sz = std::max(1, VTile >> -z);
                            const Image tile = Resize(base, sz, sz);
                            ++pos;
                            if (!IsBlank(tile)) {
                                write(out / job.key / std::to_string(z) / "0" / "0.png", tile);
                            }
                        }
                    }
                    ctx.UpdateState([&](Json& st) {
                        st["cells"][job.key] = files;
                        st["cellMasks"][job.key] = mask.Hex();
                    });
                    u64 now_done;
                    {
                        std::scoped_lock lk{mutex};
                        cell_tiles += files;
                        now_done = ++done;
                    }
                    ctx.Progress("tiles_cells", now_done, jobs.size());
                });
    ctx.Progress("tiles_cells", jobs.size(), jobs.size(), true);
}

std::vector<std::string> RevealPart::Check(const std::filesystem::path& out) const {
    auto probs = CheckPyramid(out, "tiles_hidden");
    // check_cells
    {
        const Json meta = ReadJsonFile(out / "tiles_cells" / "meta.json");
        if (!meta.is_object()) {
            probs.push_back("tiles_cells/meta.json: missing or not JSON");
        } else {
            const Json cm = meta.value("masks", Json::object());
            if (!cm.is_object() || cm.empty()) {
                probs.push_back("tiles_cells/meta.json: no cell masks");
            }
            std::set<std::string> want, have;
            if (cm.is_object()) {
                for (const auto& [name, m] : cm.items()) {
                    for (const s64 s : Subsets(JsonInt(m))) {
                        want.insert(name + "_" + std::to_string(s));
                    }
                }
            }
            for (const auto& v : meta.value("variants", Json::array())) {
                if (v.is_string()) {
                    have.insert(v.get<std::string>());
                }
            }
            std::vector<std::string> lacking;
            std::set_difference(want.begin(), want.end(), have.begin(), have.end(),
                                std::back_inserter(lacking));
            if (!lacking.empty()) {
                probs.push_back("tiles_cells: " + std::to_string(lacking.size()) +
                                " cell pictures missing, e.g. " + lacking.front());
            }
            const std::vector<std::string> sorted(have.begin(), have.end());
            const std::size_t step = std::max<std::size_t>(1, sorted.size() / 40);
            std::error_code ec;
            for (std::size_t i = 0; i < sorted.size(); i += step) {
                if (!std::filesystem::is_regular_file(out / "tiles_cells" / sorted[i] / "0" / "0" / "0.png", ec)) {
                    probs.push_back("tiles_cells/" + sorted[i] + "/0/0/0.png missing");
                }
            }
        }
    }
    const Json doc = ReadJsonFile(out / "regions.json");
    if (!doc.is_object()) {
        probs.push_back("regions.json: missing or not JSON");
        return probs;
    }
    const Json regs = doc.value("regions", Json::array());
    bool ids_ok = regs.is_array() && regs.size() == Towers;
    for (std::size_t i = 0; ids_ok && i < regs.size(); ++i) {
        char id[8];
        std::snprintf(id, sizeof(id), "rg:%02d", static_cast<int>(i + 1));
        ids_ok = regs[i].is_object() && regs[i].value("id", "") == id;
    }
    if (!ids_ok) {
        probs.push_back("regions.json: not the 15 regions rg:01..rg:15");
    }
    for (const auto& r : regs) {
        if (!r.is_object()) {
            continue;
        }
        const auto id = r.value("id", "");
        const Json polys = r.value("polygons", Json::array());
        if (!polys.is_array() || polys.empty()) {
            probs.push_back("regions.json: " + id + " has no outline");
        }
        if (r.value("cells", "").size() != 120) {
            probs.push_back("regions.json: " + id + " cell table is not 120 long");
        }
        for (const auto& p : polys) {
            if (!p.is_array() || p.size() < 6 || p.size() % 2) {
                probs.push_back("regions.json: " + id + " has a bad outline");
                break;
            }
            bool inside = true;
            for (std::size_t i = 0; i + 1 < p.size(); i += 2) {
                const double x = JsonFloat(p[i]), z = JsonFloat(p[i + 1]);
                inside = inside && x >= -6001 && x <= 6001 && z >= -5001 && z <= 5001;
            }
            if (!inside) {
                probs.push_back("regions.json: " + id + " outline outside the map");
                break;
            }
        }
    }
    const Json ldoc = ReadJsonFile(out / "labels.json");
    if (!ldoc.is_object()) {
        probs.push_back("labels.json: missing or not JSON");
        return probs;
    }
    const Json labs = ldoc.value("labels", Json::array());
    if (!labs.is_array() || labs.empty()) {
        probs.push_back("labels.json: no labels");
    }
    for (const auto& l : labs) {
        const Json reg = l.is_object() ? l.value("region", Json(nullptr)) : Json(nullptr);
        if (!reg.is_null() && (!reg.is_number_integer() || JsonInt(reg) < 1 || JsonInt(reg) > 15)) {
            probs.push_back("labels.json: " + l.value("id", "") + " has region " + reg.dump());
        }
    }
    return probs;
}

} // Anonymous namespace

std::unique_ptr<Part> MakeRevealPart(const Json& options) {
    const int hz = static_cast<int>(JsonInt(options.value("maxZoom", Json(6)), 6));
    const int cz = static_cast<int>(JsonInt(options.value("cellsZoom", Json(1)), 1));
    return std::make_unique<RevealPart>(std::clamp(hz, 3, 7), std::clamp(cz, 0, 3));
}

} // namespace CompanionAssets::Botw
