// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// What the map shows once the player has revealed some of it (totk/reveal.py).
//
// Surface and sky: the game keeps one flag per Skyview Tower region (15, rg:01..rg:15 = the
// OpenMask numbers) and every cell has a finished picture for every state of the regions it
// touches (mapdata.cpp). Per layer:
//   tiles_hidden/  the unrevealed look (all letters F) as a tile pyramid
//   tiles_cells/   per cell and proper subset s of its regions the picture for s, a pyramid of its
//                  own (<cell>_<s>/<z>/<x>/<y>.png), meta.json with every cell's mask
//   regions.json   each region's outline (traced from its OpenMask picture), the cells it touches
//   labels.json    the area names (LocationArea District and Spot* markers, English names)
// Depths: no regions. tiles_hidden/ is the unrevealed look (the surface's north-west cell
// everywhere), reveal.json lists the Lightroots whose circles uncover the map, labels.json.

#include <algorithm>
#include <chrono>
#include <mutex>
#include <set>

#include "companion_assets/bntx.h"
#include "companion_assets/botw/botw.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/totk/totk.h"
#include "companion_assets/trace.h"
#include "companion_assets/workers.h"

namespace CompanionAssets::Totk {

namespace {

constexpr int VTile = 375;
constexpr int VMin = -2;
constexpr int MinRing = 24;   // mask pixels (135 per cell); smaller islands and holes are noise
constexpr double Eps = 1.0;   // outline simplification, in mask pixels
constexpr int RasterW = 12 * MaskPx, RasterH = 10 * MaskPx;
constexpr double Unit = 1000.0 / MaskPx;
constexpr std::string_view SourceText =
    "UI/Map/MainField/<G|S>_<col>-<row>_<lod>_<letters>[_<state>], UI/Map/MainFieldOpenMask/G_OpenMask_NN";
constexpr std::string_view ShowLevelText = "bit k = shown at zoom step k (0 whole map .. 3 closest)";
const std::vector<std::string> RegionLayers{"surface", "sky"};

using Cell = std::pair<int, int>;

// The proper nonempty subsets of a mask, as reveal.subsets lists them
std::vector<s64> Subsets(s64 mask) {
    std::vector<s64> out;
    for (s64 s = (mask - 1) & mask; s; s = (s - 1) & mask) {
        out.push_back(s);
    }
    return out;
}

// The letters of the picture for region subset s: T for a revealed region (and for a letter no
// region was found for), F for the others
std::string VariantLetters(const std::vector<int>& letters, s64 s) {
    std::string out;
    for (const int nn : letters) {
        out.push_back(nn == 0 || ((s >> (nn - 1)) & 1) ? 'T' : 'F');
    }
    return out;
}

// (column, row) sorted by row, then column
std::vector<std::pair<Cell, s64>> ByRow(const std::map<Cell, s64>& masks) {
    std::vector<std::pair<Cell, s64>> out(masks.begin(), masks.end());
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return std::make_pair(a.first.second, a.first.first) <
               std::make_pair(b.first.second, b.first.first);
    });
    return out;
}

// A picture with its state's all-revealed one (whose existence decides the state), for InputFiles
void AddWithState(const LodVariants* v, const std::string& letters, std::vector<std::string>& out) {
    if (v == nullptr) {
        return;
    }
    const auto n = letters.size();
    const auto state = n ? PickState(*v, n) : std::optional<std::string>{""};
    if (!state) {
        return;
    }
    if (n) {
        out.push_back(v->at({std::string(n, 'T'), *state}));
    }
    if (const auto it = v->find({letters, *state}); it != v->end()) {
        out.push_back(it->second);
    }
}

class RevealPart final : public Part {
public:
    RevealPart(int hidden_zoom_, int cells_zoom_)
        : hidden_zoom{hidden_zoom_}, cells_zoom{cells_zoom_} {}

    std::string_view Name() const override {
        return "reveal";
    }

