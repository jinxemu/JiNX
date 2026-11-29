// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's cooking table for the Recipes tab (botw/recipes.py): recipes.json from
// Cooking/CookData.sbyml (which ingredients make which dish, by CRC32 of actor and tag names),
// Actor/ActorInfo.product.sbyml (the actors' tags and what an ingredient restores and gives) and
// the display names of items.json. Only what the inventory can hold and has a name is kept.

#include <algorithm>
#include <optional>
#include <set>

#include "companion_assets/botw/botw.h"
#include "companion_assets/botw/items.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pyvalue.h"

namespace CompanionAssets::Botw {

namespace {

constexpr std::string_view CookFile = "Cooking/CookData.sbyml";
constexpr std::size_t MaxSlots = 5; // a pot holds five

// The tag names CookData's groups are hashes of (recipes.TAGS order) and their labels
constexpr std::pair<std::string_view, std::string_view> Tags[] = {
    {"CookFruit", "fruit"},       {"CookMeat", "meat"},        {"CookFish", "fish"},
    {"CookPlant", "plant"},       {"CookMushroom", "mushroom"}, {"CookInsect", "critter"},
    {"CookEnemy", "monster part"}, {"CookOre", "ore"},
};

// ActorInfo cureItemEffectType -> the botw/1 effect kind
constexpr std::pair<std::string_view, std::string_view> EffectKinds[] = {
    {"AttackUp", "attack_up"},       {"DefenseUp", "defense_up"},
    {"ResistCold", "cold_resist"},   {"ResistHot", "heat_resist"},
    {"ResistElectric", "shock_resist"}, {"Fireproof", "fire_resist"},
    {"MovingSpeed", "speed"},        {"Quietness", "stealth"},
    {"GutsRecover", "stamina"},      {"ExGutsMaxUp", "extra_stamina"},
    {"LifeMaxUp", "extra_hearts"},
};

std::string_view TagLabel(std::string_view tag) {
    for (const auto& [k, v] : Tags) {
        if (k == tag) {
            return v;
        }
    }
    return {};
}

std::string_view EffectKind(const Json& type) {
    if (!type.is_string()) {
        return {};
    }
    for (const auto& [k, v] : EffectKinds) {
        if (k == type.get_ref<const std::string&>()) {
            return v;
        }
    }
    return {};
}

// A CookData hash as a dict key: a whole number in u32 range (Python's == on numbers)
std::optional<u32> HashKey(const Json& h) {
    const auto v = PyWhole(h);
    if (!v || *v < 0 || *v > 0xFFFFFFFFll) {
        return std::nullopt;
    }
    return static_cast<u32>(*v);
}

// _as_list(v)
std::vector<Json> AsList(const Json& v) {
    if (v.is_array()) {
        return {v.begin(), v.end()};
    }
    return {v};
}

class RecipesPart final : public Part {
public:
    std::string_view Name() const override {
        return "recipes";
    }

