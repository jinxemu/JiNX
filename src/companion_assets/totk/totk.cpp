// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>

#include "companion_assets/msbt.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pyvalue.h"
#include "companion_assets/totk/totk.h"

namespace CompanionAssets::Totk {

namespace {

constexpr std::string_view Columns = "ZABCDEFGHIJK";
constexpr double Cell = 1000.0;
constexpr double Side = 12000.0;
constexpr int Tile = 256;
constexpr double SkyFromY = 1000.0; // the sky islands start at 1000

bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

// float(v) of a BYML value, as Python's float() (bools and numbers; anything else fails)
double PyFloat(const Json& v) {
    if (v.is_boolean()) {
        return v.get<bool>() ? 1.0 : 0.0;
    }
    if (v.is_number()) {
        return v.get<double>();
    }
    throw FormatError("float() argument must be a string or a real number, not '" +
                      std::string{v.type_name()} + "'");
}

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
        if (!IsDigit(ch)) {
            return std::nullopt;
        }
        row = row * 10 + (ch - '0');
        if (row >= 10) {
            return std::nullopt;
        }
    }
    return CellId{static_cast<int>(col), row};
}

std::string CellName(int c, int r) {
    return std::string(1, Columns[static_cast<std::size_t>(c)]) + "-" + std::to_string(r);
}

char LayerPrefix(std::string_view layer) {
    return layer == "surface" ? 'G' : layer == "sky" ? 'S' : 'U';
}

// ---------------------------------------------------------------------------------------------
// The catalog

const LayerCells& Catalog::Of(char prefix) const {
    static const LayerCells empty;
    const auto it = prefixes.find(prefix);
    return it == prefixes.end() ? empty : it->second;
}

const LodVariants* Catalog::Variants(char prefix, int c, int r, int lod) const {
    const auto& cells = Of(prefix);
    const auto it = cells.find({c, r});
    if (it == cells.end()) {
        return nullptr;
    }
    const auto lt = it->second.find(lod);
    return lt == it->second.end() || lt->second.empty() ? nullptr : &lt->second;
}

Catalog LoadCatalog(GameFiles& files) {
    // ^([GSU])_(\d\d)-(\d\d)_(\d\d)(?:_([A-Z_]+))?\.bntx\.zs$
    Catalog cat;
    for (const auto& f : files.Raw().List(MapDir)) {
        constexpr std::string_view Ext = ".bntx.zs";
        if (f.size() < 10 + Ext.size() || !f.ends_with(Ext)) {
            continue;
        }
        const char p = f[0];
        if ((p != 'G' && p != 'S' && p != 'U') || f[1] != '_' || !IsDigit(f[2]) || !IsDigit(f[3]) ||
            f[4] != '-' || !IsDigit(f[5]) || !IsDigit(f[6]) || f[7] != '_' || !IsDigit(f[8]) ||
            !IsDigit(f[9])) {
            continue;
        }
        const std::string_view tail = std::string_view{f}.substr(10, f.size() - 10 - Ext.size());
        std::string rest;
        if (!tail.empty()) {
            if (tail[0] != '_' || tail.size() < 2 ||
                !std::all_of(tail.begin() + 1, tail.end(),
                             [](char ch) { return (ch >= 'A' && ch <= 'Z') || ch == '_'; })) {
                continue;
            }
            rest = std::string{tail.substr(1)};
        }
        std::size_t nl = 0;
        while (nl < rest.size() && (rest[nl] == 'T' || rest[nl] == 'F')) {
            ++nl;
        }
        std::string letters = rest.substr(0, nl);
        std::string state = rest.substr(nl);
        state.erase(0, state.find_first_not_of('_') == std::string::npos ? state.size()
                                                                         : state.find_first_not_of('_'));
        const int x = (f[2] - '0') * 10 + (f[3] - '0');
        const int y = (f[5] - '0') * 10 + (f[6] - '0');
        const int lod = (f[8] - '0') * 10 + (f[9] - '0');
        cat.prefixes[p][{x, y}][lod][{std::move(letters), std::move(state)}] =
            std::string{MapDir} + "/" + f.substr(0, f.size() - 3);
    }
    return cat;
}

std::optional<std::string> PickState(const LodVariants& v, std::size_t n) {
    const std::string all(n, 'T');
    std::optional<std::string> best;
    for (const auto& [key, file] : v) {
        if (key.first != all) {
            continue;
        }
        const auto& s = key.second;
        if (!best || s.size() > best->size() || (s.size() == best->size() && s < *best)) {
            best = s;
        }
    }
    return best;
}