    std::vector<std::string> Required() const override {
        return {std::string{ZsDicFile}, std::string{MapDir}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override;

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
            // The unrevealed look everywhere, the player's layer first
            for (const auto& layer : LayerOrder(ctx)) {
                auto& h = hidden.at(layer);
                h.lo->BuildUnits(ctx, false);
                h.lo->BuildLow(ctx);
                if (h.hi) {
                    h.hi->BuildUnits(ctx, false);
                    h.hi->BuildLow(ctx); // counted only, as the Python counts its tiles
                }
            }
            break;
        case Stage::Rest: {
            for (const auto& layer : LayerOrder(ctx)) {
                if (layer != "depths") {
                    BuildCells(ctx, layer);
                }
            }
            // Complete: what an earlier build left (other zoom levels, cells, variants) goes
            const Json state = ctx.StateCopy();
            for (const auto& [layer, h] : hidden) {
                std::vector<const Pyramid*> hp{h.lo.get()};
                if (h.hi) {
                    hp.push_back(h.hi.get());
                }
                PrunePyramidFolder(ctx, layer + "/tiles_hidden", hp);
            }
            for (const auto& [layer, li] : layer_info) {
                if (layer != "depths") {
                    const Json cell_masks = state.value(layer + "_cells_masks", Json::object());
                    PruneCellFolder(ctx, layer + "/tiles_cells", cell_masks, li.variants,
                                    cells_zoom, VMin);
                }
            }
            cache.reset();
            break;
        }
        }
        seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }

    Json Result() const override {
        Json out{{"regions", region_result}};
        for (const auto& layer : RegionLayers) {
            const auto it = layer_info.find(layer);
            if (it == layer_info.end()) {
                continue;
            }
            const auto& li = it->second;
            out[layer] = Json{{"labels", li.labels},
                              {"hiddenTiles", HiddenTiles(layer)},
                              {"cellsWithoutRegions", li.without_regions},
                              {"cellPictures", li.variants.size()},
                              {"cellTiles", li.cell_tiles},
                              {"cellsMaxZoom", cells_zoom}};
        }
        if (const auto it = layer_info.find("depths"); it != layer_info.end()) {
            out["depths"] = Json{{"labels", it->second.labels},
                                 {"hiddenTiles", HiddenTiles("depths")},
                                 {"circles", circles}};
        }
        return out;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override;

    u64 Bytes(const std::filesystem::path& out) const override {
        u64 total = 0;
        for (const auto& layer : {"surface", "sky", "depths"}) {
            const auto ld = out / layer;
            total += FolderBytes(ld / "tiles_hidden") + FolderBytes(ld / "tiles_cells");
            for (const char* f : {"regions.json", "labels.json", "reveal.json"}) {
                total += FileBytes(ld / f);
            }
        }
        return total;
    }

private:
    struct LayerInfo {
        u64 labels = 0;
        u64 without_regions = 0;
        std::map<Cell, s64> masks;
        std::vector<std::string> variants; // "<cell>_<s>" with a picture, sorted
        struct Job {
            int c, r;
            s64 s;
            std::string key, file;
        };
        std::vector<Job> jobs; // in the Python's order (by row)
        u64 cell_tiles = 0;
    };
    struct Hidden {
        std::unique_ptr<Pyramid> lo, hi;
    };

    void BuildMeta(Context& ctx);
    void BuildCells(Context& ctx, const std::string& layer);
    u64 HiddenTiles(const std::string& layer) const {
        const auto it = hidden.find(layer);
        if (it == hidden.end()) {
            return 0;
        }
        return (it->second.lo ? it->second.lo->Tiles() : 0) + (it->second.hi ? it->second.hi->Tiles() : 0);
    }
    std::map<Cell, s64> CellMasks(const Analysis& an, const Catalog& cat, const std::string& layer) const;
    std::unique_ptr<Pyramid> MakeHidden(Context& ctx, const std::shared_ptr<const Catalog>& cat,
                                        const std::string& layer, int level, int wmin, int wmax,
                                        int count_min, const std::string& key);

    const int hidden_zoom;
    const int cells_zoom;
    double seconds = 0;
    Json region_result = Json::object();
    u64 circles = 0;
    std::map<std::string, LayerInfo> layer_info;
    std::map<std::string, Hidden> hidden;
    std::unique_ptr<CellCache> cache;
};

std::map<Cell, s64> RevealPart::CellMasks(const Analysis& an, const Catalog& cat,
                                          const std::string& layer) const {
    // Bit nn-1 for each region that has a letter in the cell; a cell whose number of letters in
    // this layer is not the one found from the surface stays 0
    std::map<Cell, s64> out;
    const auto& cells = cat.Of(LayerPrefix(layer));
    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 12; ++c) {
            s64 m = 0;
            const auto it = an.letters.find({c, r});
            if (it != an.letters.end() && !it->second.empty() &&
                LetterCount(cells, c, r) == it->second.size()) {
                for (const int nn : it->second) {
                    if (nn) {
                        m |= s64{1} << (nn - 1);
                    }
                }
            }
            out[{c, r}] = m;
        }
    }
    return out;
}

