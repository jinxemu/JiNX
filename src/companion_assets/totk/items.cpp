// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Item facts (totk/items.py): items.json, in the shape of BotW's (the app reads both the same way):
// names and base names from ActorMsg/PouchContent.msbt (Mals/USen), descriptions, the cooked
// dishes' and elixirs' words from StaticMsg/CookEffect.msbt, and the tile facts (power, stack,
// shots) of RSDB/PouchActorInfo.

#include <algorithm>

#include "companion_assets/msbt.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pyvalue.h"
#include "companion_assets/totk/items.h"
#include "companion_assets/totk/totk.h"

namespace CompanionAssets::Totk {

namespace {

constexpr std::string_view Elixir = "Item_Cook_C_17";
constexpr std::string_view PowerCategories[] = {"Weapon", "Bow", "Shield", "Armor"};

bool PowerCategory(const Json& cat) {
    return cat.is_string() &&
           std::find(std::begin(PowerCategories), std::end(PowerCategories),
                     cat.get_ref<const std::string&>()) != std::end(PowerCategories);
}

bool EndsWith(std::string_view s, std::string_view suffix, std::string& stem) {
    if (!s.ends_with(suffix)) {
        return false;
    }
    stem = std::string{s.substr(0, s.size() - suffix.size())};
    return true;
}

// ^[A-Za-z0-9_.\-]{1,128}$
bool SafeName(std::string_view s) {
    if (s.ends_with('\n')) {
        s.remove_suffix(1);
    }
    return !s.empty() && s.size() <= 128 && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '_' || c == '.' || c == '-';
    });
}

// Characters of a UTF-8 string (code points)
std::size_t CodePoints(std::string_view s) {
    return static_cast<std::size_t>(
        std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<u8>(c) & 0xC0) != 0x80; }));
}

class ItemsPart final : public Part {
public:
    std::string_view Name() const override {
        return "items";
    }

