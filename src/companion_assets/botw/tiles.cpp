// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The map tiles from the game's own map textures (botw/tiles.py): tiles/<z>/<x>/<y>.png from
// UI/MapTex/MainField/MapTex_<col>-<row> (3000 px per cell, BC1), MapTex1_ (840 px) for
// --max-zoom 5 and below.

#include <chrono>

#include "companion_assets/botw/botw.h"
#include "companion_assets/pyjson.h"

namespace CompanionAssets::Botw {

namespace {

class TilesPart final : public Part {
public:
    explicit TilesPart(int max_zoom_) : max_zoom{max_zoom_} {}

    std::string_view Name() const override {
        return "tiles";
    }

    std::vector<std::string> Required() const override {
        return {"UI/MapTex/MainField"};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        const auto s = PickSource(max_zoom);
        std::vector<std::string> out;
        const auto g = Grid();
        for (int r = 0; r < g.rows; ++r) {
            for (int c = 0; c < g.Cols(); ++c) {
                auto rel = CellPath(s.prefix, c, r, "");
                if (files.Exists(rel)) {
                    out.push_back(std::move(rel));
                }
            }
        }
        return out;
    }

    Json Options() const override {
        return Json{{"maxZoom", max_zoom}};
    }

    void Build(Context& ctx, Stage stage) override {
        const auto t0 = std::chrono::steady_clock::now();
        switch (stage) {
        case Stage::Meta: {
            // The layout first: the app needs it to know the pyramid while tiles still arrive
            if (!WritePyJson(ctx.Out() / "tiles" / "meta.json", TilesMeta(max_zoom),
                             JsonStyle::Indent1, true)) {
                throw std::runtime_error("cannot write tiles/meta.json");
            }
            cache = std::make_unique<CellCache>(ctx.Files(),
                                                static_cast<std::size_t>(ctx.Jobs()) * 4 + 8);
            const auto s = PickSource(max_zoom);
            PyramidSpec spec;
            spec.folder = "tiles";
            spec.state_key = "tiles";
            spec.label = "tiles";
            spec.grid = Grid();
            spec.source.path = [prefix = s.prefix](int c, int r) {
                return CellPath(prefix, c, r, "");
            };
            spec.source.cell_px = s.px;
            spec.source.halvings = s.halvings;
            spec.level = max_zoom;
            spec.write_min = 0;
            spec.write_max = max_zoom;
            pyramid = std::make_unique<Pyramid>(std::move(spec), *cache);
            pyramid->LoadState(ctx);
            break;
        }
        case Stage::Priority:
            // Every tile over the unlocked cells, at all levels: the levels above the units need
            // the whole map, which is computed (not written) for that
            if (!ctx.Priority().empty()) {
                pyramid->BuildUnits(ctx, true);
                pyramid->BuildLow(ctx);
            }
            break;
        case Stage::Main:
            break;
        case Stage::Rest:
            pyramid->BuildUnits(ctx, false);
            pyramid->BuildLow(ctx);
            // Complete: what an earlier build left (other zoom levels, ...) goes
            PrunePyramidFolder(ctx, "tiles", {pyramid.get()});
            cache.reset();
            break;
        }
        seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }

    Json Result() const override {
        return Json{{"tiles", pyramid ? pyramid->Tiles() : 0},
                    {"maxZoom", max_zoom},
                    {"seconds", PyRound(seconds, 1)}};
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        return CheckPyramid(out, "tiles");
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "tiles");
    }

private:
    const int max_zoom;
    double seconds = 0;
    std::unique_ptr<CellCache> cache;
    std::unique_ptr<Pyramid> pyramid;
};

} // Anonymous namespace

std::unique_ptr<Part> MakeTilesPart(const Json& options) {
    const int max_zoom = static_cast<int>(JsonInt(options.value("maxZoom", Json(7)), 7));
    return std::make_unique<TilesPart>(std::clamp(max_zoom, 3, 7));
}

} // namespace CompanionAssets::Botw
