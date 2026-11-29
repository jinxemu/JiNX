// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The courses part: courses.json, courses/<course>/map.png and courses/<course>/camera.json.
//
// map.png is the game's map picture 4 times larger with crisp edges (upscale.cpp), camera.json in its pixels.
//
// Each course folder of the game (Course/<folder>/) has the map picture the game draws
// (course_maptexture.bntx: one BC3 texture, transparent outside the course) and the camera it
// draws it with (course_mapcamera.bin, see mk8dx.h). Display names are the numbered labels of
// Common.msbt in UI/<region><lang>/message.sarc.
//
// The game's course list and its cup table are not data files: the list is a string and the cups
// are built in code, so the order below (cup by cup, the battle arenas last) and the label of each
// course's name are this table's. A course is built only when its folder has the picture (the
// folders are probed by name: a RomFS source lists files, not folders), and the cup names come
// from the cups' labels. The 12 Booster cups run in the game's course id order and take their
// names from consecutive labels; the 12 base cups' member courses were matched by name.

#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <system_error>

#include "companion_assets/bntx.h"
#include "companion_assets/mk8dx/mk8dx.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/workers.h"

namespace CompanionAssets::Mk8dx {

namespace {

constexpr std::string_view CourseDir = "Course";
constexpr std::string_view MapFile = "course_maptexture.bntx";
constexpr std::string_view CameraFile = "course_mapcamera.bin";
constexpr std::string_view BattleCup = "battle";
// map.png is the game's picture this many times larger (crisp edges, see CrispUpscale); camera.json
// is in the pixels of map.png.
constexpr int MapScale = 4;

struct CourseRow {
    std::string_view folder;
    int label; // the course's name in Common.msbt
    std::string_view cup;
};

// In the order of the cups; inside a cup, the order of its four courses.
constexpr CourseRow Courses[] = {
    {"Gu_FirstCircuit", 1401, "mushroom"},
    {"Gu_WaterPark", 1402, "mushroom"},
    {"Gu_Cake", 1403, "mushroom"},
    {"Gu_DossunIseki", 1404, "mushroom"},
    {"Gu_MarioCircuit", 1406, "flower"},
    {"Gu_City", 1405, "flower"},
    {"Gu_HorrorHouse", 1408, "flower"},
    {"Gu_Expert", 1411, "flower"},
    {"Gu_Airport", 1409, "star"},
    {"Gu_Ocean", 1410, "star"},
    {"Gu_Techno", 1407, "star"},
    {"Gu_SnowMountain", 1412, "star"},
    {"Gu_Cloud", 1414, "special"},
    {"Gu_Desert", 1413, "special"},
    {"Gu_BowserCastle", 1415, "special"},
    {"Gu_RainbowRoad", 1416, "special"},
    {"Gwii_MooMooMeadows", 1441, "shell"},
    {"Gagb_MarioCircuit", 1442, "shell"},
    {"Gds_PukupukuBeach", 1443, "shell"},
    {"G64_KinopioHighway", 1445, "shell"},
    {"Ggc_DryDryDesert", 1447, "banana"},
    {"Gsfc_DonutsPlain3", 1446, "banana"},
    {"G64_PeachCircuit", 1451, "banana"},
    {"G3ds_DKJungle", 1448, "banana"},
    {"Gds_WarioStadium", 1454, "leaf"},
    {"Ggc_SherbetLand", 1449, "leaf"},
    {"G3ds_MusicPark", 1452, "leaf"},
    {"G64_YoshiValley", 1453, "leaf"},
    {"Gds_TickTockClock", 1450, "thunder"},
    {"G3ds_PackunSlider", 1444, "thunder"},
    {"Gwii_GrumbleVolcano", 1455, "thunder"},
    {"G64_RainbowRoad", 1456, "thunder"},
    {"Dgc_YoshiCircuit", 1485, "egg"},
    {"Du_ExciteBike", 1482, "egg"},
    {"Du_DragonRoad", 1483, "egg"},
    {"Du_MuteCity", 1484, "egg"},
    {"Dwii_WariosMine", 1481, "triforce"},
    {"Dsfc_RainbowRoad", 1486, "triforce"},
    {"Du_IcePark", 1487, "triforce"},
    {"Du_Hyrule", 1488, "triforce"},
    {"Dgc_BabyPark", 1490, "crossing"},
    {"Dagb_CheeseLand", 1489, "crossing"},
    {"Du_Woods", 1491, "crossing"},
    {"Du_Animal_Spring", 1492, "crossing"},
    {"Du_Animal_Summer", 1492, "crossing"},
    {"Du_Animal_Autumn", 1492, "crossing"},
    {"Du_Animal_Winter", 1492, "crossing"},
    {"D3ds_NeoBowserCity", 1493, "bell"},
    {"Dagb_RibbonRoad", 1494, "bell"},
    {"Du_Metro", 1495, "bell"},
    {"Du_BigBlue", 1496, "bell"},
    {"Cnsw_11", 11801, "booster00"},
    {"Cnsw_12", 11802, "booster00"},
    {"Cnsw_13", 11803, "booster00"},
    {"Cnsw_14", 11804, "booster00"},
    {"Cnsw_15", 11805, "booster01"},
    {"Cnsw_16", 11806, "booster01"},
    {"Cnsw_17", 11807, "booster01"},
    {"Cnsw_18", 11808, "booster01"},
    {"Cnsw_21", 11809, "booster02"},
    {"Cnsw_22", 11810, "booster02"},
    {"Cnsw_23", 11811, "booster02"},
    {"Cnsw_24", 11812, "booster02"},
    {"Cnsw_25", 11813, "booster03"},
    {"Cnsw_26", 11814, "booster03"},
    {"Cnsw_27", 11815, "booster03"},
    {"Cnsw_28", 11816, "booster03"},
    {"Cnsw_31", 11817, "booster04"},
    {"Cnsw_33", 11818, "booster04"},
    {"Cnsw_34", 11819, "booster04"},
    {"Cnsw_62", 11820, "booster04"},
    {"Cnsw_35", 11821, "booster05"},
    {"Cnsw_32", 11822, "booster05"},
    {"Cnsw_37", 11823, "booster05"},
    {"Cnsw_38", 11824, "booster05"},
    {"Cnsw_41", 11825, "booster06"},
    {"Cnsw_47", 11826, "booster06"},
    {"Cnsw_42", 11827, "booster06"},
    {"Cnsw_44", 11828, "booster06"},
    {"Cnsw_55", 11829, "booster07"},
    {"Cnsw_43", 11830, "booster07"},
    {"Cnsw_36", 11831, "booster07"},
    {"Cnsw_45", 11832, "booster07"},
    {"Cnsw_65", 11833, "booster08"},
    {"Cnsw_46", 11834, "booster08"},
    {"Cnsw_63", 11835, "booster08"},
    {"Cnsw_58", 11836, "booster08"},
    {"Cnsw_48", 11837, "booster09"},
    {"Cnsw_53", 11838, "booster09"},
    {"Cnsw_52", 11839, "booster09"},
    {"Cnsw_61", 11840, "booster09"},
    {"Cnsw_54", 11841, "booster10"},
    {"Cnsw_56", 11842, "booster10"},
    {"Cnsw_66", 11843, "booster10"},
    {"Cnsw_64", 11844, "booster10"},
    {"Cnsw_51", 11845, "booster11"},
    {"Cnsw_67", 11846, "booster11"},
    {"Cnsw_57", 11847, "booster11"},
    {"Cnsw_68", 11848, "booster11"},
    {"B3ds_WuhuTown", 11401, "battle"},
    {"Bgc_LuigiMansion", 11402, "battle"},
    {"Bsfc_Battle1", 11403, "battle"},
    {"Bu_DekaLine", 11404, "battle"},
    {"Bu_Moon", 11405, "battle"},
    {"Bu_BattleStadium", 11406, "battle"},
    {"Bu_Dojo", 11407, "battle"},
    {"Bu_Sweets", 11408, "battle"},
};

// The four seasons of one course share a name label and a picture; the folder says which.
constexpr std::pair<std::string_view, std::string_view> Seasons[] = {
    {"Du_Animal_Summer", "summer"}, {"Du_Animal_Autumn", "autumn"}, {"Du_Animal_Winter", "winter"}};

// On this course the game scales the world height by this factor when it places map icons on the
// picture (it has several floors), so toMap takes the same factor on its y coefficients. Every
// other course uses the height as it is.
constexpr std::pair<std::string_view, double> HeightScales[] = {{"Bgc_LuigiMansion", 6.2}};

double HeightScale(std::string_view folder) {
    for (const auto& [name, scale] : HeightScales) {
        if (name == folder) {
            return scale;
        }
    }
    return 1.0;
}

std::string CoursePath(std::string_view folder, std::string_view file) {
    return std::string{CourseDir} + "/" + std::string{folder} + "/" + std::string{file};
}

struct Entry {
    std::string folder;
    std::string key;
    std::string name;
    std::string cup;
    std::string cup_name;
    int order = 0;
    bool battle = false;
    bool has_map = false;
    int w = 0, h = 0;
    Json camera;
    std::string note; // why there is no map
};

class CoursesPart final : public Part {
public:
    std::string_view Name() const override {
        return "courses";
    }