    std::vector<std::string> Required() const override {
        return {std::string{ZsDicFile}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        auto out = ItemNameFiles(files);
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
        auto& files = ctx.Files();
        const auto in = ReadItemNames(files);
        ctx.Log("items: " + std::to_string(in.names.size()) + " named of " +
                std::to_string(in.rows.size()) + " pouch actors and " +
                std::to_string(in.icons.size()) + " icons (" + std::to_string(in.bases.size()) +
                " base names)");
        Json names = Json::object(), bases = Json::object();
        for (const auto& [k, v] : in.names) {
            names[k] = v;
        }
        for (const auto& [k, v] : in.bases) {
            bases[k] = v;
        }
        Json doc{{"version", 1},
                 {"source", "Mals/USen.Product.*.sarc.zs ActorMsg/PouchContent.msbt <ItemName>_Name (USen)"},
                 {"names", names},
                 {"baseNames", bases}};

        // cook_texts
        Json adjectives = Json::object(), elixirs = Json::object(), effect = Json::object(),
             elixir_desc = Json::object();
        const auto pack = files.Pack(MessagePack);
        if (pack->Contains(CookMessages)) {
            const auto eff = Msbt::Parse(pack->Get(CookMessages));
            std::string base = "Elixir";
            if (const auto it = in.labels.find(std::string{Elixir} + "_Name"); it != in.labels.end()) {
                if (auto s = PyStrip(it->second); !s.empty()) {
                    base = std::move(s);
                }
            }
            const auto get = [&](const std::string& label) -> const std::string* {
                const auto it = eff.find(label);
                return it == eff.end() ? nullptr : &it->second;
            };
            for (const auto& [game_kind, kind] : EffectKinds) {
                // The messages call LifeRepair HeartRepair
                const std::string game = game_kind == "LifeRepair" ? "HeartRepair" : std::string{game_kind};
                const auto* adj_text = get(game + "_Name");
                const std::string adj = adj_text ? PyStrip(*adj_text) : std::string{};
                if (!adj.empty()) {
                    adjectives[std::string{kind}] = adj;
                    const std::string icon = std::string{Elixir} + "_" + game;
                    if (in.icons.contains(icon)) {
                        elixirs[std::string{kind}] =
                            Json{{"name", adj + " " + base}, {"icon", "icons/" + icon + ".png"}};
                    }
                }
                for (auto* table : {&effect, &elixir_desc}) {
                    const std::string suffix = table == &effect ? "_Desc" : "_MedicineDesc";
                    Json levels = Json::object();
                    for (const auto& [lv, sfx] : {std::pair{"1", ""}, {"2", "_02"}, {"3", "_03"}}) {
                        const auto* t = get(game + suffix + sfx);
                        if (t && !PyStrip(*t).empty()) {
                            levels[lv] = *t;
                        }
                    }
                    if (!levels.empty()) {
                        (*table)[std::string{kind}] = levels;
                    }
                }
            }
        }
        doc["dishNames"] = adjectives;
        doc["elixirs"] = elixirs;

        // descriptions of the actors the pouch holds or that have an icon
        // Sorted by the item's name (dict(sorted(desc.items()))), not by the message label
        NameMap desc_by_name;
        for (const auto& [label, text] : in.labels) {
            std::string a;
            if (EndsWith(label, "_Caption", a) && !PyStrip(text).empty() &&
                (in.rows.contains(a) || in.icons.contains(a))) {
                desc_by_name[a] = text;
            }
        }
        Json desc = Json::object();
        for (const auto& [a, text] : desc_by_name) {
            desc[a] = text;
        }
        const u64 descriptions = desc_by_name.size();
        doc["desc"] = desc;
        doc["effectDesc"] = effect;
        doc["elixirDesc"] = elixir_desc;

        // tile_facts
        Json power = Json::object(), stack = Json::object(), shots = Json::object();
        u64 stackable = 0;
        for (const auto& [a, r] : in.rows) {
            const Json cat = r.value("PouchCategory", Json(nullptr));
            const Json v = r.value("EquipmentPerformance", Json(nullptr));
            if (PowerCategory(cat) && v.is_number_integer() && v.get<s64>() >= 0 && v.get<s64>() <= 9999) {
                power[a] = v;
            }
            if (a.starts_with("Item_Cook_")) {
                continue;
            }
            if (PowerCategory(cat) || r.contains("PouchStockable")) {
                const bool s = PyTruthy(r.value("PouchStockable", Json(nullptr)));
                stack[a] = s;
                stackable += s ? 1 : 0;
            }
            const Json n = r.value("BowShotNum", Json(nullptr));
            if (cat == "Bow" && (PyEqualsInt(n, 2) || PyEqualsInt(n, 3) || PyEqualsInt(n, 5))) {
                shots[a] = n;
            }
        }
        doc["power"] = power;
        doc["stack"] = stack;
        doc["shots"] = shots;
        doc["source"] = doc["source"].get<std::string>() +
                        "; <ItemName>_Caption, StaticMsg/CookEffect.msbt; RSDB/PouchActorInfo "
                        "(EquipmentPerformance = power, PouchStockable = stack, BowShotNum = shots)";
        ctx.Log("items: " + std::to_string(descriptions) + " descriptions, " +
                std::to_string(power.size()) + " powers, " + std::to_string(stackable) + " of " +
                std::to_string(stack.size()) + " stackable, " + std::to_string(shots.size()) +
                " bows with a burst, " + std::to_string(adjectives.size()) + " dish words, " +
                std::to_string(elixirs.size()) + " elixirs");
        if (!WritePyJson(ctx.Out() / "items.json", doc, JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write items.json");
        }
        u64 without = 0;
        for (const auto& [a, r] : in.rows) {
            without += in.names.contains(a) ? 0 : 1;
        }
        result = Json{{"named", in.names.size()},
                      {"pouchActors", in.rows.size()},
                      {"icons", in.icons.size()},
                      {"baseNames", in.bases.size()},
                      {"descriptions", descriptions},
                      {"powers", power.size()},
                      {"stackable", stackable},
                      {"pouchWithoutName", without}};
        ctx.Progress("items", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        const Json doc = ReadJsonFile(out / "items.json");
        if (!doc.is_object()) {
            return {"items.json: missing or not JSON"};
        }
        const Json names = doc.value("names", Json(nullptr));
        if (doc.value("version", Json(nullptr)) != 1 || !names.is_object() || names.empty()) {
            return {"items.json: no names"};
        }
        std::vector<std::string> probs;
        const auto key80 = [](const std::string& k) { return k.substr(0, 80); };
        const auto text_ok = [](const Json& v, std::size_t max, bool newline) {
            if (!v.is_string()) {
                return false;
            }
            const auto& s = v.get_ref<const std::string&>();
            if (s.empty() || CodePoints(s) > max) {
                return false;
            }
            return std::none_of(s.begin(), s.end(), [&](char c) {
                return static_cast<u8>(c) < 32 && !(newline && c == '\n');
            });
        };
        const Json base_names = doc.value("baseNames", Json::object());
        for (const auto* table : {&names, &base_names}) {
            if (!table->is_object()) {
                continue;
            }
            for (const auto& [k, v] : table->items()) {
                if (!SafeName(k) || !text_ok(v, 200, false)) {
                    probs.push_back("items.json: bad entry '" + key80(k) + "'");
                }
            }
        }
        const Json power = doc.value("power", Json::object());
        if (power.is_object()) {
            for (const auto& [k, v] : power.items()) {
                if (!SafeName(k) || !v.is_number_integer() || v.get<s64>() < 0 || v.get<s64>() > 9999) {
                    probs.push_back("items.json: bad power '" + key80(k) + "'");
                }
            }
        }
        const Json stack = doc.value("stack", Json::object());
        if (stack.is_object()) {
            for (const auto& [k, v] : stack.items()) {
                if (!SafeName(k) || !v.is_boolean()) {
                    probs.push_back("items.json: bad stack '" + key80(k) + "'");
                }
            }
        }
        const Json shots = doc.value("shots", Json::object());
        if (shots.is_object()) {
            for (const auto& [k, v] : shots.items()) {
                if (!SafeName(k) || !(PyEqualsInt(v, 2) || PyEqualsInt(v, 3) || PyEqualsInt(v, 5))) {
                    probs.push_back("items.json: bad shots '" + key80(k) + "'");
                }
            }
        }
        const Json desc = doc.value("desc", Json::object());
        if (desc.is_object()) {
            for (const auto& [k, v] : desc.items()) {
                if (!SafeName(k) || !text_ok(v, 800, true) || PyStrip(v.get<std::string>()).empty()) {
                    probs.push_back("items.json: bad desc '" + key80(k) + "'");
                }
            }
        }
        const Json elixirs = doc.value("elixirs", Json::object());
        if (elixirs.is_object()) {
            for (const auto& [kind, e] : elixirs.items()) {
                bool ok = e.is_object() && e.value("name", Json(nullptr)).is_string();
                if (ok) {
                    const Json icon = e.value("icon", Json(nullptr));
                    const std::string s = icon.is_string() ? icon.get<std::string>() : icon.dump();
                    ok = s.starts_with("icons/") && s.ends_with(".png") && s.size() > 10 &&
                         SafeName(s.substr(6, s.size() - 10));
                }
                if (!ok) {
                    probs.push_back("items.json: elixir " + kind + " has no name or icon");
                }
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FileBytes(out / "items.json");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::vector<std::string> IconNames(GameFiles& files) {
    std::vector<std::string> out;
    for (const auto& n : files.Raw().List(IconDir)) {
        if (n.ends_with(IconExt)) {
            out.push_back(n.substr(0, n.size() - IconExt.size()));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> ItemNameFiles(GameFiles& files) {
    auto out = Stored(files, {std::string{PouchFile}, std::string{MessagePack}});
    // The icons are listed (their names are read)
    for (const auto& n : IconNames(files)) {
        out.push_back(std::string{IconDir} + "/" + n + std::string{IconExt});
    }
    return out;
}

ItemNames ReadItemNames(GameFiles& files) {
    ItemNames out;
    const Json root = BymlLoad(files.Read(PouchFile));
    for (const auto& r : PyIterate(root, "PouchActorInfo")) {
        if (!r.is_object()) {
            throw FormatError("'" + std::string{r.type_name()} + "' object has no attribute 'get'");
        }
        const Json id = r.value("__RowId", Json(nullptr));
        if (id.is_string()) {
            out.rows[id.get<std::string>()] = r;
        }
    }
    for (auto& n : IconNames(files)) {
        out.icons.insert(std::move(n));
    }
    const auto pack = files.Pack(MessagePack);
    out.labels = Msbt::Parse(pack->Get(PouchMessages));
    for (const auto& [label, raw] : out.labels) {
        const std::string text = PyStrip(raw);
        if (text.empty()) {
            continue;
        }
        std::string a;
        if (EndsWith(label, "_BaseName", a)) {
            if (out.rows.contains(a) || out.icons.contains(a)) {
                out.bases[a] = text;
            }
        } else if (EndsWith(label, "_Name", a)) {
            if (out.rows.contains(a) || out.icons.contains(a)) {
                out.names[a] = text;
            }
        }
    }
    return out;
}

std::unique_ptr<Part> MakeItemsPart(const Json& options) {
    return std::make_unique<ItemsPart>();
}

} // namespace CompanionAssets::Totk
