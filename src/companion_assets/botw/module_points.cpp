// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <map>
#include <set>

#include "companion_assets/botw/module_points.h"
#include "companion_assets/formats.h"

namespace CompanionAssets::Botw {

namespace {

constexpr std::string_view StaticFile = "Map/MainField/Static.smubin";

constexpr std::string_view DrawnIcons[] = {
    "Dungeon",      "Tower",        "Hatago",          "Village",
    "RemainsWind",  "RemainsWater", "RemainsFire",     "RemainsElectric",
    "Labo",         "StartPoint",   "CheckPoint",      "Castle",
};

bool Drawn(std::string_view icon) {
    return std::find(std::begin(DrawnIcons), std::end(DrawnIcons), icon) != std::end(DrawnIcons);
}

// "<prefix><n digits>": the number, or -1
int Numbered(std::string_view s, std::string_view prefix, std::size_t n) {
    if (!s.starts_with(prefix) || s.size() != prefix.size() + n) {
        return -1;
    }
    int v = 0;
    for (const char c : s.substr(prefix.size())) {
        if (c < '0' || c > '9') {
            return -1;
        }
        v = v * 10 + (c - '0');
    }
    return v;
}

// A string member of a marker, empty when it is missing or not a string
std::string Str(const Json& m, const char* key) {
    const auto it = m.find(key);
    return it != m.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

void CheckChars(const std::string& s) {
    for (const char c : s) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '/' || c == '.' ||
                        c == '@';
        if (!ok) {
            throw FormatError("unexpected characters in " + s);
        }
    }
}

std::pair<std::vector<u8>, std::string> LoadStatic(Source& source) {
    if (auto loose = source.Read(StaticFile)) {
        return {std::move(*loose), std::string{StaticFile}};
    }
    for (const char* pack : {"Pack/Bootup.pack", "Pack/TitleBG.pack"}) {
        auto data = source.Read(pack);
        if (!data) {
            continue;
        }
        const Sarc sarc{std::move(*data)};
        const std::string names[] = {std::string{StaticFile}, "/" + std::string{StaticFile}};
        for (const std::string& name : names) {
            if (sarc.Contains(name)) {
                const auto blob = sarc.Get(name);
                return {std::vector<u8>(blob.begin(), blob.end()),
                        std::string{pack} + ":" + std::string{StaticFile}};
            }
        }
    }
    throw FormatError(std::string{StaticFile} +
                      " not found (loose or in Pack/Bootup.pack, Pack/TitleBG.pack)");
}

} // Anonymous namespace

ModulePoints BuildModulePoints(Source& source) {
    auto [blob, from] = LoadStatic(source);
    const Json root = BymlLoad(blob);
    if (!root.is_object()) {
        throw FormatError(std::string{StaticFile} + ": not a dict");
    }
    const auto lm = root.find("LocationMarker");
    const Json markers = lm != root.end() && lm->is_array() ? *lm : Json::array();

    // found flag per point id: the marker's own SaveFlag. A second record with the same
    // MessageID is <id>@<WarpDestPosName> (else @<count of ids so far>).
    std::map<std::string, std::string> found;
    std::vector<std::string> order;
    std::set<std::string> seen;
    for (const Json& m : markers) {
        if (!m.is_object()) {
            continue;
        }
        const std::string mid = Str(m, "MessageID");
        if (!Drawn(Str(m, "Icon")) || mid.empty()) {
            continue;
        }
        std::string pid = mid;
        if (seen.contains(pid)) {
            const std::string warp = Str(m, "WarpDestPosName");
            pid = mid + "@" + (warp.empty() ? std::to_string(seen.size()) : warp);
        }
        seen.insert(pid);
        order.push_back(pid);
        const std::string save = Str(m, "SaveFlag");
        if (save.starts_with("Location_")) {
            found[pid] = save;
        }
    }

    struct Travel {
        int kind;
        std::string flag, map, pos;
    };
    std::map<std::string, Travel> travel;
    for (const Json& m : markers) {
        if (!m.is_object()) {
            continue;
        }
        const std::string icon = Str(m, "Icon");
        const std::string mid = Str(m, "MessageID");
        Travel t;
        if (icon == "Dungeon") {
            const int n = Numbered(mid, "Dungeon", 3);
            if (n < 0 || n > 119) {
                continue; // the base game's shrines Dungeon000..119 only
            }
            t = {0, "Open_" + mid, {}, {}};
        } else if (icon == "Tower") {
            const int n = Numbered(mid, "Tower", 2);
            if (n < 1 || n > 15) {
                continue;
            }
            t = {1, "MapTower_" + mid.substr(5), {}, {}};
        } else {
            continue;
        }
        t.map = Str(m, "WarpDestMapName");
        t.pos = Str(m, "WarpDestPosName");
        if (t.map.empty() || t.pos.empty()) {
            throw FormatError(mid + " has no warp destination");
        }
        if (!travel.emplace(mid, std::move(t)).second) {
            throw FormatError("duplicate id " + mid);
        }
    }
    const auto shrines = std::count_if(travel.begin(), travel.end(),
                                       [](const auto& p) { return p.second.kind == 0; });
    const auto towers = static_cast<std::ptrdiff_t>(travel.size()) - shrines;
    if (shrines != 120 || towers != 15) {
        throw FormatError("expected 120 shrines + 15 towers, got " + std::to_string(shrines) +
                          " + " + std::to_string(towers));
    }

    // the module's name rule must agree with the SaveFlag of every point that has one
    for (const auto& [pid, flag] : found) {
        const std::string base = pid.substr(0, pid.find('@'));
        std::string want;
        if (base == "TamurulHatago_02") {
            want = "Location_TamourHatago2";
        } else if (Numbered(base, "Tower", 2) >= 0) {
            want = "Location_MapTower" + base.substr(5);
        } else {
            want = "Location_" + base;
        }
        if (want != flag) {
            throw FormatError("found flag of " + pid + " is " + flag + ", the name rule gives " +
                              want);
        }
    }

    ModulePoints out;
    out.from = std::move(from);
    std::vector<std::string> ids;
    for (const auto& [id, t] : travel) {
        ids.push_back(id);
    }
    std::stable_sort(ids.begin(), ids.end(), [&travel](const std::string& a, const std::string& b) {
        const int ka = travel.at(a).kind, kb = travel.at(b).kind;
        return ka != kb ? ka < kb : a < b;
    });
    for (const auto& id : ids) {
        const auto& t = travel.at(id);
        ModulePoint p{id, t.kind, t.flag, std::nullopt, t.map, t.pos, std::nullopt};
        if (t.kind == 0) {
            p.clear_flag = "Clear_" + id;
        }
        if (const auto f = found.find(id); f != found.end()) {
            p.found_flag = f->second;
        }
        out.points.push_back(std::move(p));
    }
    for (const auto& pid : order) {
        if (!travel.contains(pid)) {
            if (const auto f = found.find(pid); f != found.end()) {
                out.extra.push_back({pid, f->second});
            }
        }
    }
    for (const auto& p : out.points) {
        for (const auto* s : {&p.id, &p.unlock_flag, &p.warp_map, &p.warp_pos}) {
            CheckChars(*s);
        }
        CheckChars(p.clear_flag.value_or(""));
        CheckChars(p.found_flag.value_or(""));
    }
    for (const auto& e : out.extra) {
        CheckChars(e.id);
        CheckChars(e.found_flag);
    }
    return out;
}

std::string EncodeModulePoints(const ModulePoints& table) {
    std::string rows;
    const auto row = [&rows](const std::string& r) {
        if (!rows.empty()) {
            rows += ';';
        }
        rows += r;
    };
    for (const auto& p : table.points) {
        row("P," + p.id + "," + std::to_string(p.kind) + "," + p.unlock_flag + "," +
            p.clear_flag.value_or("") + "," + p.warp_map + "," + p.warp_pos + "," +
            p.found_flag.value_or(""));
    }
    for (const auto& e : table.extra) {
        row("E," + e.id + "," + e.found_flag);
    }
    return rows;
}

} // namespace CompanionAssets::Botw
