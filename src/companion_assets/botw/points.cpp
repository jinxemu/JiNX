// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Static map points (botw/points.py): points.json from Map/MainField/Static.smubin
// (LocationMarker), names from StaticMsg/LocationMarker.msbt (USen), and the save-flag names of
// GameData/gamedata.ssarc.

#include <algorithm>
#include <set>

#include "companion_assets/botw/botw.h"
#include "companion_assets/botw/items.h"
#include "companion_assets/msbt.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pyvalue.h"

namespace CompanionAssets::Botw {

namespace {

constexpr std::string_view StaticFile = "Map/MainField/Static.smubin";
constexpr std::string_view GameDataFile = "GameData/gamedata.ssarc";

constexpr std::pair<std::string_view, std::string_view> Types[] = {
    {"Dungeon", "shrine"},          {"Tower", "tower"},
    {"Hatago", "stable"},           {"Village", "village"},
    {"RemainsWind", "divine_beast"}, {"RemainsWater", "divine_beast"},
    {"RemainsFire", "divine_beast"}, {"RemainsElectric", "divine_beast"},
    {"Labo", "landmark"},           {"StartPoint", "landmark"},
    {"CheckPoint", "landmark"},     {"Castle", "landmark"},
};

std::string_view TypeOf(const Json& icon) {
    if (!icon.is_string()) {
        return {};
    }
    const auto& s = icon.get_ref<const std::string&>();
    for (const auto& [k, v] : Types) {
        if (s == k) {
            return v;
        }
    }
    return {};
}

bool Digits(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// re.match(r"^<prefix>(\d{n})$", s): the digits, or empty (re's "$" also before a final newline)
std::string IdNumber(std::string_view s, std::string_view prefix, std::size_t n) {
    if (s.ends_with('\n')) {
        s.remove_suffix(1);
    }
    if (!s.starts_with(prefix) || s.size() != prefix.size() + n || !Digits(s.substr(prefix.size()))) {
        return {};
    }
    return std::string{s.substr(prefix.size())};
}

// round(v, 2) of a coordinate: a float rounds, an int (or bool) stays an int
Json Round2(const Json& v) {
    if (v.is_number_float()) {
        return PyRound(v.get<double>(), 2);
    }
    if (v.is_boolean()) {
        return v.get<bool>() ? 1 : 0;
    }
    if (v.is_number()) {
        return v;
    }
    throw FormatError("Static.smubin: a marker's position is not a number");
}

std::set<std::string, std::less<>> FlagNames(GameFiles& files) {
    std::set<std::string, std::less<>> names;
    const Sarc gd{files.Read(GameDataFile)};
    for (const auto& n : gd.Names()) {
        const Json doc = BymlLoad(gd.Get(n));
        if (!PyTruthy(doc)) {
            continue;
        }
        if (!doc.is_object()) {
            throw FormatError(std::string{GameDataFile} + ": " + n + " is not a dict");
        }
        for (const auto& [key, lst] : doc.items()) {
            for (const auto& f : PyIterate(lst, std::string{GameDataFile} + " " + n)) {
                if (f.is_object() && f.contains("DataName") && f["DataName"].is_string()) {
                    names.insert(f["DataName"].get<std::string>());
                }
            }
        }
    }
    return names;
}

class PointsPart final : public Part {
public:
    std::string_view Name() const override {
        return "points";
    }

    std::vector<std::string> Required() const override {
        return {"Pack/Bootup.pack", "Pack/Bootup_USen.pack"};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out;
        for (const auto rel : {StaticFile, GameDataFile, MessagesFile}) {
            auto h = HolderOf(files, rel);
            if (std::find(out.begin(), out.end(), h) == out.end()) {
                out.push_back(std::move(h));
            }
        }
        return out;
    }

    Json Options() const override {
        return Json::object();
    }

    void Build(Context& ctx, Stage stage) override {
        if (stage != Stage::Meta) {
            return;
        }
        auto& files = ctx.Files();
        const Json stat = BymlLoad(files.Read(StaticFile));
        if (!stat.is_object()) {
            throw FormatError(std::string{StaticFile} + ": not a dict");
        }
        const Sarc msgs{files.Read(MessagesFile)};
        const auto names = Msbt::Parse(msgs.Get("StaticMsg/LocationMarker.msbt"));
        const auto flags = FlagNames(files);
        const auto markers = PyIterate(stat.value("LocationMarker", Json::array()), "LocationMarker");
        ctx.Log("points: " + std::to_string(markers.size()) + " markers, " +
                std::to_string(names.size()) + " names, " + std::to_string(flags.size()) +
                " game-data flags");

        Json pts = Json::array();
        std::set<std::string, std::less<>> seen;
        for (const Json& m : markers) {
            if (!m.is_object()) {
                throw FormatError(std::string{StaticFile} + ": a marker is not a dict");
            }
            const Json icon = m.value("Icon", Json(nullptr));
            const Json mid_v = m.value("MessageID", Json(nullptr));
            const auto type = TypeOf(icon);
            if (type.empty() || !PyTruthy(mid_v)) {
                continue; // shops (no message id of their own) and unnamed areas
            }
            if (!mid_v.is_string()) {
                throw FormatError(std::string{StaticFile} + ": a MessageID is not a string");
            }
            const auto& mid = mid_v.get_ref<const std::string&>();
            Json t = m.value("Translate", Json(nullptr));
            if (!PyTruthy(t)) {
                t = Json::object();
            }
            if (!t.is_object()) {
                throw FormatError(std::string{StaticFile} + ": a Translate is not a dict");
            }
            const Json warp = m.value("WarpDestPosName", Json(nullptr));
            std::string pid = mid;
            if (seen.contains(pid)) {
                std::string tail;
                if (PyTruthy(warp) && warp.is_string()) {
                    tail = warp.get<std::string>();
                } else if (PyTruthy(warp)) {
                    tail = PyJsonDump(warp, JsonStyle::Compact, false);
                } else {
                    tail = std::to_string(seen.size());
                }
                pid = mid + "@" + tail;
            }
            seen.insert(pid);
            const Json save = m.value("SaveFlag", Json(nullptr));
            const auto name_it = names.find(mid);
            Json p{{"id", pid},
                   {"type", std::string{type}},
                   {"icon", icon},
                   {"name", name_it == names.end() ? Json(nullptr) : Json(name_it->second)},
                   {"x", Round2(t.value("X", Json(0.0)))},
                   {"y", Round2(t.value("Y", Json(0.0)))},
                   {"z", Round2(t.value("Z", Json(0.0)))},
                   {"travel", PyTruthy(warp)},
                   {"warpDest", warp}};
            if (PyTruthy(warp) && PyTruthy(m.value("WarpDestMapName", Json(nullptr)))) {
                p["warpMap"] = m["WarpDestMapName"];
            }
            Json fl = Json::object();
            if (save.is_string() && flags.contains(save.get_ref<const std::string&>())) {
                fl["found"] = save;
            }
            for (const auto& [kind, prefix] : {std::pair<const char*, const char*>{"open", "Open_"},
                                               {"clear", "Clear_"},
                                               {"enter", "Enter_"}}) {
                const auto flag = prefix + mid;
                if (flags.contains(flag)) {
                    fl[kind] = flag;
                }
            }
            if (type == "tower") {
                const auto nn = IdNumber(mid, "Tower", 2);
                if (!nn.empty() && flags.contains("MapTower_" + nn)) {
                    fl["activated"] = "MapTower_" + nn;
                }
            }
            p["flags"] = fl;
            if (fl.contains("activated")) {
                p["flag"] = fl["activated"];
                p["flagNote"] = "the tower's activation flag MapTower_<NN> (bool); the marker's own "
                                "Location_MapTower<NN> only says the place was found";
            } else if (fl.contains("open")) {
                p["flag"] = fl["open"];
                p["flagNote"] = "inferred: Open_<id> exists in game data next to the marker's save "
                                "flag; taken as the travel unlock";
            } else if (fl.contains("found")) {
                p["flag"] = fl["found"];
                p["flagNote"] = "the marker's own SaveFlag (an s32 location state, read from "
                                "Static.smubin); which values mean unlocked is not in the static data";
            } else {
                p["flag"] = nullptr;
            }
            pts.push_back(std::move(p));
        }
        // The travel medallion has no fixed place: the game keeps it in save data
        Json tm{{"id", "TravelMedallion"},
                {"type", "travel_medallion"},
                {"icon", "WarpDLC"},
                {"name", nullptr},
                {"x", nullptr},
                {"y", nullptr},
                {"z", nullptr},
                {"travel", true},
                {"warpDest", nullptr},
                {"flags", Json::object()}};
        for (const auto& [kind, flag] :
             {std::pair<const char*, const char*>{"found", "IsGet_Obj_WarpDLC"},
              {"position", "WarpDLC_DestPos"}}) {
            if (flags.contains(flag)) {
                tm["flags"][kind] = flag;
            }
        }
        tm["flag"] = tm["flags"].value("found", Json(nullptr));
        tm["flagNote"] = "inferred from flag names; its position is the save's WarpDLC_DestPos (vector3f)";
        pts.push_back(std::move(tm));

        Json counts = Json::object();
        u64 named = 0;
        for (const auto& p : pts) {
            const auto type_name = p["type"].get<std::string>();
            counts[type_name] = JsonInt(counts.value(type_name, Json(0))) + 1;
            named += PyTruthy(p["name"]) ? 1 : 0;
        }
        const u64 total = pts.size();
        const Json doc{{"version", 1},
                       {"source", "Map/MainField/Static.smubin LocationMarker; names "
                                  "StaticMsg/LocationMarker.msbt (USen)"},
                       {"bounds", Json::array({-6000, -5000, 6000, 5000})},
                       {"points", std::move(pts)}};
        if (!WritePyJson(ctx.Out() / "points.json", doc, JsonStyle::Indent1, false)) {
            throw std::runtime_error("cannot write points.json");
        }
        result = Json{{"points", total}, {"byType", counts}, {"named", named}};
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
        std::vector<std::string> probs;
        std::set<std::string> ids;
        bool shrine = false;
        const Json list = doc.value("points", Json::array());
        for (const auto& p : list.is_array() ? list : Json::array()) {
            if (!p.is_object()) {
                continue;
            }
            const Json id = p.value("id", Json(nullptr));
            const std::string sid = id.is_string() ? id.get<std::string>() : id.dump();
            if (!ids.insert(sid).second) {
                probs.push_back("points.json: duplicate id " + sid);
            }
            const Json x = p.value("x", Json(nullptr));
            const Json z = p.value("z", Json(nullptr));
            if (!x.is_null()) {
                const double xv = JsonFloat(x), zv = JsonFloat(z);
                if (!(xv >= -6000 && xv <= 6000 && zv >= -5000 && zv <= 5000)) {
                    probs.push_back("points.json: " + sid + " outside the map");
                }
            }
            const Json type = p.value("type", Json(nullptr));
            const std::string t = type.is_string() ? type.get<std::string>() : std::string{};
            shrine = shrine || t == "shrine";
            const bool bad = (t == "tower" && IdNumber(sid, "Tower", 2).empty()) ||
                             (t == "shrine" && IdNumber(sid, "Dungeon", 3).empty());
            if (bad) {
                probs.push_back("points.json: " + t + " id " + sid + " is not the module's form");
            }
        }
        if (!shrine) {
            probs.push_back("points.json: no shrines");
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

} // namespace CompanionAssets::Botw
