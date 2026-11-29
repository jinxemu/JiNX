// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The cooking table for the Recipes tab (totk/recipes.py): recipes.json from
// Cooking/CookingTable.game__cooking__Table.bgyml (every dish with its slots), the recipe book's
// order (Cooking/RecipeCardTable), the actors' tags (RSDB/Tag, a bit table) and what each
// ingredient restores and gives (RSDB/PouchActorInfo). The same shape as the BotW file.

#include <algorithm>
#include <set>

#include "companion_assets/botw/items.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pyvalue.h"
#include "companion_assets/totk/items.h"
#include "companion_assets/totk/totk.h"

namespace CompanionAssets::Totk {

namespace {

constexpr std::string_view CookFile = "Cooking/CookingTable.game__cooking__Table.bgyml";
constexpr std::string_view BookFile =
    "Cooking/RecipeCardTable/RecipeCardTable.game__cooking__RecipeCardTable.bgyml";
constexpr std::string_view TagFile = "RSDB/Tag.Product.143.rstbl.byml";
constexpr std::size_t MaxSlots = 5;

// CookingTable tags -> our word for the group
constexpr std::pair<std::string_view, std::string_view> Tags[] = {
    {"CookFruit", "fruit"},
    {"CookMeat", "meat"},
    {"CookFish", "fish"},
    {"CookPlant", "plant"},
    {"CookMushroom", "mushroom"},
    {"CookInsect", "critter"},
    {"CookEnemy", "monster part"},
    {"CookOre", "ore"},
    {"CookSpice", "spice"},
    {"CookOther", "other"},
    {"CookEMedicine", "elixir medicine"},
    {"CookForeign", "foreign"},
    {"CookGolem", "construct part"},
    {"CookLowPrice", "low price"},
    {"CookValue1", "value 1"},
};

std::string_view TagLabel(std::string_view tag) {
    for (const auto& [t, label] : Tags) {
        if (t == tag) {
            return label;
        }
    }
    return {};
}

std::string_view EffectKind(const Json& cure) {
    if (!cure.is_string()) {
        return {};
    }
    for (const auto& [game, kind] : EffectKinds) {
        if (game == cure.get_ref<const std::string&>()) {
            return kind;
        }
    }
    return {};
}

std::string Str(const Json& v) {
    return v.is_string() ? v.get<std::string>() : std::string{};
}

// tag_table: actor -> tags, from the bit table (PathList holds three strings per row: folder,
// actor, extension; the table one bit per tag per row, row after row, lowest bit first). The
// actors in the order of their first row.
std::vector<std::pair<std::string, std::set<std::string>>> TagTable(GameFiles& files) {
    const Json t = BymlLoad(files.Read(TagFile));
    if (!t.is_object() || !t.contains("TagList") || !t.contains("PathList") || !t.contains("BitTable")) {
        throw FormatError("'TagList'");
    }
    const Json& tags = t["TagList"];
    const Json& path = t["PathList"];
    const Json& bits_v = t["BitTable"];
    if (!tags.is_array() || !path.is_array() || !bits_v.is_binary()) {
        throw FormatError("RSDB/Tag: unexpected table types");
    }
    const auto& bits = bits_v.get_binary();
    const std::size_t n = tags.size();
    const std::size_t rows = path.size() / 3;
    const auto bit = [&](std::size_t k) {
        return k / 8 < bits.size() && ((bits[k / 8] >> (k % 8)) & 1);
    };
    std::vector<std::pair<std::string, std::set<std::string>>> out;
    for (std::size_t r = 0; r < rows; ++r) {
        std::set<std::string> set;
        for (std::size_t i = 0; i < n; ++i) {
            if (bit(r * n + i)) {
                set.insert(Str(tags[i]));
            }
        }
        if (set.empty()) {
            continue;
        }
        const std::string actor = Str(path[3 * r + 1]);
        const auto it = std::find_if(out.begin(), out.end(), [&](const auto& e) { return e.first == actor; });
        if (it != out.end()) {
            it->second = std::move(set);
        } else {
            out.emplace_back(actor, std::move(set));
        }
    }
    return out;
}

class RecipesPart final : public Part {
public:
    std::string_view Name() const override {
        return "recipes";
    }