    std::vector<std::string> Required() const override {
        return {"Pack/Bootup.pack", "Pack/Bootup_USen.pack", std::string{StockDir},
                std::string{ActorInfoFile}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out;
        for (const auto rel : {CookFile, ActorInfoFile, MessagesFile}) {
            auto h = HolderOf(files, rel);
            if (std::find(out.begin(), out.end(), h) == out.end()) {
                out.push_back(std::move(h));
            }
        }
        for (auto& f : StockFiles(files)) {
            out.push_back(std::move(f));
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
        const Json cook = BymlLoad(files.Read(CookFile));
        if (!cook.is_object()) {
            throw FormatError(std::string{CookFile} + ": not a dict");
        }
        const Json info = BymlLoad(files.Read(ActorInfoFile));
        if (!info.is_object() || !info.contains("Actors")) {
            throw FormatError(std::string{ActorInfoFile} + ": no Actors");
        }
        const auto actors = PyIterate(info["Actors"], "Actors");
        for (const auto& a : actors) {
            if (!a.is_object()) {
                throw FormatError(std::string{ActorInfoFile} + ": an actor is not a dict");
            }
        }
        const Sarc msgs{files.Read(MessagesFile)};
        const NameMap names = ReadDisplayNames(files, msgs).names;
        const auto name_of = [](const Json& a) -> const std::string* {
            const auto it = a.find("name");
            return it != a.end() && it->is_string() ? &it->get_ref<const std::string&>() : nullptr;
        };
        const auto named = [&](const std::string* n) { return n && names.contains(*n); };

        std::map<u32, const std::string*> by_hash; // the last actor of a hash wins, as a dict
        for (const auto& a : actors) {
            if (const auto* n = name_of(a)) {
                by_hash[Crc32(*n)] = n;
            }
        }
        std::map<u32, std::string> tag_by_hash;
        for (const auto& [t, label] : Tags) {
            tag_by_hash[Crc32(t)] = std::string{t};
        }
        const auto tag_of = [&](const Json& h) -> std::string {
            const auto k = HashKey(h);
            const auto it = k ? tag_by_hash.find(*k) : tag_by_hash.end();
            return it == tag_by_hash.end() ? std::string{} : it->second;
        };

        // Groups: tag -> the named inventory items that carry it (in the order first seen)
        std::vector<std::pair<std::string, std::vector<std::string>>> groups;
        const auto group = [&](const std::string& t) -> std::vector<std::string>* {
            for (auto& [k, v] : groups) {
                if (k == t) {
                    return &v;
                }
            }
            return nullptr;
        };
        for (const auto& a : actors) {
            const auto* n = name_of(a);
            if (!named(n)) {
                continue;
            }
            const Json tags = a.value("tags", Json(nullptr));
            if (!PyTruthy(tags)) {
                continue;
            }
            if (!tags.is_object()) {
                throw FormatError(std::string{ActorInfoFile} + ": tags of " + *n + " not a dict");
            }
            for (const auto& [k, h] : tags.items()) {
                const auto t = tag_of(h);
                if (t.empty()) {
                    continue;
                }
                if (auto* g = group(t)) {
                    g->push_back(*n);
                } else {
                    groups.emplace_back(t, std::vector<std::string>{*n});
                }
            }
        }
        for (auto& [t, members] : groups) {
            SortByDisplay(members, names);
        }

        u64 dropped_slots = 0, dropped_dishes = 0;
        const auto slot = [&](const std::vector<Json>& actor_hashes,
                              const std::vector<Json>& tag_hashes) -> std::optional<Json> {
            std::set<std::string> its_set;
            for (const auto& h : actor_hashes) {
                const auto k = HashKey(h);
                const auto it = k ? by_hash.find(*k) : by_hash.end();
                if (it != by_hash.end() && named(it->second)) {
                    its_set.insert(*it->second);
                }
            }
            std::vector<std::string> its(its_set.begin(), its_set.end());
            SortByDisplay(its, names);
            std::set<std::string> gs;
            for (const auto& h : tag_hashes) {
                const auto t = tag_of(h);
                if (!t.empty() && group(t)) {
                    gs.insert(t);
                }
            }
            if (its.empty() && gs.empty()) {
                ++dropped_slots;
                return std::nullopt;
            }
            Json s = Json::object();
            if (!its.empty()) {
                s["items"] = its;
            }
            if (!gs.empty()) {
                s["groups"] = std::vector<std::string>(gs.begin(), gs.end());
            }
            return s;
        };
        const auto slots_of = [&](const Json& r, bool single) {
            std::vector<std::optional<Json>> out;
            const auto actor_groups = PyIterate(r.value("Actors", Json(nullptr)), "Actors");
            const auto tag_groups = PyIterate(r.value("Tags", Json(nullptr)), "Tags");
            if (single) {
                // One ingredient cooked alone: every name listed fills that one slot
                std::vector<Json> hs, ts;
                for (const auto& g : actor_groups) {
                    for (auto& h : AsList(g)) {
                        hs.push_back(std::move(h));
                    }
                }
                for (const auto& g : tag_groups) {
                    for (auto& h : AsList(g)) {
                        ts.push_back(std::move(h));
                    }
                }
                out.push_back(slot(hs, ts));
                return out;
            }
            for (const auto& g : actor_groups) {
                out.push_back(slot(AsList(g), {}));
            }
            for (const auto& g : tag_groups) {
                out.push_back(slot({}, AsList(g)));
            }
            return out;
        };

        std::map<std::string, std::vector<Json>> dishes;
        for (const char* sect : {"Recipes", "SingleRecipes"}) {
            const bool single = std::string_view{sect} == "SingleRecipes";
            for (const Json& r : PyIterate(cook.value(sect, Json(nullptr)), sect)) {
                if (!r.is_object()) {
                    throw FormatError(std::string{CookFile} + ": a recipe is not a dict");
                }
                const auto k = HashKey(r.value("Recipe", Json(nullptr)));
                const auto dish = k ? by_hash.find(*k) : by_hash.end();
                if (dish == by_hash.end() || !named(dish->second)) {
                    ++dropped_dishes;
                    continue;
                }
                const auto sl = slots_of(r, single);
                if (sl.empty() || sl.size() > MaxSlots ||
                    std::any_of(sl.begin(), sl.end(), [](const auto& s) { return !s; })) {
                    continue;
                }
                Json slots = Json::array();
                for (const auto& s : sl) {
                    slots.push_back(*s);
                }
                Json v{{"slots", slots}};
                const Json hb = r.value("HB", Json(nullptr));
                if (PyTruthy(hb)) {
                    v["hb"] = PyInt(hb, "HB");
                }
                if (single) {
                    v["single"] = true;
                }
                auto& d = dishes[*dish->second];
                // A single-ingredient recipe that a normal one already spells out adds nothing
                const auto hb_of = [](const Json& x) { return x.value("hb", Json(0)); };
                if (std::any_of(d.begin(), d.end(), [&](const Json& o) {
                        return o["slots"] == slots && hb_of(o) == hb_of(v);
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
        SortByDisplay(dish_ids, names);
        Json out_dishes = Json::array();
        std::set<std::string> used;
        u64 variants = 0;
        for (const auto& n : dish_ids) {
            auto vs = dishes[n];
            std::stable_sort(vs.begin(), vs.end(), [](const Json& a, const Json& b) {
                const auto ka = std::make_pair(a["slots"].size(), a.contains("single"));
                const auto kb = std::make_pair(b["slots"].size(), b.contains("single"));
                return ka < kb;
            });
            for (const auto& v : vs) {
                for (const auto& s : v["slots"]) {
                    for (const auto& i : s.value("items", Json::array())) {
                        used.insert(i.get<std::string>());
                    }
                }
            }
            variants += vs.size();
            out_dishes.push_back(Json{{"id", n}, {"name", names.at(n)}, {"variants", vs}});
        }

        // What each ingredient (an item in a slot or in a group) restores and gives
        for (const auto& [t, members] : groups) {
            used.insert(members.begin(), members.end());
        }
        Json ingredients = Json::object();
        for (const auto& n : used) {
            const auto a = std::find_if(actors.begin(), actors.end(), [&](const Json& x) {
                const auto* xn = name_of(x);
                return xn && *xn == n;
            });
            Json e = Json::object();
            const Json hp = a->value("cureItemHitPointRecover", Json(nullptr));
            if (PyTruthy(hp)) {
                e["hp"] = PyInt(hp, "cureItemHitPointRecover");
            }
            const auto kind = EffectKind(a->value("cureItemEffectType", Json(nullptr)));
            const Json level = a->value("cureItemEffectLevel", Json(nullptr));
            if (!kind.empty() && PyTruthy(level)) {
                e["fx"] = std::string{kind};
                e["pts"] = PyInt(level, "cureItemEffectLevel");
            }
            ingredients[n] = std::move(e);
        }
        Json hearts = 2.0;
        if (cook.contains("System")) {
            const Json& sys = cook["System"];
            if (!sys.is_object()) {
                throw FormatError(std::string{CookFile} + ": System is not a dict");
            }
            hearts = sys.value("LRMR", Json(2.0));
        }
        std::vector<std::string> group_ids;
        for (const auto& [t, members] : groups) {
            group_ids.push_back(t);
        }
        std::sort(group_ids.begin(), group_ids.end());
        Json groups_out = Json::object();
        for (const auto& t : group_ids) {
            groups_out[t] = Json{{"label", std::string{TagLabel(t)}}, {"items", *group(t)}};
        }
        std::set<std::string> listed = used;
        listed.insert(dish_ids.begin(), dish_ids.end());
        Json names_out = Json::object();
        for (const auto& n : listed) {
            names_out[n] = names.at(n);
        }
        const auto dish_count = out_dishes.size();
        const auto ingredient_count = ingredients.size();
        const Json doc{{"version", 1},
                       {"source", "Cooking/CookData.sbyml (Pack/Bootup.pack), "
                                  "Actor/ActorInfo.product.sbyml, names from "
                                  "Message/Msg_USen.product.ssarc"},
                       {"heartsMul", hearts},
                       {"groups", std::move(groups_out)},
                       {"ingredients", std::move(ingredients)},
                       {"names", std::move(names_out)},
                       {"dishes", std::move(out_dishes)}};
        ctx.Log("recipes: " + std::to_string(dish_count) + " dishes, " + std::to_string(variants) +
                " variants, " + std::to_string(groups.size()) + " groups, " +
                std::to_string(ingredient_count) + " ingredients (" +
                std::to_string(dropped_slots) + " slots and " + std::to_string(dropped_dishes) +
                " dishes left out: nothing the inventory holds)");
        if (!WritePyJson(ctx.Out() / "recipes.json", doc, JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write recipes.json");
        }
        Json group_sizes = Json::object();
        for (const auto& [t, members] : groups) {
            group_sizes[t] = members.size();
        }
        result = Json{{"dishes", dish_count},
                      {"variants", variants},
                      {"groups", group_sizes},
                      {"ingredients", ingredient_count}};
        ctx.Progress("recipes", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        std::set<std::string, std::less<>> kinds;
        for (const auto& [k, v] : EffectKinds) {
            kinds.emplace(v);
        }
        return CheckRecipes(out, kinds);
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FileBytes(out / "recipes.json");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::vector<std::string> CheckRecipes(const std::filesystem::path& out,
                                      const std::set<std::string, std::less<>>& kinds) {
    const Json doc = ReadJsonFile(out / "recipes.json");
    if (!doc.is_object() || !PyEqualsInt(doc.value("version", Json(nullptr)), 1)) {
        return {"recipes.json: not version 1"};
    }
    const auto object = [&](const char* key) {
        const Json v = doc.value(key, Json(nullptr));
        return v.is_object() ? v : Json::object();
    };
    const Json names = object("names");
    const Json groups = object("groups");
    const Json ingr = object("ingredients");
    const Json dishes = doc.value("dishes", Json(nullptr));
    if (!dishes.is_array() || dishes.empty()) {
        return {"recipes.json: no dishes"};
    }
    const auto ok_name = [](const Json& n) {
        if (!n.is_string()) {
            return false;
        }
        std::string_view s = n.get_ref<const std::string&>();
        if (s.ends_with('\n')) {
            s.remove_suffix(1);
        }
        return !s.empty() && s.size() <= 128 &&
               std::all_of(s.begin(), s.end(), [](char c) {
                   return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
               });
    };
    const auto has_name = [&](const Json& n) {
        return n.is_string() && names.contains(n.get_ref<const std::string&>());
    };
    std::vector<std::string> probs;
    for (const auto& [k, g] : groups.items()) {
        const bool good = g.is_object() && ok_name(Json(k)) &&
                          g.value("label", Json(nullptr)).is_string() &&
                          g.value("items", Json(nullptr)).is_array() && !g["items"].empty();
        if (!good) {
            probs.push_back("recipes.json: bad group " + k.substr(0, 60));
            continue;
        }
        for (const auto& n : g["items"]) {
            if (!has_name(n)) {
                probs.push_back("recipes.json: group " + k + " item " + n.dump() +
                                " has no name");
            }
        }
    }
    for (const auto& [n, v] : ingr.items()) {
        bool good = ok_name(Json(n)) && v.is_object();
        if (good) {
            for (const char* f : {"hp", "pts"}) {
                const Json x = v.value(f, Json(0));
                good = good && (x.is_number_integer() || x.is_boolean());
            }
            if (v.contains("fx")) {
                good = good && v["fx"].is_string() && kinds.contains(v["fx"].get<std::string>());
            }
        }
        if (!good) {
            probs.push_back("recipes.json: bad ingredient " + n.substr(0, 60));
        }
    }
    std::set<std::string> ids;
    for (const auto& d : dishes) {
        const Json did = d.is_object() ? d.value("id", Json(nullptr)) : Json(nullptr);
        if (!ok_name(did) || ids.contains(did.get<std::string>()) || !has_name(did)) {
            probs.push_back("recipes.json: bad or repeated dish " + did.dump().substr(0, 60));
            continue;
        }
        const auto id = did.get<std::string>();
        ids.insert(id);
        const Json vs = d.value("variants", Json(nullptr));
        if (!vs.is_array() || vs.empty()) {
            probs.push_back("recipes.json: " + id + " has no variants");
            continue;
        }
        for (const auto& v : vs) {
            const Json sl = v.is_object() ? v.value("slots", Json(nullptr)) : Json(nullptr);
            if (!sl.is_array() || sl.empty() || sl.size() > MaxSlots) {
                probs.push_back("recipes.json: " + id + " has a variant with " +
                                (sl.is_array() ? std::to_string(sl.size()) : sl.dump()) +
                                " slots");
                continue;
            }
            for (const auto& s : sl) {
                const Json its = s.is_object() ? s.value("items", Json::array()) : Json::array();
                const Json gs = s.is_object() ? s.value("groups", Json::array()) : Json::array();
                bool bad = !PyTruthy(its) && !PyTruthy(gs);
                for (const auto& g : gs.is_array() ? gs : Json::array()) {
                    bad = bad || !g.is_string() || !groups.contains(g.get<std::string>());
                }
                for (const auto& i : its.is_array() ? its : Json::array()) {
                    bad = bad || !has_name(i);
                }
                if (bad) {
                    probs.push_back("recipes.json: " + id + " has a slot with nothing to fill it");
                }
            }
        }
    }
    if (probs.size() > 50) {
        probs.resize(50);
    }
    return probs;
}

std::unique_ptr<Part> MakeRecipesPart(const Json& options) {
    return std::make_unique<RecipesPart>();
}

} // namespace CompanionAssets::Botw
