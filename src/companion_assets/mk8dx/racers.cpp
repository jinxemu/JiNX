// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The racers part: racers.json and racers/<driver>_<variant>.png.
//
// The drivers' round face icons are the tc_MapChara_<Name>[NN] textures of the character icon
// layout (UI/cmn/common.sarc: cm_L_CharaIcon_00.szs). A driver with colors has one icon per
// color (Yoshi00 to Yoshi08). A Mii has no icon in the files (the console draws it), so it is
// listed without icons. The display names are the numbered labels of Common.msbt; which label
// belongs to which icon was matched by the face (the game keeps no table), one label per driver
// (the colors' own labels are not used: the key says the driver, not the color).

#include <algorithm>
#include <set>

#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"

namespace CompanionAssets::Mk8dx {

namespace {

constexpr std::string_view IconPack = "UI/cmn/common.sarc";
constexpr std::string_view IconLayout = "cm_L_CharaIcon_00.szs";
constexpr std::string_view MiiKey = "mii";
constexpr int MiiLabel = 1020;

struct DriverRow {
    std::string_view stem; // the icon name after tc_MapChara_, without the color digits
    int label;             // the driver's name in Common.msbt
};

// In the game's driver order (the order of the labels).
constexpr DriverRow Drivers[] = {
    {"Mario", 1001},     {"Luigi", 1002},      {"Peach", 1003},    {"Yoshi", 1004},
    {"Koopa", 1005},     {"DK", 1006},         {"Kinopio", 1007},  {"Nokonoko", 1008},
    {"BbMario", 1009},   {"BbLuigi", 1010},    {"BbPeach", 1011},  {"BbDaisy", 1012},
    {"Daisy", 1013},     {"Wario", 1014},      {"Waluigi", 1015},  {"Rosetta", 1016},
    {"Heyho", 1017},     {"Jugemu", 1018},     {"MetalMario", 1019}, {"", MiiLabel},
    {"Kinopico", 1021},  {"PGoldPeach", 1022}, {"Larry", 1023},    {"Morton", 1024},
    {"Wendy", 1025},     {"Iggy", 1026},       {"Roy", 1027},      {"Lemmy", 1028},
    {"Ludwig", 1029},    {"BbRosetta", 1030},  {"TanukiMario", 1031}, {"CatPeach", 1032},
    {"HoneKoopa", 1033}, {"Link", 1034},       {"LinkBotw", 1034}, {"AnimalBoyA", 1035},
    {"Shizue", 1036},    {"AnimalGirlA", 1053}, {"GoldMario", 1054}, {"Karon", 1055},
    {"KoopaJr", 1056},   {"KingTeresa", 1057}, {"SplatoonGirl", 1058}, {"SplatoonBoy", 1059},
    {"Catherine", 1060}, {"Kameck", 1069},     {"Hanachan", 1070}, {"BossPakkun", 1071},
    {"DiddyKong", 1072}, {"FK", 1073},         {"Pauline", 1074},  {"Kinopeach", 1075},
};

struct Driver {
    std::string key;
    std::string stem; // as the game spells it
    int label = 0;
    std::map<int, Image> icons; // variant -> picture
};

class RacersPart final : public Part {
public:
    std::string_view Name() const override {
        return "racers";
    }

    std::vector<std::string> Required() const override {
        return {std::string{IconPack}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out{std::string{IconPack}};
        for (auto& text : TextFiles(files)) {
            out.push_back(std::move(text));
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
        const Texts texts = LoadTexts(files);
        if (texts.language.empty()) {
            ctx.Log("racers: no driver names (no UI/<region><lang>/message.sarc with Common.msbt)");
        }
        const auto textures = LayoutTextures(files, IconPack, IconLayout);

        std::map<std::string, Driver> found;
        for (const auto& [name, texture] : textures) {
            const auto icon = DriverIconOf(name);
            if (!icon) {
                continue;
            }
            ctx.CheckCancel();
            auto& d = found[icon->key];
            if (d.key.empty()) {
                d.key = icon->key;
                const auto base = TextureBase(name).substr(std::string_view{"tc_MapChara_"}.size());
                d.stem = std::string{base.substr(0, base.find_last_not_of("0123456789") + 1)};
            }
            d.icons.emplace(icon->variant, TexturePicture(texture));
        }
        if (found.empty()) {
            throw MissingFile("tc_MapChara_* in " + std::string{IconLayout});
        }

        // The game's order for the drivers the table knows, then the rest by key
        std::vector<Driver> drivers;
        std::set<std::string> listed;
        for (const auto& row : Drivers) {
            const bool mii = row.stem.empty();
            const auto key = mii ? std::string{MiiKey} : SafeKey(row.stem);
            Driver d;
            const auto it = found.find(key);
            if (it != found.end()) {
                d = it->second;
            } else if (mii) {
                d.key = key;
                d.stem = "Mii";
            } else {
                continue;
            }
            d.label = row.label;
            listed.insert(key);
            drivers.push_back(std::move(d));
        }
        Json unnamed = Json::array();
        for (auto& [key, d] : found) {
            if (!listed.contains(key)) {
                drivers.push_back(std::move(d));
            }
        }

        const auto root = ctx.Out() / "racers";
        std::set<std::string> kept{"racers.json"};
        Json out = Json::object();
        std::size_t icons = 0;
        for (const auto& d : drivers) {
            const auto name = d.label != 0 ? texts.Get(d.label) : std::string{};
            if (name.empty()) {
                unnamed.push_back(d.key);
            }
            Json entry{{"name", name.empty() ? d.stem : name}, {"icons", Json::object()}};
            for (const auto& [variant, picture] : d.icons) {
                const auto file = d.key + "_" + std::to_string(variant) + ".png";
                WriteImage(root / file, picture, ctx.PngLevel());
                kept.insert(file);
                entry["icons"][std::to_string(variant)] = "racers/" + file;
                ++icons;
            }
            out[d.key] = std::move(entry);
        }
        RemoveStale(root, kept);
        if (!WritePyJson(ctx.Out() / "racers.json", Json{{"v", 1}, {"drivers", out}},
                         JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write racers.json");
        }
        result = Json{{"drivers", drivers.size()}, {"icons", icons}, {"unnamed", unnamed},
                      {"language", texts.language}};
        ctx.Log("racers: " + std::to_string(drivers.size()) + " drivers, " + std::to_string(icons) +
                " icons");
        ctx.Progress("racers", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        const Json doc = ReadJsonFile(out / "racers.json");
        const Json list = doc.is_object() ? doc.value("drivers", Json(nullptr)) : Json(nullptr);
        if (!doc.is_object() || doc.value("v", Json(nullptr)) != 1 || !list.is_object() ||
            list.empty()) {
            return {"racers.json: missing or no drivers"};
        }
        std::vector<std::string> probs;
        for (const auto& [key, d] : list.items()) {
            const Json icons = d.is_object() ? d.value("icons", Json(nullptr)) : Json(nullptr);
            if (!icons.is_object()) {
                probs.push_back("racers.json: " + key + ": no icons");
                continue;
            }
            for (const auto& [variant, file] : icons.items()) {
                if (!file.is_string() || !IsPng(out / file.get<std::string>())) {
                    probs.push_back("racers/" + key + "_" + variant + ".png: missing or not a PNG");
                }
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "racers") + FileBytes(out / "racers.json");
    }

private:
    Json result = Json::object();
};

} // Anonymous namespace

std::unique_ptr<Part> MakeRacersPart(const Json& options) {
    return std::make_unique<RacersPart>();
}

} // namespace CompanionAssets::Mk8dx