std::vector<std::string> RevealPart::InputFiles(GameFiles& files) {
    const auto cat = LoadCatalog(files);
    std::vector<std::string> rels = AnalysisFiles(cat);
    for (auto& f : PlaceFiles()) {
        rels.push_back(std::move(f));
    }
    std::vector<int> lods{PickSource(std::min(5, hidden_zoom)).lod};
    if (hidden_zoom > 5) {
        lods.push_back(PickSource(hidden_zoom).lod);
    }
    for (const auto& layer : RegionLayers) {
        const char prefix = LayerPrefix(layer);
        for (int r = 0; r < 10; ++r) {
            for (int c = 0; c < 12; ++c) {
                for (const int lod : lods) {
                    const auto* v = cat.Variants(prefix, c, r, lod);
                    if (v != nullptr) {
                        AddWithState(v, std::string(MaxLetters(*v), 'F'), rels);
                    }
                }
                // The letter count over all lods decides the cell's mask: one picture with the
                // most letters
                const auto& cells = cat.Of(prefix);
                if (const auto it = cells.find({c, r}); it != cells.end()) {
                    const auto n = LetterCount(cells, c, r);
                    bool done = false;
                    for (const auto& [lod, v] : it->second) {
                        for (const auto& [key, file] : v) {
                            if (!done && key.first.size() == n) {
                                rels.push_back(file);
                                done = true;
                            }
                        }
                    }
                }
            }
        }
    }
    for (const int lod : lods) {
        if (auto f = DepthsHiddenFile(cat, lod); !f.empty()) {
            rels.push_back(std::move(f));
        }
    }
    // The partly revealed cells' pictures
    const auto an_files = [&]() -> std::optional<Analysis> {
        try {
            return Analyze(files, cat, [](const std::string&) {});
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }();
    if (an_files) {
        for (const auto& layer : RegionLayers) {
            const char prefix = LayerPrefix(layer);
            for (const auto& [cell, m] : ByRow(CellMasks(*an_files, cat, layer))) {
                if (!m) {
                    continue;
                }
                const auto& letters = an_files->letters.at(cell);
                const auto* v = cat.Variants(prefix, cell.first, cell.second, 0);
                for (const s64 s : Subsets(m)) {
                    AddWithState(v, VariantLetters(letters, s), rels);
                }
            }
        }
    }
    auto out = Stored(files, rels);
    out.insert(out.begin(), std::string{ZsDicFile});
    return out;
}

std::unique_ptr<Pyramid> RevealPart::MakeHidden(Context& ctx, const std::shared_ptr<const Catalog>& cat,
                                                const std::string& layer, int level, int wmin, int wmax,
                                                int count_min, const std::string& key) {
    const auto s = PickSource(level);
    PyramidSpec spec;
    spec.folder = layer + "/tiles_hidden";
    spec.state_key = key;
    spec.label = layer + "/tiles_hidden";
    spec.grid = Grid();
    if (layer == "depths") {
        spec.source.path = [cat, lod = s.lod](int, int) { return DepthsHiddenFile(*cat, lod); };
    } else {
        spec.source.path = [cat, layer, lod = s.lod](int c, int r) {
            return LayerFile(*cat, layer, false, c, r, lod);
        };
    }
    spec.source.cell_px = s.lod == 0 ? 3000 : 840;
    spec.source.halvings = s.halvings;
    spec.level = level;
    spec.write_min = wmin;
    spec.write_max = wmax;
    spec.count_min = count_min;
    spec.priority_layer = layer;
    auto p = std::make_unique<Pyramid>(std::move(spec), *cache);
    p->LoadState(ctx);
    return p;
}

void RevealPart::BuildMeta(Context& ctx) {
    auto& files = ctx.Files();
    const auto cat = std::make_shared<const Catalog>(LoadCatalog(files));
    const auto an = Analyze(files, *cat, [&](const std::string& line) { ctx.Log(line); });

    // The 15 masks laid in the world grid (135 px per cell)
    std::vector<std::vector<u8>> rasters(Regions);
    ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), Regions, [&](int i) {
        const auto& m = an.masks[static_cast<std::size_t>(i)];
        const auto [ox, oy] = an.placement[static_cast<std::size_t>(i)];
        auto& raster = rasters[static_cast<std::size_t>(i)];
        raster.assign(static_cast<std::size_t>(RasterW) * RasterH, 0);
        for (int y = 0; y < m.h; ++y) {
            const int ry = oy * MaskPx + y;
            for (int x = 0; x < m.w; ++x) {
                const int rx = ox * MaskPx + x;
                if (m.alpha[static_cast<std::size_t>(y) * m.w + x] > 128) {
                    if (ry >= RasterH || rx >= RasterW) {
                        throw FormatError("list index out of range");
                    }
                    raster[static_cast<std::size_t>(ry) * RasterW + rx] = 1;
                }
            }
        }
    });
    const auto places = LoadPlaces(files);

    // The regions' outlines, one region per worker
    std::vector<Json> polys(Regions);
    std::vector<u64> verts(Regions, 0);
    ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), Regions, [&](int i) {
        Json out = Json::array();
        for (const auto& ring : Trace::Rings(rasters[static_cast<std::size_t>(i)], RasterW, RasterH)) {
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
            verts[static_cast<std::size_t>(i)] += simple.size();
            out.push_back(std::move(flat));
        }
        polys[static_cast<std::size_t>(i)] = std::move(out);
    });
    Json regions = Json::array();
    u64 vertices = 0;
    for (int nn = 1; nn <= Regions; ++nn) {
        char id[8];
        std::snprintf(id, sizeof(id), "rg:%02d", nn);
        std::string cells;
        for (int r = 0; r < 10; ++r) {
            for (int c = 0; c < 12; ++c) {
                const int n = an.Touch(c, r, nn);
                cells.push_back(n == 0 ? '0' : n >= 0.98 * MaskPx * MaskPx ? '1' : '2');
            }
        }
        vertices += verts[static_cast<std::size_t>(nn - 1)];
        regions.push_back(Json{{"id", id},
                               {"tower", nn},
                               {"cells", cells},
                               {"polygons", std::move(polys[static_cast<std::size_t>(nn - 1)])}});
    }
    {
        Json unresolved = Json::array(), placement = Json::object(), fit = Json::object();
        for (const auto& [c, r] : an.unresolved) {
            unresolved.push_back(CellName(c, r));
        }
        for (int nn = 1; nn <= Regions; ++nn) {
            const auto [c, r] = an.placement[static_cast<std::size_t>(nn - 1)];
            placement[std::to_string(nn)] = Json::array({c, r});
            fit[std::to_string(nn)] = an.fit[static_cast<std::size_t>(nn - 1)];
        }
        region_result = Json{{"vertices", vertices},
                             {"unresolvedCells", unresolved},
                             {"placement", placement},
                             {"meanIoU", fit}};
    }
    // The region (of the 15, the first) whose pixel holds world point (x, z), or null
    const auto region_at = [&](double x, double z) -> Json {
        const int px = static_cast<int>((x - -6000) / 1000.0 * MaskPx);
        const int py = static_cast<int>((z - -5000) / 1000.0 * MaskPx);
        if (!(0 <= px && px < RasterW && 0 <= py && py < RasterH)) {
            return nullptr;
        }
        for (int nn = 1; nn <= Regions; ++nn) {
            if (rasters[static_cast<std::size_t>(nn - 1)][static_cast<std::size_t>(py) * RasterW + px]) {
                return nn;
            }
        }
        return nullptr;
    };
    const auto labels = [&](const std::string& layer, bool with_regions) {
        struct Entry {
            const Marker* m;
            std::string name;
            int show;
        };
        std::vector<Entry> list;
        for (const auto& m : places.markers) {
            const auto& cat_name = m.category;
            if (m.layer != layer || !(cat_name == "District" || cat_name.starts_with("Spot"))) {
                continue;
            }
            const auto name = places.names.find(m.id);
            if (name == places.names.end() || name->second.empty() || !SafeId(m.id)) {
                continue;
            }
            const std::string cls = cat_name == "District"                ? "District"
                                    : cat_name.starts_with("SpotBig")    ? "SpotBig"
                                    : cat_name.starts_with("SpotMiddle") ? "SpotMiddle"
                                                                         : "SpotSmall";
            list.push_back({&m, name->second, m.zoom ? m.zoom : DefaultShow(cls)});
        }
        std::stable_sort(list.begin(), list.end(),
                         [](const Entry& a, const Entry& b) { return a.m->id < b.m->id; });
        Json out = Json::array();
        for (const auto& e : list) {
            out.push_back(Json{{"id", e.m->id},
                               {"name", e.name},
                               {"x", e.m->x},
                               {"z", e.m->z},
                               {"showLevel", e.show},
                               {"type", e.m->category == "District" ? 6 : 0},
                               {"region", with_regions ? region_at(e.m->x, e.m->z) : Json(nullptr)}});
        }
        return out;
    };

    cache = std::make_unique<CellCache>(files, static_cast<std::size_t>(ctx.Jobs()) * 4 + 8);
    const int lo_level = std::min(5, hidden_zoom);
    const auto hidden_meta = [&](const std::string& layer) {
        Json meta = LayerMeta(layer, lo_level);
        if (hidden_zoom > 5) {
            meta["maxZoom"] = hidden_zoom;
            meta["source"] = meta["source"].get<std::string>() + "; levels 6 and up from the 3000 px pictures";
        }
        if (!WritePyJson(ctx.Out() / layer / "tiles_hidden" / "meta.json", meta, JsonStyle::Indent1, true)) {
            throw std::runtime_error("cannot write " + layer + "/tiles_hidden/meta.json");
        }
        Hidden h;
        h.lo = MakeHidden(ctx, cat, layer, lo_level, 0, lo_level, -1, layer + "_hidden");
        if (hidden_zoom > 5) {
            // The finer levels from their own pyramid; the Python counts all its tiles
            h.hi = MakeHidden(ctx, cat, layer, hidden_zoom, 6, hidden_zoom, 0, layer + "_hidden_hi");
        }
        hidden[layer] = std::move(h);
    };

    const Json region_doc{{"version", 1},
                          {"source", SourceText},
                          {"bounds", Json::array({-6000, -5000, 6000, 5000})},
                          {"grid", Json{{"columns", 12}, {"rows", 10}, {"cell", 1000.0}}},
                          {"regions", regions}};
    for (const auto& layer : RegionLayers) {
        auto& li = layer_info[layer];
        li.masks = CellMasks(an, *cat, layer);
        li.without_regions = static_cast<u64>(std::count_if(
            li.masks.begin(), li.masks.end(), [](const auto& kv) { return kv.second == 0; }));
        if (!WritePyJson(ctx.Out() / layer / "regions.json", region_doc, JsonStyle::Compact, false)) {
            throw std::runtime_error("cannot write " + layer + "/regions.json");
        }
        const Json labs = labels(layer, true);
        li.labels = labs.size();
        const Json ldoc{{"version", 1},
                        {"source", "Banc/MainField/LocationArea; Mals/USen LocationMsg/Location.msbt"},
                        {"showLevel", ShowLevelText},
                        {"labels", labs}};
        WritePyJson(ctx.Out() / layer / "labels.json", ldoc, JsonStyle::Compact, false);
        hidden_meta(layer);

        // The partly revealed cells' pictures: the list is known now, the tiles come last
        const char prefix = LayerPrefix(layer);
        std::vector<std::string> keys;
        for (const auto& [cell, m] : ByRow(li.masks)) {
            if (!m) {
                continue;
            }
            const auto& letters = an.letters.at(cell);
            const auto* v = cat->Variants(prefix, cell.first, cell.second, 0);
            const auto state = PickState(v ? *v : LodVariants{}, letters.size());
            for (const s64 s : Subsets(m)) {
                const auto key = CellName(cell.first, cell.second) + "_" + std::to_string(s);
                std::string file;
                if (v != nullptr && state) {
                    if (const auto it = v->find({VariantLetters(letters, s), *state}); it != v->end()) {
                        file = it->second;
                    }
                }
                if (file.empty()) {
                    ctx.Log("reveal: no picture for " + layer + "/" + key);
                    continue;
                }
                li.jobs.push_back({cell.first, cell.second, s, key, file});
                keys.push_back(key);
            }
        }
        std::sort(keys.begin(), keys.end());
        li.variants = keys;
        Json mjson = Json::object();
        for (const auto& [cell, m] : li.masks) {
            mjson[CellName(cell.first, cell.second)] = m;
        }
        const Json cmeta{{"version", 1},       {"tileSize", VTile}, {"minZoom", VMin},
                         {"maxZoom", cells_zoom}, {"cell", 1000.0}, {"masks", mjson},
                         {"variants", keys},    {"source", SourceText}};
        WritePyJson(ctx.Out() / layer / "tiles_cells" / "meta.json", cmeta, JsonStyle::Compact, false);
    }
    ctx.Progress("regions", 1, 1, true);

    // The depths
    {
        auto& li = layer_info["depths"];
        hidden_meta("depths");
        std::vector<const Marker*> lights;
        for (const auto& m : places.markers) {
            if (m.category == "CheckPoint") {
                lights.push_back(&m);
            }
        }
        std::stable_sort(lights.begin(), lights.end(),
                         [](const Marker* a, const Marker* b) { return a->id < b->id; });
        Json list = Json::array();
        for (const auto* m : lights) {
            list.push_back(Json{{"id", m->id}, {"x", m->x}, {"z", m->z}});
        }
        circles = lights.size();
        const Json rdoc{{"version", 1},
                        {"kind", "circles"},
                        {"source", "Banc/MinusField LocationArea CheckPoint (the Lightroots)"},
                        {"radius", nullptr},
                        {"bounds", Json::array({-6000, -5000, 6000, 5000})},
                        {"circles", list}};
        WritePyJson(ctx.Out() / "depths" / "reveal.json", rdoc, JsonStyle::Compact, false);
        const Json labs = labels("depths", false);
        li.labels = labs.size();
        const Json ldoc{{"version", 1},
                        {"source", "Banc/MinusField LocationArea; Mals/USen LocationMsg/Location.msbt"},
                        {"showLevel", ShowLevelText},
                        {"labels", labs}};
        WritePyJson(ctx.Out() / "depths" / "labels.json", ldoc, JsonStyle::Compact, false);
    }
    ctx.Progress("labels", 1, 1, true);
}

