// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <system_error>

#include "companion_assets/botw/botw.h"
#include "companion_assets/png.h"

namespace CompanionAssets::Botw {

namespace {

constexpr std::string_view Columns = "ZABCDEFGHIJK";
constexpr double Cell = 1000.0;
constexpr double Side = 12000.0;
constexpr int Tile = 256;

} // Anonymous namespace

MapGrid Grid() {
    MapGrid g;
    g.columns = std::string{Columns};
    g.rows = 10;
    g.cell = Cell;
    g.bounds = {-6000, -5000, 6000, 5000};
    g.side = Side;
    g.tile = Tile;
    return g;
}

std::optional<CellId> ParseCell(std::string_view name) {
    if (name.size() < 3 || name[1] != '-') {
        return std::nullopt;
    }
    const auto col = Columns.find(name[0]);
    if (col == std::string_view::npos) {
        return std::nullopt;
    }
    int row = 0;
    for (const char ch : name.substr(2)) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
        row = row * 10 + (ch - '0');
    }
    if (row >= 10) {
        return std::nullopt;
    }
    return CellId{static_cast<int>(col), row};
}

SourceChoice PickSource(int level) {
    // (file prefix, pixels per cell, halvings after decoding), smallest first
    static const SourceChoice sources[] = {{"MapTex1_", 840, 0}, {"MapTex_", 3000, 1}, {"MapTex_", 3000, 0}};
    const double ppu = Tile * static_cast<double>(1 << level) / Side;
    for (const auto& s : sources) {
        if (s.px / static_cast<double>(1 << s.halvings) / Cell >= ppu * 0.999) {
            return s;
        }
    }
    return sources[2];
}

std::string CellPath(const std::string& prefix, int c, int r, const std::string& suffix) {
    return "UI/MapTex/MainField/" + prefix + std::string(1, Columns[static_cast<std::size_t>(c)]) +
           "-" + std::to_string(r) + suffix + ".sbmaptex";
}

Json TilesMeta(int max_zoom) {
    const auto s = PickSource(max_zoom);
    std::string source = "UI/MapTex/MainField/" + s.prefix + "<col>-<row> (" +
                         std::to_string(s.px) + " px per 1000 units";
    for (int i = 0; i < s.halvings; ++i) {
        source += ", halved";
    }
    source += ")";
    return Json{{"version", 1},
                {"tileSize", Tile},
                {"minZoom", 0},
                {"maxZoom", max_zoom},
                {"bounds", Json::array({-6000, -5000, 6000, 5000})},
                {"square", Json::array({-6000, -5000, -6000 + Side, -5000 + Side})},
                {"format", "png"},
                {"source", source},
                {"grid", Json{{"columns", Columns}, {"rows", 10}, {"cell", Cell}}}};
}

std::vector<std::string> CheckPyramid(const std::filesystem::path& out, const std::string& name) {
    std::vector<std::string> probs;
    const Json meta = ReadJsonFile(out / name / "meta.json");
    if (!meta.is_object()) {
        return {name + "/meta.json: missing or not JSON"};
    }
    for (const char* key : {"tileSize", "maxZoom", "bounds"}) {
        if (!meta.contains(key)) {
            probs.push_back(name + "/meta.json: no " + key);
        }
    }
    if (!probs.empty()) {
        return probs;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(out / name / "0" / "0" / "0.png", ec)) {
        probs.push_back(name + "/0/0/0.png missing");
    }
    const int tile = static_cast<int>(JsonInt(meta["tileSize"]));
    const int max_zoom = static_cast<int>(JsonInt(meta["maxZoom"]));
    for (int z = 0; z <= max_zoom; ++z) {
        const auto d = out / name / std::to_string(z);
        if (!std::filesystem::is_directory(d, ec)) {
            probs.push_back(name + "/" + std::to_string(z) + " missing");
            continue;
        }
        u64 nt = 0;
        for (std::filesystem::directory_iterator x{d, ec}, end; !ec && x != end; x.increment(ec)) {
            std::error_code ec2;
            for (std::filesystem::directory_iterator y{x->path(), ec2}, end2; !ec2 && y != end2;
                 y.increment(ec2)) {
                ++nt;
                if (nt % 97 != 1) {
                    continue;
                }
                int w = -1, h = -1;
                if (const auto data = ReadHostFile(y->path())) {
                    if (const auto size = PngSize(*data)) {
                        w = size->first;
                        h = size->second;
                    }
                }
                const auto rel = name + "/" + std::to_string(z) + "/" +
                                 x->path().filename().string() + "/" + y->path().filename().string();
                if (w < 0) {
                    probs.push_back(rel + ": not a PNG");
                } else if (w != tile || h != tile) {
                    probs.push_back(rel + ": " + std::to_string(w) + "x" + std::to_string(h));
                }
            }
        }
        if (nt == 0) {
            probs.push_back(name + "/" + std::to_string(z) + " is empty");
        }
    }
    return probs;
}

const Profile& GetProfile() {
    static const Profile profile = [] {
        Profile p;
        p.game = "botw";
        p.schema = std::string{Schema};
        p.title_id = std::string{TitleId};
        p.packed = {
            {"Map/MainField/Static.smubin", "Pack/Bootup.pack"},
            {"Map/MainField/Location.smubin", "Pack/Bootup.pack"},
            {"UI/MapTex/MainFieldArea.byaml", "Pack/Bootup.pack"},
            {"Layout/Common.sblarc", "Pack/Bootup.pack"},
            {"GameData/gamedata.ssarc", "Pack/Bootup.pack"},
            {"Message/Msg_USen.product.ssarc", "Pack/Bootup_USen.pack"},
            {"Cooking/CookData.sbyml", "Pack/Bootup.pack"},
        };
        p.make_parts = [](const Json& options) {
            std::vector<std::unique_ptr<Part>> parts;
            parts.push_back(MakeTilesPart(options.value("tiles", Json::object())));
            parts.push_back(MakeIconsPart(options.value("icons", Json::object())));
            parts.push_back(MakePointsPart(options.value("points", Json::object())));
            parts.push_back(MakeItemsPart(options.value("items", Json::object())));
            parts.push_back(MakeThemePart(options.value("theme", Json::object())));
            parts.push_back(MakeRecipesPart(options.value("recipes", Json::object())));
            parts.push_back(MakeRevealPart(options.value("reveal", Json::object())));
            return parts;
        };
        p.parse_cell = ParseCell;
        p.root_marker = "Pack/Bootup.pack";
        return p;
    }();
    return profile;
}

} // namespace CompanionAssets::Botw
