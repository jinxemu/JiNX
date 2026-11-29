// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Item display names, descriptions and what an item's tile shows (botw/items.py): items.json from
// the English (US) messages (Message/Msg_USen.product.ssarc ActorType/*.msbt, "<ItemName>_Name"
// and "_Desc", StaticMsg/CookEffect.msbt) and Actor/ActorInfo.product.sbyml (power, CanStack,
// a bow's burst), for the actors with an inventory icon (UI/StockItem).

#include <algorithm>
#include <chrono>
#include <set>
#include <system_error>

#include "companion_assets/botw/botw.h"
#include "companion_assets/botw/items.h"
#include "companion_assets/msbt.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pyvalue.h"

namespace CompanionAssets::Botw {

namespace {

// The tag hash of "CanStack" (crc32): the tile shows the count "xN" when an actor has it
constexpr s64 CanStack = 0x9b44906f;
constexpr std::string_view ArmorField = "armorDefenceAddLevel";
constexpr s64 ShotIcons[] = {2, 3, 5};

// The module's effect kinds -> the game's effect names (StaticMsg/CookEffect.msbt labels and the
// suffix of the elixir's icon), in items.EFFECTS order
constexpr std::pair<std::string_view, std::string_view> Effects[] = {
    {"extra_hearts", "LifeMaxUp"},   {"heat_resist", "ResistHot"},
    {"cold_resist", "ResistCold"},   {"shock_resist", "ResistElectric"},
    {"fire_resist", "Fireproof"},    {"attack_up", "AttackUp"},
    {"defense_up", "DefenseUp"},     {"stealth", "Quietness"},
    {"speed", "AllSpeed"},           {"stamina", "GutsRecover"},
    {"extra_stamina", "ExGutsMaxUp"},
};
constexpr std::string_view Elixir = "Item_Cook_C_17";
constexpr std::string_view CookEffectFile = "StaticMsg/CookEffect.msbt";
constexpr std::string_view CookResultFile = "ActorType/CookResult.msbt";

std::string Lookup(const NameMap& m, const std::string& key, std::string fallback = {}) {
    const auto it = m.find(key);
    return it == m.end() ? fallback : it->second;
}

// ActorType/*.msbt, sorted
std::vector<std::string> ActorTypeFiles(const Sarc& msgs) {
    std::vector<std::string> out;
    for (const auto& n : msgs.Names()) {
        if (n.starts_with("ActorType/") && n.ends_with(".msbt")) {
            out.push_back(n);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::set<std::string, std::less<>> FoldedStock(GameFiles& files) {
    std::set<std::string, std::less<>> out;
    for (const auto& n : StockItems(files)) {
        out.insert(WithoutDye(n));
    }
    return out;
}

bool SafeChars(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '_' || c == '.' || c == '-';
    });
}

// SAFE_NAME = ^[A-Za-z0-9_.\-]{1,128}$ (re's "$" also matches before a final newline)
bool SafeName(std::string_view s) {
    if (s.ends_with('\n')) {
        s.remove_suffix(1);
    }
    return s.size() <= 128 && SafeChars(s);
}

std::size_t CodePoints(std::string_view s) {
    return static_cast<std::size_t>(std::count_if(
        s.begin(), s.end(), [](char c) { return (static_cast<u8>(c) & 0xC0) != 0x80; }));
}

class ItemsPart final : public Part {
public:
    std::string_view Name() const override {
        return "items";
    }

    std::vector<std::string> Required() const override {
        return {"Pack/Bootup_USen.pack", std::string{StockDir}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        // The messages, the actor list, and the stock item files (their names are read)
        std::vector<std::string> out{HolderOf(files, MessagesFile)};
        if (files.Exists(ActorInfoFile)) {
            out.emplace_back(ActorInfoFile);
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
        const Sarc msgs{files.Read(MessagesFile)};
        const auto stock_names = StockItems(files);
        const auto stock = FoldedStock(files);

        // Names and descriptions: the first file (sorted) that labels an actor wins
        const auto dn = ReadDisplayNames(files, msgs);
        ctx.Log("items: " + std::to_string(dn.files) + " message files, " +
                std::to_string(dn.names.size()) + " of " + std::to_string(dn.stock) +
                " stock items named");
        NameMap desc;
        for (const auto& f : ActorTypeFiles(msgs)) {
            for (const auto& [label, text] : Msbt::Parse(msgs.Get(f))) {
                if (!label.ends_with("_Desc")) {
                    continue;
                }
                auto actor = label.substr(0, label.size() - 5);
                if (stock.contains(actor) && !desc.contains(actor) && !PyStrip(text).empty()) {
                    desc.emplace(std::move(actor), text);
                }
            }
        }

        // Cooked dishes and elixirs (cook_names), the effect sentences (descriptions)
        Json adjectives = Json::object();
        Json elixirs = Json::object();
        Json effect = Json::object();
        Json elixir_desc = Json::object();
        if (msgs.Contains(CookEffectFile)) {
            const auto eff = Msbt::Parse(msgs.Get(CookEffectFile));
            NameMap results;
            if (msgs.Contains(CookResultFile)) {
                results = Msbt::Parse(msgs.Get(CookResultFile));
            }
            const auto base =
                PyStrip(Lookup(results, std::string{Elixir} + "_BaseName", "Elixir"));
            const std::set<std::string, std::less<>> icons(stock_names.begin(), stock_names.end());
            for (const auto& [kind, game] : Effects) {
                const auto adj = PyStrip(Lookup(eff, std::string{game} + "_Name"));
                if (adj.empty()) {
                    continue;
                }
                adjectives[std::string{kind}] = adj;
                const auto icon = std::string{Elixir} + "_" + std::string{game};
                if (icons.contains(icon)) {
                    elixirs[std::string{kind}] =
                        Json{{"name", adj + " " + base}, {"icon", "icons/" + icon + ".png"}};
                }
            }
            for (const auto& [kind, game] : Effects) {
                for (const auto& [table, suffix] :
                     {std::pair<Json*, std::string_view>{&effect, "_Desc"},
                      std::pair<Json*, std::string_view>{&elixir_desc, "_MedicineDesc"}}) {
                    Json levels = Json::object();
                    for (const auto& [lv, sfx] : {std::pair<const char*, const char*>{"1", ""},
                                                  {"2", "_02"},
                                                  {"3", "_03"}}) {
                        const auto it = eff.find(std::string{game} + std::string{suffix} + sfx);
                        if (it != eff.end() && !PyStrip(it->second).empty()) {
                            levels[lv] = it->second;
                        }
                    }
                    if (!levels.empty()) {
                        (*table)[std::string{kind}] = std::move(levels);
                    }
                }
            }
        }

        // What the tile shows (tile_facts)
        std::map<std::string, Json, std::less<>> power, shots;
        std::map<std::string, bool, std::less<>> stack;
        if (files.Exists(ActorInfoFile)) {
            const Json info = BymlLoad(files.Read(ActorInfoFile));
            if (!info.is_object() || !info.contains("Actors")) {
                throw FormatError(std::string{ActorInfoFile} + ": no Actors");
            }
            for (const Json& a : PyIterate(info["Actors"], "Actors")) {
                if (!a.is_object()) {
                    throw FormatError(std::string{ActorInfoFile} + ": an actor is not a dict");
                }
                const Json name_v = a.value("name", Json(nullptr));
                if (!name_v.is_string() || !stock.contains(name_v.get_ref<const std::string&>())) {
                    continue;
                }
                const auto& name = name_v.get_ref<const std::string&>();
                bool can_stack = false;
                const Json tags = a.value("tags", Json(nullptr));
                if (tags.is_object()) {
                    for (const auto& [k, h] : tags.items()) {
                        can_stack = can_stack || PyEqualsInt(h, CanStack);
                    }
                }
                stack[name] = can_stack;
                const Json profile_v = a.value("profile", Json(""));
                const std::string profile =
                    profile_v.is_string() ? profile_v.get<std::string>() : std::string{};
                std::string field;
                if (profile.starts_with("Armor")) {
                    field = ArmorField;
                } else if (profile.starts_with("Weapon")) {
                    field = profile == "WeaponShield" ? "weaponCommonGuardPower" : "attackPower";
                }
                if (!field.empty() && a.contains(field) && a[field].is_number_integer()) {
                    power[name] = a[field];
                }
                if (profile == "WeaponBow") {
                    Json n = 1;
                    if (PyTruthy(a.value("bowIsLeadShot", Json(nullptr)))) {
                        n = a.value("bowLeadShotNum", Json(nullptr));
                    } else if (PyTruthy(a.value("bowIsRapidFire", Json(nullptr)))) {
                        n = a.value("bowRapidFireNum", Json(nullptr));
                    }
                    if (std::any_of(std::begin(ShotIcons), std::end(ShotIcons),
                                    [&](s64 s) { return PyEqualsInt(n, s); })) {
                        shots[name] = n;
                    }
                }
            }
        }
        const auto stackable = static_cast<std::size_t>(
            std::count_if(stack.begin(), stack.end(), [](const auto& e) { return e.second; }));
        ctx.Log("items: " + std::to_string(power.size()) + " powers, " +
                std::to_string(stackable) + " of " + std::to_string(stack.size()) +
                " stackable, " + std::to_string(shots.size()) + " bows with a burst");

        const auto object_of = [](const auto& m) {
            Json o = Json::object();
            for (const auto& [k, v] : m) {
                o[k] = v;
            }
            return o;
        };
        Json doc{{"version", 1},
                 {"source", "Message/Msg_USen.product.ssarc ActorType/*.msbt <ItemName>_Name (USen)"
                            "; Actor/ActorInfo.product.sbyml (power, stack = tag CanStack, shots)"},
                 {"names", object_of(dn.names)},
                 {"dishNames", std::move(adjectives)},
                 {"elixirs", std::move(elixirs)},
                 {"desc", object_of(desc)},
                 {"effectDesc", std::move(effect)},
                 {"elixirDesc", std::move(elixir_desc)},
                 {"power", object_of(power)},
                 {"stack", object_of(stack)},
                 {"shots", object_of(shots)}};
        if (!WritePyJson(ctx.Out() / "items.json", doc, JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write items.json");
        }
        result = Json{{"named", dn.names.size()},
                      {"stockItems", dn.stock},
                      {"unnamed", static_cast<s64>(dn.stock) - static_cast<s64>(dn.names.size())},
                      {"powers", power.size()},
                      {"stackable", stackable}};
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
        if (!PyEqualsInt(doc.value("version", Json(nullptr)), 1) || !names.is_object() ||
            names.empty()) {
            return {"items.json: no names"};
        }
        std::vector<std::string> probs;
        for (const auto& [k, v] : names.items()) {
            bool ok = SafeName(k) && v.is_string();
            if (ok) {
                const auto& s = v.get_ref<const std::string&>();
                ok = !s.empty() && CodePoints(s) <= 200 &&
                     std::none_of(s.begin(), s.end(),
                                  [](char c) { return static_cast<u8>(c) < 32; });
            }
            if (!ok) {
                probs.push_back("items.json: bad entry " + k.substr(0, 80));
            }
        }
        const Json power = doc.value("power", Json::object());
        for (const auto& [k, v] : power.items()) {
            if (!SafeName(k) || !v.is_number_integer() || JsonInt(v) < 0 || JsonInt(v) > 9999) {
                probs.push_back("items.json: bad power " + k.substr(0, 80));
            }
        }
        const Json stack = doc.value("stack", Json::object());
        for (const auto& [k, v] : stack.items()) {
            if (!SafeName(k) || !v.is_boolean()) {
                probs.push_back("items.json: bad stack " + k.substr(0, 80));
            }
        }
        const Json shots = doc.value("shots", Json::object());
        for (const auto& [k, v] : shots.items()) {
            if (!SafeName(k) || std::none_of(std::begin(ShotIcons), std::end(ShotIcons),
                                             [&](s64 s) { return PyEqualsInt(v, s); })) {
                probs.push_back("items.json: bad shots " + k.substr(0, 80));
            }
        }
        std::error_code ec;
        const bool icons = std::filesystem::is_directory(out / "icons", ec);
        const Json elixirs = doc.value("elixirs", Json::object());
        for (const auto& [kind, e] : elixirs.items()) {
            bool ok = e.is_object() && e.value("name", Json(nullptr)).is_string();
            if (ok) {
                const Json icon = e.value("icon", Json(nullptr));
                const std::string s = icon.is_string() ? icon.get<std::string>() : std::string{};
                ok = s.size() > 10 && s.starts_with("icons/") && s.ends_with(".png") &&
                     SafeChars(std::string_view{s}.substr(6, s.size() - 10));
                if (ok && icons) {
                    ok = std::filesystem::is_regular_file(out / "icons" / s.substr(6), ec);
                }
            }
            if (!ok) {
                probs.push_back("items.json: elixir " + kind + " has no name or icon");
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

std::vector<std::string> StockItems(GameFiles& files) {
    std::vector<std::string> out;
    for (const auto& n : files.Raw().List(StockDir)) {
        if (n.ends_with(IconExt)) {
            out.push_back(n.substr(0, n.size() - IconExt.size()));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> StockFiles(GameFiles& files) {
    std::vector<std::string> out;
    for (const auto& n : StockItems(files)) {
        out.push_back(std::string{StockDir} + "/" + n + std::string{IconExt});
    }
    return out;
}

std::string WithoutDye(std::string_view name) {
    // re.sub(r"\.\d+$", "", name)
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos || dot + 1 == name.size()) {
        return std::string{name};
    }
    const auto digits = name.substr(dot + 1);
    if (!std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return std::string{name};
    }
    return std::string{name.substr(0, dot)};
}

DisplayNames ReadDisplayNames(GameFiles& files, const Sarc& msgs) {
    DisplayNames out;
    const auto stock = FoldedStock(files);
    out.stock = stock.size();
    const auto list = ActorTypeFiles(msgs);
    out.files = list.size();
    for (const auto& f : list) {
        for (const auto& [label, text] : Msbt::Parse(msgs.Get(f))) {
            if (!label.ends_with("_Name")) {
                continue;
            }
            auto actor = label.substr(0, label.size() - 5);
            if (!stock.contains(actor) || out.names.contains(actor)) {
                continue;
            }
            auto shown = PyStrip(text);
            if (!shown.empty()) {
                out.names.emplace(std::move(actor), std::move(shown));
            }
        }
    }
    return out;
}

void SortByDisplay(std::vector<std::string>& names, const NameMap& display) {
    std::vector<std::pair<std::string, std::string>> keyed;
    keyed.reserve(names.size());
    for (auto& n : names) {
        keyed.emplace_back(PyLower(display.at(n)), std::move(n));
    }
    std::stable_sort(keyed.begin(), keyed.end());
    for (std::size_t i = 0; i < names.size(); ++i) {
        names[i] = std::move(keyed[i].second);
    }
}

std::string HolderOf(GameFiles& files, std::string_view rel) {
    if (files.Exists(rel)) {
        return std::string{rel};
    }
    const auto pack = files.PackOf(rel);
    return pack.empty() ? std::string{rel} : pack;
}

std::unique_ptr<Part> MakeItemsPart(const Json& options) {
    return std::make_unique<ItemsPart>();
}

} // namespace CompanionAssets::Botw