    std::vector<std::string> Required() const override {
        return {std::string{CourseDir}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out;
        for (const auto& row : Courses) {
            for (const auto file : {MapFile, CameraFile}) {
                const auto path = CoursePath(row.folder, file);
                if (files.Exists(path)) {
                    out.push_back(path);
                }
            }
        }
        for (auto& text : TextFiles(files)) {
            out.push_back(std::move(text));
        }
        return out;
    }

    Json Options() const override {
        return Json{{"scale", MapScale}};
    }

    void Build(Context& ctx, Stage stage) override {
        if (stage != Stage::Meta) {
            return;
        }
        auto& files = ctx.Files();
        const Texts texts = LoadTexts(files);
        const std::string& language = texts.language;
        if (language.empty()) {
            ctx.Log("courses: no course names (no UI/<region><lang>/message.sarc with Common.msbt)");
        }
        const auto text = [&](int label) { return texts.Get(label); };

        std::vector<Entry> entries;
        for (const auto& row : Courses) {
            if (!files.Exists(CoursePath(row.folder, MapFile)) &&
                !files.Exists(CoursePath(row.folder, CameraFile))) {
                continue; // not in this game's files
            }
            Entry e;
            e.folder = std::string{row.folder};
            e.key = CourseKey(row.folder);
            e.order = static_cast<int>(entries.size());
            e.battle = row.cup == BattleCup;
            e.cup = std::string{row.cup};
            e.name = text(row.label);
            for (const auto& [folder, season] : Seasons) {
                if (row.folder == folder && !e.name.empty()) {
                    e.name += " (" + std::string{season} + ")";
                }
            }
            const int cup_label = CupLabel(row.cup);
            e.cup_name = cup_label != 0 ? text(cup_label) : std::string{};
            entries.push_back(std::move(e));
        }
        if (entries.empty()) {
            throw MissingFile("Course/<folder>/course_maptexture.bntx");
        }

        std::atomic<int> done{0};
        const int n = static_cast<int>(entries.size());
        ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), n, [&](int i) {
            ctx.CheckCancel();
            Load(files, entries[static_cast<std::size_t>(i)], ctx.Out() / "courses", ctx.PngLevel());
            ctx.Progress("courses", static_cast<u64>(++done), static_cast<u64>(n));
        });