std::size_t MaxLetters(const LodVariants& v) {
    std::size_t n = 0;
    for (const auto& [key, file] : v) {
        n = std::max(n, key.first.size());
    }
    return n;
}

std::size_t LetterCount(const LayerCells& cells, int c, int r) {
    const auto it = cells.find({c, r});
    if (it == cells.end()) {
        return 0;
    }
    std::size_t n = 0;
    for (const auto& [lod, v] : it->second) {
        n = std::max(n, MaxLetters(v));
    }
    return n;
}

std::string LayerFile(const Catalog& cat, std::string_view layer, bool plain, int c, int r,
                      int lod) {
    const auto* v = cat.Variants(LayerPrefix(layer), c, r, lod);
    if (v == nullptr) {
        return {};
    }
    const std::size_t n = MaxLetters(*v);
    const std::string letters(n, plain ? 'T' : 'F');
    const auto state = n ? PickState(*v, n) : std::optional<std::string>{""};
    if (!state) {
        return {};
    }
    const auto it = v->find({letters, *state});
    return it == v->end() ? std::string{} : it->second;
}

std::string DepthsHiddenFile(const Catalog& cat, int lod) {
    const auto* v = cat.Variants('G', 0, 0, lod);
    if (v == nullptr) {
        return {};
    }
    const auto it = v->find({"F", ""});
    return it == v->end() ? std::string{} : it->second;
}

SourceChoice PickSource(int level) {
    // (lod, halvings, cell px after halving): level <= 5 from the 840 px pictures, 6 and 7 from
    // the 3000 px ones
    static constexpr SourceChoice sources[] = {{1, 0, 840}, {0, 1, 1500}, {0, 0, 3000}};
    const double ppu = Tile * static_cast<double>(1 << level) / Side;
    for (const auto& s : sources) {
        if (s.px / Cell >= ppu * 0.999) {
            return s;
        }
    }
    return sources[2];
}

Json LayerMeta(std::string_view layer, int max_zoom) {
    const auto s = PickSource(max_zoom);
    char lod[8];
    std::snprintf(lod, sizeof(lod), "%02d", s.lod);
    std::string source = "UI/Map/MainField/" + std::string(1, LayerPrefix(layer)) + "_<col>-<row>_" +
                         lod + " (" + std::to_string(s.lod == 0 ? 3000 : 840) + " px per 1000 units";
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
                {"layer", layer},
                {"source", source},
                {"grid", Json{{"columns", Columns}, {"rows", 10}, {"cell", Cell}}}};
}

// ---------------------------------------------------------------------------------------------
// The named places

bool SafeId(std::string_view id) {
    // ^[A-Za-z0-9_@:.#/+\-]{1,128}$ ("$" also before a final newline)
    if (id.ends_with('\n')) {
        id.remove_suffix(1);
    }
    if (id.empty() || id.size() > 128) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || IsDigit(c) ||
               std::string_view{"_@:.#/+-"}.find(c) != std::string_view::npos;
    });
}

int DefaultShow(std::string_view cls) {
    if (cls == "District") {
        return 3;
    }
    if (cls == "City" || cls == "SpotBig") {
        return 6;
    }
    if (cls == "SpotMiddle") {
        return 12;
    }
    return 8; // SpotSmall
}

std::vector<std::string> PlaceFiles() {
    return {"Banc/MainField/LocationArea/MainField.locationarea.byml",
            "Banc/MinusField/LocationArea/MinusField.locationarea.byml", std::string{MessagePack}};
}