void RevealPart::BuildCells(Context& ctx, const std::string& layer) {
    auto& li = layer_info.at(layer);
    // The Python's order, with the priority cells' pictures first
    auto jobs = li.jobs;
    const auto prio = ctx.Priority(layer);
    const auto rank = [&](const LayerInfo::Job& j) {
        for (std::size_t i = 0; i < prio.size(); ++i) {
            if (prio[i].c == j.c && prio[i].r == j.r) {
                return static_cast<int>(i);
            }
        }
        return static_cast<int>(prio.size());
    };
    std::stable_sort(jobs.begin(), jobs.end(),
                     [&](const auto& a, const auto& b) { return rank(a) < rank(b); });

    const std::string state_key = layer + "_cells";
    const Json state = ctx.StateCopy().value(state_key, Json::object());
    std::vector<std::size_t> todo;
    std::mutex mutex;
    u64 done = 0;
    li.cell_tiles = 0;
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        if (state.contains(jobs[i].key)) {
            li.cell_tiles += static_cast<u64>(JsonInt(state[jobs[i].key]));
            ++done;
        } else {
            todo.push_back(i);
        }
    }
    const int halvings = 3 - cells_zoom; // from the 3000 px pictures
    const auto out = ctx.Out() / layer / "tiles_cells";
    const auto label = layer + "/tiles_cells";
    ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), static_cast<int>(todo.size()), [&](int t) {
        const auto& job = jobs[todo[static_cast<std::size_t>(t)]];
        Image img;
        try {
            auto data = std::make_shared<const std::vector<u8>>(ctx.Files().Read(job.file));
            const auto textures = Bntx::Find(data);
            img = Bntx::Decode(Bntx::RawMip(textures.at(0)));
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& e) {
            throw FormatError("1 cell pictures failed, e.g. " + job.file.substr(MapDir.size() + 1) +
                              ": " + e.what());
        }
        for (int i = 0; i < halvings; ++i) {
            img = Half(img);
        }
        u64 n = 0;
        // The positions of CellVariantTiles, and which of them are written (for pruning)
        TileMask mask(CellVariantTiles(cells_zoom, VMin).size());
        std::size_t pos = 0;
        const auto write = [&](const std::filesystem::path& path, const Image& tile) {
            ctx.CheckCancel();
            if (!WritePng(path, tile, ctx.PngLevel())) {
                throw std::runtime_error("cannot write " + path.string());
            }
            ++n;
            mask.Set(pos - 1);
        };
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
        ctx.UpdateState([&](Json& st) {
            st[state_key][job.key] = n;
            st[state_key + "_masks"][job.key] = mask.Hex();
        });
        u64 now_done;
        {
            std::scoped_lock lk{mutex};
            li.cell_tiles += n;
            now_done = ++done;
        }
        ctx.Progress(label, now_done, jobs.size());
    });
    ctx.Progress(label, jobs.size(), jobs.size(), true);
}