    std::vector<std::string> Required() const override {
        return {std::string{ZsDicFile}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        auto out = Stored(files, {std::string{CookFile}, std::string{BookFile}, std::string{TagFile}});
        for (auto& f : ItemNameFiles(files)) {
            if (std::find(out.begin(), out.end(), f) == out.end()) {
                out.push_back(std::move(f));
            }
        }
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
        const Json cook = BymlLoad(files.Read(CookFile));
        const Json book = BymlLoad(files.Read(BookFile));
        if (!cook.is_object() || !book.is_object()) {
            throw FormatError("'list' object has no attribute 'get'");
        }
        const auto in = ReadItemNames(files);
        const auto& names = in.names;
        const auto carried = TagTable(files);
        const auto holdable = [&](const std::string& a) {
            return in.rows.contains(a) || in.icons.contains(a);
        };
        // The groups in the tags' order (the Python's set order is not fixed); members sorted
        std::vector<std::pair<std::string, std::vector<std::string>>> groups;
        for (const auto& [tag, label] : Tags) {
            std::vector<std::string> members;
            for (const auto& [actor, tg] : carried) {
                if (names.contains(actor) && holdable(actor) && tg.contains(std::string{tag})) {
                    members.push_back(actor);
                }
            }
            if (!members.empty()) {
                Botw::SortByDisplay(members, names);
                groups.emplace_back(std::string{tag}, std::move(members));
            }
        }
        const auto is_group = [&](const std::string& t) {
            return std::any_of(groups.begin(), groups.end(), [&](const auto& g) { return g.first == t; });
        };
        u64 dropped_slots = 0, dropped_dishes = 0;
        const auto slot = [&](const Json& entry) -> Json {
            std::set<std::string> its, gs;
            const Json targets = entry.is_object() ? entry.value("TargetList", Json(nullptr)) : Json(nullptr);
            for (const auto& tg : PyIterate(targets, "TargetList")) {
                if (!tg.is_object()) {
                    continue;
                }
                const Json type = tg.value("Type", Json(nullptr));
                const Json name = tg.value("Name", Json(nullptr));
                if (type == "Actor" && name.is_string() && names.contains(name.get<std::string>())) {
                    its.insert(name.get<std::string>());
                } else if (type == "Tag" && name.is_string() && is_group(name.get<std::string>())) {
                    gs.insert(name.get<std::string>());
                }
            }
            if (its.empty() && gs.empty()) {
                ++dropped_slots;
                return nullptr;
            }
            Json s = Json::object();
            if (!its.empty()) {
                std::vector<std::string> list(its.begin(), its.end());
                Botw::SortByDisplay(list, names);
                s["items"] = list;
            }
            if (!gs.empty()) {
                s["groups"] = std::vector<std::string>(gs.begin(), gs.end());
            }
            return s;
        };
        std::map<std::string, std::vector<Json>> dishes;
        for (const char* sect : {"RecipeList", "SingleRecipeList"}) {
            const Json list = cook.value(sect, Json(nullptr));
            for (const auto& r : PyIterate(list, sect)) {
                if (!r.is_object()) {
                    throw FormatError("'" + std::string{r.type_name()} + "' object has no attribute 'get'");
                }
                const Json dish_v = r.value("ResultActorName", Json(nullptr));
                if (!dish_v.is_string() || !names.contains(dish_v.get<std::string>())) {
                    ++dropped_dishes;
                    continue;
                }
                const std::string dish = dish_v.get<std::string>();
                Json sl = Json::array();
                bool missing = false;
                const Json materials = r.value("MaterialList", Json(nullptr));
                for (const auto& m : PyIterate(materials, "MaterialList")) {
                    Json s = slot(m);
                    missing = missing || s.is_null();
                    sl.push_back(std::move(s));
                }
                if (sl.empty() || missing || sl.size() > MaxSlots) {
                    continue;
                }
                Json v{{"slots", sl}};
                const Json bonus = r.value("Bonus", Json(nullptr));
                const Json hb = PyTruthy(bonus) && bonus.is_object() ? bonus.value("Heart", Json(nullptr)) : Json(nullptr);
                if (PyTruthy(hb)) {
                    v["hb"] = PyInt(hb, "Heart");
                }
                if (std::string_view{sect} == "SingleRecipeList") {
                    v["single"] = true;
                }
                auto& d = dishes[dish];
                const s64 vhb = v.contains("hb") ? v["hb"].get<s64>() : 0;
                if (std::any_of(d.begin(), d.end(), [&](const Json& o) {
                        return o["slots"] == sl && (o.contains("hb") ? o["hb"].get<s64>() : 0) == vhb;
                    })) {
                    continue;
                }
                d.push_back(std::move(v));
            }
        }
        std::vector<std::string> dish_ids;
        for (const auto& [n, vs] : dishes) {
            dish_ids.push_back(n);
        }
        Botw::SortByDisplay(dish_ids, names);
        Json out_dishes = Json::array();
        u64 variants = 0;
        std::set<std::string> used;
        for (const auto& n : dish_ids) {
            auto vs = dishes[n];
            std::stable_sort(vs.begin(), vs.end(), [](const Json& a, const Json& b) {
                const auto ka = std::make_pair(a["slots"].size(), a.contains("single"));
                const auto kb = std::make_pair(b["slots"].size(), b.contains("single"));
                return ka < kb;
            });
            variants += vs.size();
            for (const auto& v : vs) {
                for (const auto& s : v["slots"]) {
                    if (s.contains("items")) {
                        for (const auto& i : s["items"]) {
                            used.insert(i.get<std::string>());
                        }
                    }
                }
            }
            out_dishes.push_back(Json{{"id", n}, {"name", names.find(n)->second}, {"variants", vs}});
        }
        for (const auto& [t, members] : groups) {
            used.insert(members.begin(), members.end());
        }
        Json ingredients = Json::object();
        for (const auto& n : used) {
            Json e = Json::object();
            const auto rit = in.rows.find(n);
            if (rit != in.rows.end()) {
                const Json& row = rit->second;
                const Json hp = row.value("HitPointRecover", Json(nullptr));
                if (PyTruthy(hp)) {
                    e["hp"] = PyInt(hp, "HitPointRecover");
                }
                const auto kind = EffectKind(row.value("CureEffectType", Json(nullptr)));
                const Json level = row.value("CureEffectLevel", Json(nullptr));
                if (!kind.empty() && PyTruthy(level)) {
                    e["fx"] = kind;
                    e["pts"] = PyInt(level, "CureEffectLevel");
                }
            }
            ingredients[n] = e;
        }
        Json group_doc = Json::object();
        {
            std::vector<std::string> sorted;
            for (const auto& [t, members] : groups) {
                sorted.push_back(t);
            }
            std::sort(sorted.begin(), sorted.end());
            for (const auto& t : sorted) {
                const auto it = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == t; });
                group_doc[t] = Json{{"label", TagLabel(t)}, {"items", it->second}};
            }
        }
        std::set<std::string> all = used;
        all.insert(dish_ids.begin(), dish_ids.end());
        Json name_doc = Json::object();
        for (const auto& n : all) {
            name_doc[n] = names.find(n)->second;
        }
        Json book_list = Json::array();
        for (const auto& n : PyIterate(book.value("RecipeArray", Json(nullptr)), "RecipeArray")) {
            if (n.is_string() && dishes.contains(n.get<std::string>())) {
                book_list.push_back(n);
            }
        }
        const Json system_v = cook.value("SystemData", Json(nullptr));
        const Json system = PyTruthy(system_v) ? system_v : Json::object();
        const Json doc{{"version", 1},
                       {"source", "Cooking/CookingTable.game__cooking__Table.bgyml, RSDB/Tag + "
                                  "PouchActorInfo, names from Mals/USen ActorMsg/PouchContent.msbt"},
                       {"heartsMul", system.is_object() ? system.value("LifeRecoverRate", Json(2.0)) : Json(2.0)},
                       {"groups", group_doc},
                       {"ingredients", ingredients},
                       {"names", name_doc},
                       {"dishes", out_dishes},
                       {"book", book_list}};
        ctx.Log("recipes: " + std::to_string(out_dishes.size()) + " dishes, " +
                std::to_string(variants) + " variants, " + std::to_string(groups.size()) +
                " groups, " + std::to_string(ingredients.size()) + " ingredients, " +
                std::to_string(book_list.size()) + " in the recipe book (" +
                std::to_string(dropped_slots) + " slots and " + std::to_string(dropped_dishes) +
                " dishes left out: nothing the inventory holds)");
        if (!WritePyJson(ctx.Out() / "recipes.json", doc, JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write recipes.json");
        }
        Json counts = Json::object();
        for (const auto& [t, members] : groups) {
            counts[t] = members.size();
        }
        result = Json{{"dishes", out_dishes.size()},
                      {"variants", variants},
                      {"groups", counts},
                      {"ingredients", ingredients.size()},
                      {"book", book_list.size()}};
        ctx.Progress("recipes", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        std::set<std::string, std::less<>> kinds;
        for (const auto& [game, kind] : EffectKinds) {
            kinds.emplace(kind);
        }
        return Botw::CheckRecipes(out, kinds);
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FileBytes(out / "recipes.json");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::unique_ptr<Part> MakeRecipesPart(const Json& options) {
    return std::make_unique<RecipesPart>();
}

} // namespace CompanionAssets::Totk
