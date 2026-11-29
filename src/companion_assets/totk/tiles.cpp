// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The map tiles per layer (totk/tiles.py): <layer>/tiles/<z>/<x>/<y>.png from
// UI/Map/MainField/<G|S|U>_<col>-<row>_00 (3000 px per cell, ASTC), the picture of a cell with
// every region revealed; the 840 px pictures (_01) for --max-zoom 5 and below. The pyramid is the
// one app/MapView.qml reads, the same as BotW's.

#include <chrono>

#include "companion_assets/botw/botw.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/totk/totk.h"

namespace CompanionAssets::Totk {

namespace {

class TilesPart final : public Part {
public:
    explicit TilesPart(int max_zoom_) : max_zoom{max_zoom_} {}

    std::string_view Name() const override {
        return "tiles";
    }

    std::vector<std::string> Required() const override {
        return {std::string{ZsDicFile}, std::string{MapDir}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        const auto cat = LoadCatalog(files);
        const auto s = PickSource(max_zoom);
        std::vector<std::string> rels;
        const auto g = Grid();
        for (const auto& layer : Layers) {
            for (int r = 0; r < g.rows; ++r) {
                for (int c = 0; c < g.Cols(); ++c) {
                    if (auto f = LayerFile(cat, layer, true, c, r, s.lod); !f.empty()) {
                        rels.push_back(std::move(f));
                    }
                }
            }
        }
        auto out = Stored(files, rels);
        out.insert(out.begin(), std::string{ZsDicFile});
        return out;
    }

    Json Options() const override {
        return Json{{"maxZoom", max_zoom}};
    }

    void Build(Context& ctx, Stage stage) override {
        const auto t0 = std::chrono::steady_clock::now();
        switch (stage) {
        case Stage::Meta: {
            // The layouts first: the app needs them to know the pyramids while tiles still arrive
            const auto cat = std::make_shared<const Catalog>(LoadCatalog(ctx.Files()));
            cache = std::make_unique<CellCache>(ctx.Files(),
                                                static_cast<std::size_t>(ctx.Jobs()) * 4 + 8);
            const auto s = PickSource(max_zoom);
            for (const auto& layer : Layers) {
                if (!WritePyJson(ctx.Out() / layer / "tiles" / "meta.json", LayerMeta(layer, max_zoom),
                                 JsonStyle::Indent1, true)) {
                    throw std::runtime_error("cannot write " + layer + "/tiles/meta.json");
                }
                PyramidSpec spec;
                spec.folder = layer + "/tiles";
                spec.state_key = layer;
                spec.label = layer + "/tiles";
                spec.grid = Grid();
                spec.source.path = [cat, layer, lod = s.lod](int c, int r) {
                    return LayerFile(*cat, layer, true, c, r, lod);
                };
                spec.source.cell_px = s.lod == 0 ? 3000 : 840;
                spec.source.halvings = s.halvings;
                spec.level = max_zoom;
                spec.write_min = 0;
                spec.write_max = max_zoom;
                spec.priority_layer = layer;
                auto p = std::make_unique<Pyramid>(std::move(spec), *cache);
                p->LoadState(ctx);
                pyramids.emplace_back(layer, std::move(p));
            }
            break;
        }
        case Stage::Priority: {
            // Every tile over the unlocked cells: the player's layer first and whole (the levels
            // above the units need its whole map, computed then without writing), then the
            // unlocked cells of the other layers
            const auto order = LayerOrder(ctx);
            for (std::size_t i = 0; i < order.size(); ++i) {
                auto& p = Of(order[i]);
                if (ctx.Priority(order[i]).empty()) {
                    continue;
                }
                p.BuildUnits(ctx, true);
                if (i == 0) {
                    p.BuildLow(ctx);
                }
            }
            break;
        }
        case Stage::Main:
            break;
        case Stage::Rest:
            for (const auto& layer : LayerOrder(ctx)) {
                auto& p = Of(layer);
                p.BuildUnits(ctx, false);
                p.BuildLow(ctx);
            }
            // Complete: what an earlier build left (other zoom levels, ...) goes
            for (const auto& [layer, p] : pyramids) {
                PrunePyramidFolder(ctx, layer + "/tiles", {p.get()});
            }
            cache.reset();
            break;
        }
        seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }

    Json Result() const override {
        u64 tiles = 0;
        for (const auto& [layer, p] : pyramids) {
            tiles += p->Tiles();
        }
        return Json{{"tiles", tiles}, {"maxZoom", max_zoom}, {"seconds", PyRound(seconds, 1)}};
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        std::vector<std::string> probs;
        for (const auto& layer : Layers) {
            for (auto& p : Botw::CheckPyramid(out / layer, "tiles")) {
                probs.push_back(layer + "/" + p);
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        u64 n = 0;
        for (const auto& layer : Layers) {
            n += FolderBytes(out / layer / "tiles");
        }
        return n;
    }

private:
    Pyramid& Of(const std::string& layer) {
        for (auto& [name, p] : pyramids) {
            if (name == layer) {
                return *p;
            }
        }
        throw std::logic_error("no pyramid of " + layer);
    }

    const int max_zoom;
    double seconds = 0;
    std::unique_ptr<CellCache> cache;
    std::vector<std::pair<std::string, std::unique_ptr<Pyramid>>> pyramids;
};

} // Anonymous namespace

std::unique_ptr<Part> MakeTilesPart(const Json& options) {
    const int max_zoom = static_cast<int>(JsonInt(options.value("maxZoom", Json(7)), 7));
    return std::make_unique<TilesPart>(std::clamp(max_zoom, 3, 7));
}

} // namespace CompanionAssets::Totk