std::vector<std::string> RevealPart::Check(const std::filesystem::path& out) const {
    std::vector<std::string> probs;
    for (const std::string layer : {"surface", "sky", "depths"}) {
        const auto ld = out / layer;
        for (auto& p : Botw::CheckPyramid(ld, "tiles_hidden")) {
            probs.push_back(layer + "/" + p);
        }
        if (layer == "depths") {
            const Json doc = ReadJsonFile(ld / "reveal.json");
            if (!doc.is_object()) {
                probs.push_back("depths/reveal.json: missing or not JSON");
            } else {
                const Json c = doc.value("circles", Json(nullptr));
                if (!c.is_array() || c.size() != 120) {
                    probs.push_back("depths/reveal.json: not the 120 Lightroots");
                }
            }
            continue;
        }
        // check_cells
        const Json meta = ReadJsonFile(ld / "tiles_cells" / "meta.json");
        if (!meta.is_object()) {
            probs.push_back(layer + "/tiles_cells/meta.json: missing or not JSON");
        } else {
            const Json masks = meta.value("masks", Json::object());
            if (!masks.is_object() || masks.empty()) {
                probs.push_back(layer + "/tiles_cells/meta.json: no cell masks");
            }
            std::set<std::string> want, have;
            if (masks.is_object()) {
                for (const auto& [n, m] : masks.items()) {
                    for (const s64 s : Subsets(JsonInt(m))) {
                        want.insert(n + "_" + std::to_string(s));
                    }
                }
            }
            const Json variants = meta.value("variants", Json::array());
            for (const auto& v : variants) {
                if (v.is_string()) {
                    have.insert(v.get<std::string>());
                }
            }
            std::vector<std::string> missing;
            std::set_difference(want.begin(), want.end(), have.begin(), have.end(),
                                std::back_inserter(missing));
            if (!missing.empty()) {
                probs.push_back(layer + "/tiles_cells: " + std::to_string(missing.size()) +
                                " cell pictures missing, e.g. " + missing.front());
            }
            const std::vector<std::string> sorted(have.begin(), have.end());
            const std::size_t step = std::max<std::size_t>(1, sorted.size() / 40);
            for (std::size_t i = 0; i < sorted.size(); i += step) {
                std::error_code ec;
                if (!std::filesystem::is_regular_file(ld / "tiles_cells" / sorted[i] / "0" / "0" / "0.png", ec)) {
                    probs.push_back(layer + "/tiles_cells/" + sorted[i] + "/0/0/0.png missing");
                }
            }
        }
        const Json doc = ReadJsonFile(ld / "regions.json");
        if (!doc.is_object()) {
            probs.push_back(layer + "/regions.json: missing or not JSON");
            continue;
        }
        const Json regs = doc.value("regions", Json::array());
        bool ids_ok = regs.is_array() && regs.size() == Regions;
        for (std::size_t i = 0; ids_ok && i < regs.size(); ++i) {
            char id[8];
            std::snprintf(id, sizeof(id), "rg:%02d", static_cast<int>(i + 1));
            ids_ok = regs[i].is_object() && regs[i].value("id", Json(nullptr)) == id;
        }
        if (!ids_ok) {
            probs.push_back(layer + "/regions.json: not the 15 regions rg:01..rg:15");
        }
        for (const auto& r : regs.is_array() ? regs : Json::array()) {
            if (!r.is_object()) {
                continue;
            }
            const std::string id = r.value("id", Json(nullptr)).dump();
            const Json polys = r.value("polygons", Json(nullptr));
            if (!polys.is_array() || polys.empty()) {
                probs.push_back(layer + "/regions.json: " + id + " has no outline");
            }
            const Json cells = r.value("cells", Json(""));
            if (!cells.is_string() || cells.get<std::string>().size() != 120) {
                probs.push_back(layer + "/regions.json: " + id + " cell table is not 120 long");
            }
            for (const auto& p : polys.is_array() ? polys : Json::array()) {
                bool bad = !p.is_array() || p.size() < 6 || p.size() % 2;
                for (std::size_t i = 0; !bad && i + 1 < p.size(); i += 2) {
                    const double x = JsonFloat(p[i]), z = JsonFloat(p[i + 1]);
                    bad = !(-6001 <= x && x <= 6001 && -5001 <= z && z <= 5001);
                }
                if (bad) {
                    probs.push_back(layer + "/regions.json: " + id + " has a bad outline");
                    break;
                }
            }
        }
        const Json ldoc = ReadJsonFile(ld / "labels.json");
        if (!ldoc.is_object()) {
            probs.push_back(layer + "/labels.json: missing or not JSON");
        } else {
            const Json labs = ldoc.value("labels", Json(nullptr));
            if (!labs.is_array() || labs.empty()) {
                probs.push_back(layer + "/labels.json: no labels");
            }
        }
    }
    return probs;
}

} // Anonymous namespace

std::unique_ptr<Part> MakeRevealPart(const Json& options) {
    const int hidden_zoom = static_cast<int>(JsonInt(options.value("maxZoom", Json(6)), 6));
    const int cells_zoom = static_cast<int>(JsonInt(options.value("cellsZoom", Json(1)), 1));
    return std::make_unique<RevealPart>(std::clamp(hidden_zoom, 3, 7), std::clamp(cells_zoom, 0, 3));
}

} // namespace CompanionAssets::Totk