        const auto root = ctx.Out() / "courses";
        std::error_code ec;
        std::set<std::string> kept;
        Json courses = Json::object();
        result = Json{{"courses", n}, {"language", language}};
        Json no_map = Json::array();
        Json unnamed = Json::array();
        int maps = 0;
        for (auto& e : entries) {
            kept.insert(e.key);
            const auto dir = root / e.key;
            Json c = Json::object();
            c["name"] = e.name.empty() ? e.folder : e.name;
            c["cup"] = e.cup;
            c["cupName"] = e.cup_name;
            c["order"] = e.order;
            if (e.battle) {
                c["battle"] = true;
            }
            if (e.name.empty()) {
                unnamed.push_back(e.key);
            }
            if (e.has_map) {
                if (!WritePyJson(dir / "camera.json", e.camera, JsonStyle::Indent0, false)) {
                    throw std::runtime_error("cannot write " + (dir / "camera.json").string());
                }
                c["map"] = "courses/" + e.key + "/map.png";
                c["camera"] = "courses/" + e.key + "/camera.json";
                ++maps;
            } else {
                std::filesystem::remove_all(dir, ec);
                no_map.push_back(e.key);
                ctx.Log("courses: " + e.key + ": no map (" + e.note + ")");
            }
            courses[e.key] = std::move(c);
        }
        // Folders of courses this build does not have (an older build, another version)
        for (std::filesystem::directory_iterator it{root, ec}, end; !ec && it != end;
             it.increment(ec)) {
            if (!kept.contains(it->path().filename().string())) {
                std::error_code ec2;
                std::filesystem::remove_all(it->path(), ec2);
            }
        }
        const Json doc{{"v", 1}, {"courses", courses}};
        if (!WritePyJson(ctx.Out() / "courses.json", doc, JsonStyle::Indent0, false)) {
            throw std::runtime_error("cannot write courses.json");
        }
        result["maps"] = maps;
        result["noMap"] = no_map;
        result["unnamed"] = unnamed;
        ctx.Log("courses: " + std::to_string(n) + " courses, " + std::to_string(maps) + " maps");
        ctx.Progress("courses", static_cast<u64>(n), static_cast<u64>(n), true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        const Json doc = ReadJsonFile(out / "courses.json");
        if (!doc.is_object()) {
            return {"courses.json: missing or not JSON"};
        }
        const Json list = doc.value("courses", Json(nullptr));
        if (doc.value("v", Json(nullptr)) != 1 || !list.is_object() || list.empty()) {
            return {"courses.json: no courses"};
        }
        std::vector<std::string> probs;
        for (const auto& [key, c] : list.items()) {
            if (!c.is_object() || !c.contains("map")) {
                continue;
            }
            const Json cam = ReadJsonFile(out / "courses" / key / "camera.json");
            const auto png = ReadHostFile(out / "courses" / key / "map.png");
            const auto size = png ? PngSize(*png) : std::nullopt;
            if (!size) {
                probs.push_back("courses/" + key + "/map.png: missing or not a PNG");
            } else if (!cam.is_object() || cam.value("width", Json(nullptr)) != size->first ||
                       cam.value("height", Json(nullptr)) != size->second ||
                       !cam.value("toMap", Json(nullptr)).is_array() ||
                       !cam.value("fit", Json(nullptr)).is_array()) {
                probs.push_back("courses/" + key + "/camera.json: missing or not the map's size");
            }
        }
        return probs;
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "courses") + FileBytes(out / "courses.json");
    }

private:
    // The picture and the camera of one course; on a problem has_map stays false and note says why.
    // map.png is written here, so the large pictures are not all held until the end.
    static void Load(GameFiles& files, Entry& e, const std::filesystem::path& root, int png_level) {
        Image large;
        try {
            const auto camera = ParseMapCamera(files.Read(CoursePath(e.folder, CameraFile)));
            auto file = std::make_shared<const std::vector<u8>>(files.Read(CoursePath(e.folder, MapFile)));
            const auto textures = Bntx::Parse(file);
            if (textures.empty()) {
                throw FormatError("no texture in the BNTX");
            }
            const Image picture = Bntx::Decode(Bntx::RawMip(textures.front()));
            const auto fit = FitOf(picture);
            if (!fit) {
                throw FormatError("the picture is blank");
            }
            e.w = picture.w * MapScale;
            e.h = picture.h * MapScale;
            const auto m = ProjectToMap(camera, e.w, e.h, HeightScale(e.folder));
            Json to_map = Json::array();
            for (const auto& row : m) {
                to_map.push_back(Json::array({row[0], row[1], row[2], row[3]}));
            }
            e.camera = Json{{"v", 1},
                            {"width", e.w},
                            {"height", e.h},
                            {"toMap", to_map},
                            {"fit", Json::array({PyRound(fit->u0 * MapScale, 2), PyRound(fit->v0 * MapScale, 2),
                                                 PyRound(fit->u1 * MapScale, 2), PyRound(fit->v1 * MapScale, 2)})}};
            large = CrispUpscale(picture, MapScale);
            e.has_map = true;
        } catch (const std::exception& ex) {
            e.has_map = false;
            e.note = ex.what();
            return;
        }
        const auto path = root / e.key / "map.png";
        if (!WritePng(path, large, png_level)) {
            throw std::runtime_error("cannot write " + path.string());
        }
    }

    Json result = Json::object();
};

} // Anonymous namespace

std::string CourseKey(std::string_view folder) {
    return SafeKey(folder);
}

std::unique_ptr<Part> MakeCoursesPart(const Json& options) {
    return std::make_unique<CoursesPart>();
}

} // namespace CompanionAssets::Mk8dx
