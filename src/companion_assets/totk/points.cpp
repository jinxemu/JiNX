// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// points.json for totk/1 (totk/points.py): the markers of Banc/MainField and Banc/MinusField
// LocationArea, keyed by the game's Location place name (what the game module sends), with the
// layer the marker is on. Names the game has no text for are null (the app shows its own).

#include <algorithm>
#include <set>

#include "companion_assets/pyjson.h"
#include "companion_assets/totk/totk.h"

namespace CompanionAssets::Totk {

namespace {

// category -> (point type, the game's icon name)
struct Category {
    std::string_view category, type, icon;
};
constexpr Category Categories[] = {
    {"Shrine", "shrine", "Shrine"},
    {"Tower", "tower", "Tower"},
    {"CheckPoint", "lightroot", "Lightroot"},
    {"Stable", "stable", "Stable"},
    {"City", "village", "City"},
    {"Dungeon", "landmark", "Dungeon"},
    {"DragonTears", "landmark", "DragonTears"},
    {"SkyArchipelago", "sky_island", "SkyArchipelago"},
    {"CaveEntranceSpecial", "chasm", "Chasm"},
    {"CaveEntranceNormal", "cave", "Cave"},
    {"CaveEntranceWell", "well", "Well"},
};
// The point order within a layer
constexpr std::string_view TypeOrder[] = {"tower",      "shrine", "lightroot", "chasm",
                                          "sky_island", "stable", "village",   "landmark",
                                          "cave",       "well"};

int OrderOf(std::string_view type) {
    for (std::size_t i = 0; i < std::size(TypeOrder); ++i) {
        if (TypeOrder[i] == type) {
            return static_cast<int>(i);
        }
    }
    return 99;
}

int LayerIndex(std::string_view layer) {
    return static_cast<int>(std::find(Layers.begin(), Layers.end(), layer) - Layers.begin());
}

class PointsPart final : public Part {
public:
    std::string_view Name() const override {
        return "points";
    }

    std::vector<std::string> Required() const override {
        return {std::string{ZsDicFile}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        auto out = Stored(files, PlaceFiles());
        out.insert(out.begin(), std::string{ZsDicFile});
        return out;
    }

    Json Options() const override {
        return Json::object();
    }

    void Build(Context& ctx, Stage stage) override {
        if (stage != Stage::Meta) {
            return;
        }
        const auto places = LoadPlaces(ctx.Files());
        struct Point {
            std::string id;
            std::string_view type, icon;
            const Marker* m;
        };
        std::vector<Point> points;
        std::set<std::string> seen;
        for (const auto& m : places.markers) {
            const auto spec = std::find_if(std::begin(Categories), std::end(Categories),
                                           [&](const Category& c) { return c.category == m.category; });
            if (spec == std::end(Categories)) {
                continue;
            }
            if (seen.contains(m.id) || !SafeId(m.id)) {
                continue;
            }
            seen.insert(m.id);
            points.push_back({m.id, spec->type, spec->icon, &m});
        }
        std::stable_sort(points.begin(), points.end(), [](const Point& a, const Point& b) {
            const auto ka = std::make_tuple(LayerIndex(a.m->layer), OrderOf(a.type));
            const auto kb = std::make_tuple(LayerIndex(b.m->layer), OrderOf(b.type));
            if (ka != kb) {
                return ka < kb;
            }
            return a.id < b.id;
        });
        Json list = Json::array();
        std::map<std::pair<std::string, std::string>, u64> by;
        u64 unnamed = 0;
        for (const auto& p : points) {
            const auto name = places.names.find(p.id);
            const bool travel = p.type == "shrine" || p.type == "tower" || p.type == "lightroot";
            list.push_back(Json{{"id", p.id},
                                {"type", p.type},
                                {"icon", p.icon},
                                {"name", name == places.names.end() ? Json(nullptr) : Json(name->second)},
                                {"layer", p.m->layer},
                                {"x", p.m->x},
                                {"y", p.m->y},
                                {"z", p.m->z},
                                {"travel", travel}});
            ++by[{p.m->layer, std::string{p.type}}];
            if (name == places.names.end() || name->second.empty()) {
                ++unnamed;
            }
        }
        const Json doc{{"version", 1},
                       {"source", "Banc/MainField + MinusField LocationArea; LocationMsg/Location.msbt (USen)"},
                       {"bounds", Json::array({-6000, -5000, 6000, 5000})},
                       {"points", list}};
        if (!WritePyJson(ctx.Out() / "points.json", doc, JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write points.json");
        }
        Json counts = Json::object();
        std::string summary;
        for (const auto& [k, v] : by) {
            counts[k.first + "/" + k.second] = v;
            summary += (summary.empty() ? "" : ", ") + k.first + "/" + k.second + " " + std::to_string(v);
        }
        ctx.Log("points: " + std::to_string(points.size()) + " (" + summary + ")");
        result = Json{{"points", points.size()}, {"byLayerType", counts}, {"unnamed", unnamed}};
        ctx.Progress("points", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        const Json doc = ReadJsonFile(out / "points.json");
        if (!doc.is_object()) {
            return {"points.json: missing or not JSON"};
        }
        const Json pts = doc.value("points", Json(nullptr));
        if (doc.value("version", Json(nullptr)) != 1 || !pts.is_array() || pts.empty()) {
            return {"points.json: no points"};
        }
        std::vector<std::string> probs;
        std::set<std::string> ids;
        std::map<std::string, int> counts;
        for (const auto& p : pts) {
            const Json pid = p.value("id", Json(nullptr));
            const std::string shown = pid.is_string() ? pid.get<std::string>() : pid.dump();
            if (!pid.is_string() || !SafeId(pid.get<std::string>())) {
                probs.push_back("points.json: bad id " + shown);
            } else if (ids.contains(shown)) {
                probs.push_back("points.json: duplicate id " + shown);
            }
            ids.insert(shown);
            const Json layer = p.value("layer", Json(nullptr));
            if (!layer.is_string() ||
                std::find(Layers.begin(), Layers.end(), layer.get<std::string>()) == Layers.end()) {
                probs.push_back("points.json: " + shown + " has layer " + layer.dump());
            }
            for (const char* k : {"x", "y", "z"}) {
                const Json v = p.value(k, Json(nullptr));
                if (!v.is_number()) {
                    probs.push_back("points.json: " + shown + " has no " + k);
                }
            }
            const Json type = p.value("type", Json(nullptr));
            ++counts[type.is_string() ? type.get<std::string>() : type.dump()];
        }
        for (const auto& [type, want] : {std::pair{"shrine", 152}, {"tower", 15}, {"lightroot", 120}}) {
            const int have = counts.contains(type) ? counts[type] : 0;
            if (have != want) {
                probs.push_back("points.json: " + std::to_string(have) + " " + type +
                                " points, the game has " + std::to_string(want));
            }
        }
        if (probs.size() > 50) {
            probs.resize(50);
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FileBytes(out / "points.json");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::unique_ptr<Part> MakePointsPart(const Json& options) {
    return std::make_unique<PointsPart>();
}

} // namespace CompanionAssets::Totk