Places LoadPlaces(GameFiles& files) {
    Places out;
    const auto pack = files.Pack(MessagePack);
    out.names = Msbt::Parse(pack->Get(LocationMessages));
    for (const std::string field : {"MainField", "MinusField"}) {
        const Json doc =
            BymlLoad(files.Read("Banc/" + field + "/LocationArea/" + field + ".locationarea.byml"));
        if (!doc.is_object()) {
            throw FormatError("'" + std::string{doc.type_name()} + "' object has no attribute 'items'");
        }
        for (const auto& [cat, entries] : doc.items()) {
            for (const auto& e : PyIterate(entries, "entries")) {
                if (!e.is_object()) {
                    throw FormatError("'" + std::string{e.type_name()} + "' object has no attribute 'get'");
                }
                const Json trans_v = e.value("Trans", Json(nullptr));
                if (!PyTruthy(trans_v)) {
                    continue;
                }
                Json trans = trans_v;
                if (trans.is_array() && !trans.empty() && trans[0].is_array()) {
                    trans = trans[0];
                }
                if (!trans.is_array() || trans.size() < 3) {
                    throw FormatError("not enough values to unpack (expected 3)");
                }
                const double x = PyFloat(trans[0]), y = PyFloat(trans[1]), z = PyFloat(trans[2]);
                int zoom = 0;
                const Json levels_v = e.value("TargetZoomLevel", Json(nullptr));
                for (const auto& t : PyIterate(levels_v, "TargetZoomLevel")) {
                    if (!t.is_string()) {
                        throw FormatError("'" + std::string{t.type_name()} + "' object has no attribute 'split'");
                    }
                    const auto& text = t.get_ref<const std::string&>();
                    std::size_t start = 0;
                    for (;;) {
                        const auto comma = text.find(',', start);
                        const auto w = PyStrip(std::string_view{text}.substr(
                            start, comma == std::string::npos ? std::string::npos : comma - start));
                        zoom |= w == "Farthest" ? 1 : w == "Far" ? 2 : w == "Near" ? 4 : w == "Nearest" ? 8 : 0;
                        if (comma == std::string::npos) {
                            break;
                        }
                        start = comma + 1;
                    }
                }
                if (!e.contains("LocationName") || !e["LocationName"].is_string()) {
                    throw FormatError("'LocationName'");
                }
                // 'Work/Location/AagetoMt.game__location__Location.gyml' -> 'AagetoMt'
                std::string id = e["LocationName"].get<std::string>();
                if (const auto slash = id.rfind('/'); slash != std::string::npos) {
                    id = id.substr(slash + 1);
                }
                id = id.substr(0, id.find('.'));
                Marker m;
                m.field = field;
                m.category = cat;
                m.id = std::move(id);
                m.x = PyRound(x, 2);
                m.y = PyRound(y, 2);
                m.z = PyRound(z, 2);
                m.layer = field == "MinusField"                            ? "depths"
                          : (cat == "SkyArchipelago" || y >= SkyFromY) ? "sky"
                                                                         : "surface";
                m.zoom = zoom;
                out.markers.push_back(std::move(m));
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// The profile

std::vector<std::string> LayerOrder(const Context& ctx) {
    std::vector<std::string> out;
    const auto first = ctx.PriorityLayer();
    if (std::find(Layers.begin(), Layers.end(), first) != Layers.end()) {
        out.push_back(first);
    }
    for (const char* l : {"surface", "sky", "depths"}) {
        if (std::find(out.begin(), out.end(), l) == out.end()) {
            out.push_back(l);
        }
    }
    return out;
}

std::vector<std::string> Stored(GameFiles& files, const std::vector<std::string>& rels) {
    std::vector<std::string> out;
    for (const auto& rel : rels) {
        auto path = files.StoredPath(rel);
        if (!path.empty() && std::find(out.begin(), out.end(), path) == out.end()) {
            out.push_back(std::move(path));
        }
    }
    return out;
}

const Profile& GetProfile() {
    static const Profile profile = [] {
        Profile p;
        p.game = "totk";
        p.schema = std::string{Schema};
        p.title_id = std::string{TitleId};
        p.zs = true;
        p.root_marker = std::string{ZsDicFile};
        p.layers = Layers;
        p.main_layer = "surface";
        p.make_parts = [](const Json& options) {
            std::vector<std::unique_ptr<Part>> parts;
            parts.push_back(MakePointsPart(options.value("points", Json::object())));
            parts.push_back(MakeItemsPart(options.value("items", Json::object())));
            parts.push_back(MakeIconsPart(options.value("icons", Json::object())));
            parts.push_back(MakeRecipesPart(options.value("recipes", Json::object())));
            parts.push_back(MakeTilesPart(options.value("tiles", Json::object())));
            parts.push_back(MakeRevealPart(options.value("reveal", Json::object())));
            parts.push_back(MakeThemePart(options.value("theme", Json::object())));
            return parts;
        };
        p.parse_cell = ParseCell;
        return p;
    }();
    return profile;
}

} // namespace CompanionAssets::Totk
