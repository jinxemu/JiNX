// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's UI look for totk/1 (totk/theme.py): UI/LayoutArchive/Common.Product.*.blarc holds the
// UI layouts (BFLYT), their animations (BFLAN) and every UI texture (timg/__Combined.bntx, ASTC),
// the same kind of archive as BotW's Layout/Common.sblarc, so the shared helpers (theme_kit.h:
// tinting, 9-slice windows, icon layers, markers) draw TotK's own layout and material names.
// Nothing here is a guessed color: each is a material color of a named pane in a named layout
// (or a frame of one of its animations).
//
// Fonts are the game's OpenType fonts (UI text: Rodin, regular and bold; the decorative glyph
// font), decoded from the .bfotf files of Font/Font.Nin_NX_NVN.bfarc.
//
// A failing piece is recorded in theme.json "problems" with the Python's message, as theme.py
// does, and the rest is still built.

#include <algorithm>
#include <functional>
#include <optional>
#include <set>
#include <system_error>

#include "companion_assets/fonts.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/theme_kit.h"
#include "companion_assets/totk/layout.h"
#include "companion_assets/totk/totk.h"
#include "companion_assets/workers.h"

namespace CompanionAssets::Totk {

namespace {

using namespace ThemeKit;

constexpr const char* Common = "UI/LayoutArchive/Common.Product.140.Nin_NX_NVN.blarc";
constexpr const char* FontArc = "Font/Font.Nin_NX_NVN.bfarc";

constexpr const char* T = "PaIconBtn_01";
constexpr const char* C = "PaCommonBtnThin_00";
constexpr const char* M = "PaAppMapStampListBtn_00";
constexpr const char* H = "PaHeartGaugeChildGauge_00";

struct ColorSpec {
    const char* name;
    const char* layout;
    const char* material;
    int alpha; // -1: none
};

// name: (layout, material[, alpha]); theme.py names no animation for any of them
constexpr ColorSpec Colors[] = {
    {"background", "AppMenuBG_00", "P_BG_01", -1},
    {"surface", "PaMapTab_00", "P_Base_01", -1},
    {"panel", C, "W_Base_01C", -1},
    {"raised", C, "W_Base_00C", -1},
    {"pressed", C, "W_BaseLine_02C", -1},
    {"border", C, "W_BaseLine_03LT", -1},
    {"borderQuiet", C, "W_BaseLine_02LT", -1},
    {"text", T, "T_Num_00", -1},
    {"textDim", "AppMap_00", "T_Text_00", -1},
    {"accent", "PaAppMapCursor_00", "T_Name_00", -1},
    {"select", C, "W_Decide_00C", 255},
    {"lit", C, "W_Decide_00C", 255},
    {"litText", T, "P_Base_02", -1},
    {"icon", T, "P_CategoryIcon_00", -1},
    {"danger", H, "P_Pinch_00", -1},
    {"heart", H, "P_HeartNormal_00", -1},
    {"heartExtra", H, "P_HeartExtra_00", -1},
    {"stamina", "PaStaminaGauge_00", "P_GaugeMain_00", -1},
    {"good", "PaStaminaGauge_00", "P_GaugeMain_00", -1},
    {"bad", H, "P_HeartNormal_00", -1},
    {"scrim", C, "W_Base_01C", -1},
    // extras
    {"equipped", T, "P_Equip_00", -1},
    {"newMark", C, "T_New_00", -1},
    {"mapPointOff", "PaMapIconDungeon_00", "P_Icon_00", -1},
    {"mapPointOpen", "PaMapIconDungeon_00", "P_Icon_01", -1},
    {"mapTown", "PaMapIconBuilding_00", "P_Icon_00", -1},
    {"mapPlayer", "PaMapIconPlayer_00", "P_Icon_01", -1},
    {"mapStamp", M, "P_Stamp_00", -1},
    {"mapName", "PaMapIconBuilding_00", "P_Icon_00", -1},
};

using NameTex = std::pair<const char*, const char*>;

// category icons (inventory tabs): 72 px textures, in the pouch icon color
const std::vector<NameTex> CategoryIcons{
    {"weapons", "IconWeapon_72x72^s"},     {"bows", "IconBow_72x72^s"},
    {"shields", "IconShield_72x72^s"},     {"armor", "IconEquipment_72x72^s"},
    {"materials", "IconMaterial_72x72^s"}, {"food", "IconCuisine_72x72^s"},
    {"key", "IconTreasure_72x72^s"},       {"arrows", "IconArrow_72x72^s"},
};

// food effect icons by effect kind: the bonus icons of the pouch
const std::vector<NameTex> EffectIcons{
    {"attack_up", "BonusIcon72_AttackCook_00^w"},
    {"defense_up", "BonusIcon72_ShieldCook_00^w"},
    {"cold_resist", "BonusIcon72_Cool_00^s"},
    {"heat_resist", "BonusIcon72_Hot_00^s"},
    {"shock_resist", "BonusIcon72_Elect_00^s"},
    {"fire_resist", "BonusIcon72_Fire_00^s"},
    {"speed", "BonusIcon72_GoGo_00^s"},
    {"stealth", "BonusIcon72_Noise_00^s"},
    {"stamina", "BonusIcon72_Ganbari_00^s"},
    {"extra_stamina", "BonusIcon72_GanbariEx_00^w"},
    {"extra_hearts", "BonusIcon72_Heart_00^s"},
    {"life_repair", "BonusIcon72_HeartRepair_00^w"},
    {"glow", "BonusIcon72_Luminous_00^s"},
    {"grip", "BonusIcon72_Slip_00^s"},
    {"swim_speed", "BonusIcon72_Swim_00^s"},
    {"gloom_guard", "BonusIcon72_MiasmaGuard_00^w"},
    {"attack_up_hot", "BonusIcon72_AttackHot_00^w"},
    {"attack_up_cold", "BonusIcon72_AttackCold_00^w"},
    {"attack_up_thunderstorm", "BonusIcon72_AttackThun_00^w"},
};

struct MapIcon {
    const char* type;
    const char* layout;
    std::vector<NameTex> materials; // (material, texture override or nullptr)
    const char* anim;               // the _Color animation, or nullptr
};

const std::vector<MapIcon> MapIcons{
    {"shrine",
     "PaMapIconDungeon_00",
     {{"P_Sh_00", nullptr}, {"P_Icon_01", nullptr}, {"P_Icon_00", nullptr}},
     "PaMapIconDungeon_00_Color"},
    {"tower",
     "PaMapIconTower_00",
     {{"P_Sh_00", nullptr}, {"P_IconB_00", nullptr}, {"P_IconT_00", nullptr}},
     "PaMapIconTower_00_Color"},
    {"lightroot",
     "PaMapIconDungeonCheckPoint_00",
     {{"P_Sh_00", nullptr}, {"P_Icon_00", nullptr}},
     nullptr},
    {"cave", "PaMapIconCave_00", {{"P_Stamp_00", nullptr}}, nullptr},
    {"dragon_tears",
     "PaMapIconDragonTears_00",
     {{"P_BtnSh_00", nullptr}, {"P_BtnIcon_00", nullptr}},
     nullptr},
    {"stable",
     "PaMapIconBuilding_00",
     {{"P_IconSh_00", nullptr}, {"P_Icon_00", "MapIconBuildingStableInn_58x58^w"}},
     nullptr},
    {"village", "PaMapIconBuilding_00", {{"P_IconSh_00", nullptr}, {"P_Icon_00", nullptr}}, nullptr},
    {"castle",
     "PaMapIconBuilding_00",
     {{"P_IconSh_00", nullptr}, {"P_Icon_00", "MapIconBuildingCastle_58x58^w"}},
     nullptr},
    {"landmark",
     "PaMapIconBuilding_00",
     {{"P_IconSh_00", nullptr}, {"P_Icon_00", "MapIconBuildingEtc_58x58^w"}},
     nullptr},
    {"lab", "PaMapIconLabo_00", {{"P_Sh_00", nullptr}, {"P_Icon_00", nullptr}}, nullptr},
    {"start",
     "PaMapIconStartPoint_00",
     {{"P_BtnSh_00", nullptr}, {"P_BtnIcon_00", nullptr}},
     nullptr},
    {"korok", "PaMapIconKorok_00", {{"P_Korok_00", nullptr}}, nullptr},
    {"sage", "PaMapIconSage_00", {{"P_Icon_00", nullptr}}, nullptr},
    {"warp",
     "PaMapIconWarpMarker_00",
     {{"P_Sh_00", nullptr}, {"P_Icon_01", nullptr}, {"P_Icon_00", nullptr}},
     nullptr},
};

// layer switcher icons: (shadow texture, icon texture) in PaMapTab_00 P_Icon_00's color
struct LayerIcon {
    const char* layer;
    const char* shadow;
    const char* icon;
};
const std::vector<LayerIcon> LayerIcons{
    {"sky", "MapTabIconSh_Sky^s", "MapTabIcon_Sky^s"},
    {"surface", "MapTabIconSh_Ground^s", "MapTabIcon_Ground^s"},
    {"depths", "MapTabIconSh_Cave^s", "MapTabIcon_Cave^s"},
};

// stamps (pins) in the stamp material color
const std::vector<NameTex> PinIcons{
    {"star", "MapIconStar_72x72^w"},         {"skull", "MapIconSkull_72x72^w"},
    {"leaf", "MapIconLeaf_72x72^w"},         {"gem", "MapIconOre_72x72^w"},
    {"chest", "MapIconTreasureBox_72x72^w"}, {"weapon", "MapIconWeapon_72x72^w"},
    {"heart", "MapIconHeart_72x72^w"},       {"fairy", "MapIconFairy_72x72^w"},
    {"human", "MapIconHuman_72x72^w"},       {"square", "MapIconSquare_72x72^w"},
};

// Pin colors in the enum's order = the frames 0..5 of PaAppMapPinBtn_00_Pattern
const char* const PinColors[] = {"red", "blue", "yellow", "green", "purple", "lightblue"};
// Stamps in the enum's order = the frames 0..9 of PaMapIconStamp_00_Pattern
const char* const StampNames[] = {"sword", "pot",         "human", "rhombus", "heart",
                                  "star",  "treasurebox", "skull", "leaf",    "ore"};

struct FontFile {
    const char* name;
    const char* member;
    const char* file;
};
const FontFile FontFiles[] = {
    {"body", "scft/ninP_RodinNTLG-M_DH_003_subset.bfotf", "RodinNTLG-M.otf"},
    {"title", "scft/ninP_RodinNTLG-B_DH_003_subset.bfotf", "RodinNTLG-B.otf"},
    {"glyphs", "scft/Nin-ZeldaGlyphs-v2-Deco.bfotf", "ZeldaGlyphs-v2-Deco.otf"},
};

// The pause menu's tile and description art
constexpr const char* Tile = "PaIconBtn_01";
constexpr const char* Bonus = "PaBonusIcon_00";
const std::string BonusPattern = std::string{Bonus} + "_Pattern";
// PaIconBtn_01_ParamType frames of P_NumberIcon_00: x2, x3, x5
const std::vector<std::pair<int, int>> BurstFrames{{2, 2}, {3, 3}, {5, 4}};
constexpr double Norm = 90.0 / 148.0; // the app lays tiles out for 90 px (BotW's size)

using Panes = std::vector<Layout::Pane>;

// ---------------------------------------------------------------------------------------------
// Fonts

u16 Be16(const std::vector<u8>& d, std::size_t o) {
    if (o + 2 > d.size()) {
        throw FormatError("struct.error");
    }
    return static_cast<u16>(d[o] << 8 | d[o + 1]);
}

u32 Be32(const std::vector<u8>& d, std::size_t o) {
    if (o + 4 > d.size()) {
        throw FormatError("struct.error");
    }
    return static_cast<u32>(d[o]) << 24 | static_cast<u32>(d[o + 1]) << 16 |
           static_cast<u32>(d[o + 2]) << 8 | d[o + 3];
}

void PutUtf8(std::string& out, u32 cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | cp >> 6));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | cp >> 12));
        out.push_back(static_cast<char>(0x80 | (cp >> 6 & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | cp >> 18));
        out.push_back(static_cast<char>(0x80 | (cp >> 12 & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp >> 6 & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// d[a:b].decode("utf-16-be", "replace")
std::string Utf16BeReplace(const std::vector<u8>& d, std::size_t a, std::size_t b) {
    b = std::min(b, d.size());
    a = std::min(a, b);
    std::string out;
    std::size_t i = a;
    while (i + 1 < b) {
        const u32 u = static_cast<u32>(d[i] << 8 | d[i + 1]);
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i + 3 < b) {
                const u32 l = static_cast<u32>(d[i + 2] << 8 | d[i + 3]);
                if (l >= 0xDC00 && l <= 0xDFFF) {
                    PutUtf8(out, 0x10000 + ((u - 0xD800) << 10) + (l - 0xDC00));
                    i += 4;
                    continue;
                }
                PutUtf8(out, 0xFFFD);
                i += 2;
                continue;
            }
            // a high surrogate cut off by the end: one replacement for the rest
            PutUtf8(out, 0xFFFD);
            return out;
        }
        PutUtf8(out, (u >= 0xDC00 && u <= 0xDFFF) ? 0xFFFD : u);
        i += 2;
    }
    if (i < b) {
        PutUtf8(out, 0xFFFD); // an odd last byte
    }
    return out;
}

/// The family name (name id 1, or 16) of an OpenType font, or nullopt (theme.font_family).
std::optional<std::string> FontFamily(const std::vector<u8>& otf) {
    try {
        const std::size_t n = Be16(otf, 4);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t rec = 12 + 16 * i;
            const u32 tag = Be32(otf, rec);
            const std::size_t off = Be32(otf, rec + 8);
            Be32(otf, rec + 12);
            if (tag != 0x6E616D65) { // "name"
                continue;
            }
            const std::size_t count = Be16(otf, off + 2), soff = Be16(otf, off + 4);
            std::optional<std::string> best;
            for (std::size_t k = 0; k < count; ++k) {
                const std::size_t r = off + 6 + 12 * k;
                const u16 pid = Be16(otf, r), nid = Be16(otf, r + 6), ln = Be16(otf, r + 8),
                          so = Be16(otf, r + 10);
                if ((nid == 1 || nid == 16) && (pid == 0 || pid == 3)) {
                    const std::size_t s0 = off + soff + so;
                    std::string s = Utf16BeReplace(otf, s0, s0 + ln);
                    if (!best || nid == 1) {
                        best = std::move(s);
                    }
                }
            }
            return best;
        }
    } catch (const FormatError&) {
        return std::nullopt;
    }
    return std::nullopt;
}

// theme.build_fonts
Json BuildFonts(GameFiles& files, const std::filesystem::path& theme_dir,
                std::vector<std::string>& written) {
    const auto fdir = theme_dir / "fonts";
    std::error_code ec;
    std::filesystem::create_directories(fdir, ec);
    const Sarc arc{files.Read(FontArc)};
    Json out = Json::object();
    for (const auto& f : FontFiles) {
        if (!arc.Contains(f.member)) {
            throw PyError(Quote(f.member));
        }
        const auto otf = Fonts::DecodeObfuscated(arc.Get(f.member));
        if (!WriteFileAtomic(fdir / f.file, otf)) {
            throw std::runtime_error(std::string{"cannot write fonts/"} + f.file);
        }
        written.push_back(std::string{"fonts/"} + f.file);
        const auto family = FontFamily(otf);
        std::string stem = f.file;
        stem = stem.substr(0, stem.rfind('.'));
        out[f.name] = Json{{"file", std::string{"fonts/"} + f.file},
                           {"family", family && !family->empty() ? *family : stem},
                           {"source", std::string{FontArc} + " " + f.member + " (decoded)"}};
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// The tile and description art, and where the game puts it (theme.info_art)

class InfoArt {
public:
    InfoArt(ThemeBuilder& b_, ThemeSource& src_, std::vector<std::string>& problems_)
        : b{b_}, src{src_}, problems{problems_} {}

    void Run() {
        // effect_frames: {texture: the first frame of PaBonusIcon_00_Pattern that shows it}
        const auto patterns = Bflan::TexturePattern(src.Member("anim/" + BonusPattern + ".bflan"));
        const auto pi = patterns.find("P_Icon_00");
        if (pi == patterns.end()) {
            throw PyError("'P_Icon_00'");
        }
        auto pat = pi->second;
        std::sort(pat.begin(), pat.end());
        std::map<std::string, int, std::less<>> frames;
        for (const auto& [f, tex] : pat) {
            frames.try_emplace(tex, static_cast<int>(f));
        }
        for (const auto& [kind, tex] : EffectIcons) {
            const auto it = frames.find(tex);
            if (it == frames.end()) {
                problems.push_back(std::string{"tileFx_"} + kind + ": " + tex +
                                   " is in no frame of " + BonusPattern);
                continue;
            }
            const int f = it->second;
            const auto m = src.Material(Bonus, "P_Icon_00", BonusPattern, f);
            const std::string why = std::string{Bonus} + " P_Icon_00 at " + BonusPattern +
                                    " frame " + Int(f) + " (" + tex + ")";
            b.Icon(std::string{"tileFx_"} + kind, Tint(src.Texture(tex), m.black, m.white), why);
            Json entry = b.images[std::string{"tileFx_"} + kind];
            b.images[std::string{"descFx_"} + kind] = std::move(entry);
            b.sources[std::string{"descFx_"} + kind] =
                why + ", the same part in PaBonusStatus_00 Pa_SpIcon_00..02 (one per level)";
        }
        // the mark of a food that restores hearts: P_HeartMark_00's picture in the description's
        // red (as BotW's)
        const std::string H4 = "PaPauseInfoParam_04";
        auto m = src.Material(H4, "P_Icon_00");
        const auto heart_mat = src.Material(Tile, "P_HeartMark_00");
        if (heart_mat.textures.empty()) {
            throw PyError("list index out of range");
        }
        const std::string htex = heart_mat.textures[0];
        b.Icon("tileHeart", Tint(src.Texture(htex), m.black, m.white),
               std::string{Tile} + " P_HeartMark_00's picture (" + htex + ") in " + H4 +
                   " P_Icon_00's red");
        // description row: hearts, yellow hearts, the armor star, the time
        const Image full = Tint(src.Texture("Nt_HeartNew_00^f"), m.black, m.white);
        b.Icon("descHeart", full, H4 + " P_Icon_00 (Nt_HeartNew_00)");
        const Image t = Trimmed(full);
        for (int k = 1; k <= 4; ++k) {
            b.Icon("descHeartQuarter" + Int(k), Quadrant(t, k),
                   H4 + " P_Icon_00, quarter " + Int(k) + " of 4, clockwise from the top right");
        }
        m = src.Material(H4, "P_IconInv_00");
        b.Icon("descHeartNone", Tint(src.Texture("Nt_HeartNew_00^f"), m.black, m.white),
               H4 + " P_IconInv_00 (the heart of an item that restores none)");
        m = src.Material("PaPauseInfoParamCook_00", "P_ExHeart_00");
        b.Icon("descHeartExtra", Tint(src.Texture("Nt_HeartNew_00^f"), m.black, m.white),
               "PaPauseInfoParamCook_00 P_ExHeart_00 (the yellow heart of an extra-hearts dish)");
        m = src.Material("PaPauseStar_00", "P_Star_00");
        b.Icon("descStar", Tint(src.Texture("Nt_StarIcon_00^d"), m.black, m.white),
               "PaPauseStar_00 P_Star_00 (Nt_StarIcon_00): one per armor upgrade level");
        // TotK's description draws the time as text only; the game's clock texture is drawn in
        // that text's color
        m = src.Material("PaBonusStatus_00", "T_Time_00");
        b.Icon("descTimer", Tint(src.Texture("Nt_ClockIcon_00^s"), m.black, m.white),
               "Nt_ClockIcon_00 in PaBonusStatus_00 T_Time_00's color (the game draws no clock "
               "here)");

        // where things are: the tile (148 px, y up from its center), scaled to the app's 90 px
        const auto tree = Tree(Tile);
        const auto base = Layout::Find(tree, "P_Base_00");
        tw = base.w;
        th = base.h;
        const auto cap = Tree("PaPauseIconCapture_00");
        const auto pic = Layout::Find(cap, "P_IconEdge_00");
        const auto sp = Layout::Find(tree, "Pa_SpIcon_00");
        const auto bonus = Layout::Find(Tree(Bonus), "P_Icon_00");
        const auto heart = Layout::Find(tree, "P_HeartMark_00");
        const auto kak = Layout::Find(tree, "T_Kakeru_00");
        const auto num = Layout::Find(tree, "T_ItemNum_00");
        const auto pill = Layout::Find(tree, "W_ParamBase_00");
        const auto tnum = Layout::Find(tree, "T_Num_01");
        const auto burst = Layout::Find(tree, "P_NumberIcon_00");
        Json power = PowerPart(pill, tnum, burst);
        b.layouts = Json{
            {"tileLayout",
             Json{{"size", Json::array({PyRoundInt(tw * Norm), PyRoundInt(th * Norm)})},
                  {"gameSize", Json::array({tw, th})},
                  {"unit", "px of a 90 px tile: the game's 148 px tile (PaIconBtn_01), every "
                           "number scaled by 90/148 so the app's fixed-size count text and pill "
                           "art fit; y up from the tile's center; topLeft is from the tile's "
                           "top-left corner, y down"},
                  {"icon", At({0.0, 0.0, pic.size[0], pic.size[1]})},
                  {"effect", At({sp.x, sp.y, bonus.size[0], bonus.size[1]})},
                  {"heart", At({heart.x, heart.y, heart.w, heart.h})},
                  {"count", Json{{"times", At(Layout::Box(kak))},
                                 {"number", At(Layout::Box(num))},
                                 {"align", "left"},
                                 {"note", "text panes of the pane size, the text starts at "
                                          "their left edge"}}},
                  {"power", std::move(power)}}}};
        b.has_layout = true;
        const auto hp = Tree(H4);
        const auto h0 = Layout::Find(hp, "P_Icon_00");
        const auto h1 = Layout::Find(hp, "P_Icon_01");
        const auto bs = Tree("PaBonusStatus_00");
        const auto e1 = Layout::Find(bs, "N_On2_00");
        const auto e2 = Layout::Find(bs, "N_On3_00");
        const auto sp0 = Layout::Find(bs, "Pa_SpIcon_00");
        const auto cook = Tree("PaPauseInfoParamCook_00");
        const auto exh = Layout::Find(cook, "P_ExHeart_00");
        const auto star = Tree("PaPauseStar_00");
        const auto s0 = Layout::Find(star, "P_Star_00");
        const auto s1 = Layout::Find(star, "P_Star_01");
        b.layouts["descLayout"] = Json{
            {"unit", "px; one row, x to the right, y up; the offsets are between the neighbours "
                     "in the game's panes"},
            {"heart",
             Json{{"size", Json::array({R1(h0.w), R1(h0.h)})}, {"step", R1(h1.x - h0.x)}}},
            {"effect",
             Json{{"size",
                   Json::array({R1(bonus.size[0] * sp0.sx), R1(bonus.size[1] * sp0.sy)})},
                  {"step", R1(e2.x - e1.x)},
                  {"note", "one icon per effect level (1 to 3), the later ones over the earlier"}}},
            {"extraHeart", Json{{"size", Json::array({R1(exh.w), R1(exh.h)})}}},
            {"star", Json{{"size", Json::array({R1(s0.w), R1(s0.h)})},
                          {"step", R1(s1.x - s0.x)},
                          {"note", "one star per armor upgrade level (descStar)"}}},
            {"timer", Json{{"icon", Json::array({20, 20})},
                           {"textOffset", 7},
                           {"format", "m:ss"},
                           {"note", "ours: the game's description writes the time as text only "
                                    "(T_Time_00), so the gap is not from a pane"}}},
        };
    }

private:
    Panes Tree(const std::string& layout) {
        return Layout::Tree(src.Member("blyt/" + layout + ".bflyt"));
    }

    Json At(const std::array<double, 4>& box) const {
        const auto [cx, cy, w, h] = box;
        return Json{{"center", Json::array({R1(cx * Norm), R1(cy * Norm)})},
                    {"size", Json::array({R1(w * Norm), R1(h * Norm)})},
                    {"topLeft", Json::array({R1((tw / 2 + cx - w / 2) * Norm),
                                             R1((th / 2 - cy - h / 2) * Norm)})}};
    }

    // theme.power_part: the tile's power badge, a black rounded pill (W_ParamBase_00) with the
    // number in it (T_Num_01) and above its right end a bow's burst icon (P_NumberIcon_00)
    Json PowerPart(const Layout::Pane& pill, const Layout::Pane& tnum, const Layout::Pane& burst) {
        const auto& lay = src.Layout(Tile);
        const auto boxes = Bflyt::TextBoxes(src.Member(std::string{"blyt/"} + Tile + ".bflyt"));
        const auto bi = boxes.find("T_Num_01");
        if (bi == boxes.end()) {
            throw PyError("'T_Num_01'");
        }
        const auto& box = bi->second;
        const auto wh = src.Material(Tile, "W_ParamBase_00LT").white;
        const Image corner =
            Scaled(Tint(src.Texture("IconBtnParamBase_00^t"), {0, 0, 0, 0}, {wh[0], wh[1], wh[2], 255}),
                   Norm);
        const auto win = MakeWindow(corner, Rgba{wh[0], wh[1], wh[2], pill.alpha});
        b.Put("tilePowerPill", win.img,
              std::string{Tile} + " W_ParamBase_00 (black, IconBtnParamBase_00, pane alpha " +
                  Int(pill.alpha) + ")",
              win.slice);
        const auto patterns =
            Bflan::TexturePattern(src.Member(std::string{"anim/"} + Tile + "_ParamType.bflan"));
        const auto pi = patterns.find("P_NumberIcon_00");
        if (pi == patterns.end()) {
            throw PyError("'P_NumberIcon_00'");
        }
        std::map<long long, std::string> by_frame;
        for (const auto& [f, t] : pi->second) {
            by_frame[static_cast<long long>(f)] = t;
        }
        for (const auto& [shots, frame] : BurstFrames) {
            const auto m = src.Material(Tile, "P_NumberIcon_00");
            const auto it = by_frame.find(frame);
            if (it == by_frame.end()) {
                throw PyError(Int(frame));
            }
            b.Icon("tileBurst_" + Int(shots), Tint(src.Texture(it->second), m.black, m.white),
                   std::string{Tile} + " P_NumberIcon_00 at " + Tile + "_ParamType frame " +
                       Int(frame) + " (" + it->second + ")");
        }
        if (box.material < 0 || static_cast<std::size_t>(box.material) >= lay.materials.size()) {
            throw PyError("list index out of range");
        }
        const auto& mat = lay.materials[static_cast<std::size_t>(box.material)];
        Rgba color{};
        for (std::size_t i = 0; i < 4; ++i) {
            color[i] = static_cast<int>(FloorDiv(static_cast<long long>(mat.white[i]) * box.top[i], 255));
        }
        const Json fs = R1(tnum.h * Norm);
        return Json{
            {"pill", At(Layout::Box(pill))},
            {"number", At(Layout::Box(tnum))},
            {"burst", At({burst.x, burst.y, burst.w, burst.h})},
            {"fontSize", Json::array({fs, fs})},
            {"color", HexColor(color)},
            {"align", "center"},
            {"italic", box.tilt > 0},
            {"note", "the number (T_Num_01) is centered in its pane inside the pill; weapons, bows "
                     "(attack), shields (guard) and armor (defense, its upgrade level is in the "
                     "actor); a bow with a burst of 2, 3 or 5 shots also shows tileBurst_N; the "
                     "same style for a modified value (the game shows base + modifier in one "
                     "number); fontSize is the text pane's height"},
        };
    }

    ThemeBuilder& b;
    ThemeSource& src;
    std::vector<std::string>& problems;
    double tw = 0, th = 0;
};

// ---------------------------------------------------------------------------------------------

class ThemePart final : public Part {
public:
    std::string_view Name() const override {
        return "theme";
    }

    std::vector<std::string> Required() const override {
        return {std::string{ZsDicFile}};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        auto out = Stored(files, {Common, FontArc});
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
        BuildTheme(ctx);
        ctx.Progress("theme", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override {
        return CheckTheme(out);
    }

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "theme");
    }

private:
    void BuildTheme(Context& ctx);

    Json result = Json::object();
};

void ThemePart::BuildTheme(Context& ctx) {
    ThemeSource src{ctx.Files(), Common};
    const auto dir = ctx.Out() / "theme";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    ThemeBuilder b{src, dir};
    Json colors = Json::object(), csrc = Json::object();
    std::vector<std::string> problems;
    for (const auto& spec : Colors) {
        try {
            auto m = src.Material(spec.layout, spec.material);
            if (spec.alpha >= 0) {
                m.white[3] = spec.alpha;
            }
            colors[spec.name] = HexColor(m.white);
            csrc[spec.name] = std::string{spec.layout} + ":" + spec.material +
                              (spec.alpha >= 0 ? " (alpha " + Int(spec.alpha) + ")" : "");
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& e) {
            problems.push_back(std::string{"color "} + spec.name + ": " + e.what());
        }
    }
    const auto attempt = [&](const std::string& label, const std::function<void()>& fn) {
        try {
            fn();
        } catch (const Cancelled&) {
            throw;
        } catch (const std::exception& e) {
            problems.push_back(label + ": " + e.what());
        }
        ctx.CheckCancel();
    };
    const auto win = [&](const char* name, const std::vector<WinPart>& parts, const char* why) {
        attempt(name, [&] { b.Win(name, parts, why); });
    };

    // frames: the common button and the map stamp button have the same pane names as in BotW
    win("button",
        {{C, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1},
         {C, "W_BaseLine_02LT", nullptr, nullptr, 0, -1}},
        "PaCommonBtnThin_00 W_Base_01 + W_BaseLine_02");
    win("buttonPressed",
        {{C, "W_Base_00LT", "W_Base_00C", nullptr, 0, -1},
         {C, "W_BaseLine_02LT", nullptr, nullptr, 0, -1}},
        "PaCommonBtnThin_00 W_Base_00 + W_BaseLine_02");
    win("buttonPrimary", {{C, "W_Decide_00LT", "W_Decide_00C", nullptr, 0, 255}},
        "PaCommonBtnThin_00 W_Decide_00 (shown at full alpha)");
    win("tab", {{C, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1}}, "PaCommonBtnThin_00 W_Base_01");
    win("tabActive", {{C, "W_Decide_00LT", "W_Decide_00C", nullptr, 0, 255}},
        "PaCommonBtnThin_00 W_Decide_00 (shown at full alpha)");
    win("tabPressed", {{C, "W_Base_00LT", "W_Base_00C", nullptr, 0, -1}},
        "PaCommonBtnThin_00 W_Base_00");
    win("panel", {{C, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1}},
        "PaCommonBtnThin_00 W_Base_01");
    win("mapButton",
        {{M, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1},
         {M, "W_BaseLine_03LT", nullptr, nullptr, 0, -1}},
        "PaAppMapStampListBtn_00 W_Base_01 + W_BaseLine_03");
    win("mapButtonPressed",
        {{M, "W_Base_00LT", "W_Base_00C", nullptr, 0, -1},
         {M, "W_BaseLine_00LT", nullptr, nullptr, 0, -1}},
        "PaAppMapStampListBtn_00 W_Base_00 + W_BaseLine_00");
    win("mapButtonActive", {{M, "W_Decide_00LT", "W_Decide_00C", nullptr, 0, -1}},
        "PaAppMapStampListBtn_00 W_Decide_00");
    win("dialog",
        {{M, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1},
         {M, "W_BaseLine_00LT", nullptr, nullptr, 0, -1}},
        "PaAppMapStampListBtn_00 W_Base_01 + W_BaseLine_00");

    // inventory slots: PaIconBtn_01 draws its slot as one rounded square texture (Btn01_74x74)
    attempt("slots", [&] {
        const auto rounded = [&](const std::string& name, const std::string& mat, int alpha) {
            auto m = src.Material(T, mat);
            if (alpha >= 0) {
                m.white[3] = alpha;
            }
            const Image img = Tint(src.Texture("Btn01_74x74^s"), m.black, m.white);
            // the corner radius: where the left edge becomes opaque
            int r = img.h / 4;
            for (int y = 0; y < img.h; ++y) {
                if (img.data[3 + 4 * (static_cast<std::size_t>(y) * img.w)] > 128) {
                    r = y;
                    break;
                }
            }
            b.Put(name, img, "PaIconBtn_01 " + mat + " (Btn01_74x74)", std::array<int, 4>{r, r, r, r});
        };
        rounded("slot", "P_Base_00", 200);
        rounded("slotPressed", "P_Base_01", 60);
        rounded("slotEquipped", "P_Equip_00", -1);
    });
    // The cursor: Window_01LT drawn at full alpha (the game fades the pane in)
    win("select", {{T, "Window_01LT", nullptr, nullptr, 0, 255}},
        "PaIconBtn_01 Window_01LT at full alpha (Nt_CursorS_01)");

    // icons
    for (const auto& [cat, tex] : CategoryIcons) {
        attempt(std::string{"icon_"} + cat, [&] {
            const auto m = src.Material(T, "P_CategoryIcon_00");
            b.Icon(std::string{"icon_"} + cat, Tint(src.Texture(tex), m.black, m.white),
                   std::string{"PaIconBtn_01 P_CategoryIcon_00 with "} + tex);
        });
    }
    for (const auto& [kind, tex] : EffectIcons) {
        attempt(std::string{"fx_"} + kind, [&] {
            const auto m = src.Material(T, "P_CategoryIcon_00");
            b.Icon(std::string{"fx_"} + kind, Tint(src.Texture(tex), m.black, m.white),
                   std::string{"PaIconBtn_01 P_CategoryIcon_00 with "} + tex);
        });
    }
    for (const auto& mi : MapIcons) {
        const std::string typ = mi.type;
        attempt("map_" + typ, [&] {
            struct State {
                std::string suffix, anim;
                int frame;
            };
            std::vector<State> states;
            if (mi.anim) {
                states = {{"", mi.anim, 2}, {"_off", mi.anim, 0}};
            } else {
                states = {{"", "", 0}};
            }
            std::string mats;
            for (const auto& [m, t] : mi.materials) {
                mats += (mats.empty() ? "" : "+") + std::string{m};
            }
            for (const auto& s : states) {
                std::vector<std::optional<Image>> layers;
                for (const auto& [m, t] : mi.materials) {
                    auto l = b.MatLayer(mi.layout, m, s.anim, s.frame, t ? t : "");
                    if (l.img) {
                        layers.push_back(std::move(l.img));
                    }
                }
                b.Icon("map_" + typ + s.suffix, layers,
                       std::string{mi.layout} + " " + mats +
                           (s.anim.empty() ? "" : " at " + s.anim + " frame " + Int(s.frame)));
            }
            if (!mi.anim) {
                Json entry = b.images["map_" + typ];
                const std::string why =
                    b.sources["map_" + typ].get<std::string>() + " (one look for both states)";
                b.images["map_" + typ + "_off"] = std::move(entry);
                b.sources["map_" + typ + "_off"] = why;
            }
        });
    }
    for (const auto& li : LayerIcons) {
        attempt(std::string{"layer_"} + li.layer, [&] {
            const auto m = src.Material("PaMapTab_00", "P_Icon_00");
            std::vector<std::optional<Image>> layers;
            layers.emplace_back(Tint(src.Texture(li.shadow), {0, 0, 0, 0}, {0, 0, 0, 255}));
            layers.emplace_back(Tint(src.Texture(li.icon), m.black, m.white));
            b.Icon(std::string{"layer_"} + li.layer, layers,
                   std::string{"PaMapTab_00 P_Icon_00 with "} + li.icon);
        });
    }
    attempt("pins", [&] {
        auto m = src.Material(M, "P_Icon_01");
        b.Icon("pin_pin", Tint(src.Texture("Nt_MapPinNew6F_00^s"), m.black, m.white),
               "PaAppMapStampListBtn_00 P_Icon_01 (Nt_MapPinNew6F_00)");
        m = src.Material(M, "P_Stamp_00");
        for (const auto& [name, tex] : PinIcons) {
            b.Icon(std::string{"pin_"} + name, Tint(src.Texture(tex), m.black, m.white),
                   std::string{"PaAppMapStampListBtn_00 P_Stamp_00 with "} + tex);
        }
    });

    {
        // markers(): not inside attempt() in theme.py, so a missing animation fails the part
        const std::string P = "PaAppMapPinBtn_00";
        const auto pat = Bflan::TexturePattern(src.Member("anim/" + P + "_Pattern.bflan"));
        for (int n = 0; n < static_cast<int>(std::size(PinColors)); ++n) {
            const std::string name = PinColors[n];
            attempt("pin_" + name, [&] {
                // the pin on the layer being shown: the picture and the color of frame n
                const auto pm = pat.find("P_IconMain_00");
                if (pm == pat.end()) {
                    throw PyError("'P_IconMain_00'");
                }
                const auto icon_tex = Stepped(pm->second, n);
                const auto ps = pat.find("P_IconSh_00");
                if (ps == pat.end()) {
                    throw PyError("'P_IconSh_00'");
                }
                const auto shadow_tex = Stepped(ps->second, n);
                b.Marker("pin_" + name, P, "P_IconMain_00", "P_IconSh_00", icon_tex.value_or(""),
                         shadow_tex.value_or(""), P + "_Pattern", n,
                         P + "_Pattern frame " + Int(n));
            });
        }
        const std::string S = "PaMapIconStamp_00";
        const auto spats = Bflan::TexturePattern(src.Member("anim/" + S + "_Pattern.bflan"));
        const auto sp = spats.find("P_Stamp_00");
        if (sp == spats.end()) {
            throw PyError("'P_Stamp_00'");
        }
        for (int n = 0; n < static_cast<int>(std::size(StampNames)); ++n) {
            const std::string name = StampNames[n];
            attempt("pin_stamp_" + name, [&] {
                b.Marker("pin_stamp_" + name, S, "P_Stamp_00", {},
                         Stepped(sp->second, n).value_or(""), {}, {}, 0,
                         S + "_Pattern frame " + Int(n));
            });
        }
        attempt("pin_medallion", [&] {
            if (!b.images.contains("map_warp")) {
                throw PyError("'map_warp'");
            }
            Json e = b.images["map_warp"];
            e["anchor"] = Json::array({0.5, 0.5});
            Json why = b.sources["map_warp"];
            b.images["pin_medallion"] = std::move(e);
            b.sources["pin_medallion"] = std::move(why);
        });
    }
    attempt("player", [&] {
        auto sh = b.MatLayer("PaMapIconPlayer_00", "P_IconSh_00").img;
        auto ic = b.MatLayer("PaMapIconPlayer_00", "P_Icon_01").img;
        b.Icon("player", {sh, ic}, "PaMapIconPlayer_00 P_IconSh_00 + P_Icon_01");
    });
    attempt("hearts", [&] {
        const auto layer = [&](const char* mat) {
            auto l = b.MatLayer(H, mat).img;
            if (!l) {
                NoneAttr();
            }
            return Trimmed(*l);
        };
        const Image full = layer("P_HeartNormal_00");
        b.Icon("heart", full, "PaHeartGaugeChildGauge_00 P_HeartNormal_00 (HeartW_00)");
        for (int k = 1; k <= 4; ++k) {
            b.Icon("heartQuarter" + Int(k), Quadrant(full, k),
                   "PaHeartGaugeChildGauge_00 P_HeartNormal_00, quarter " + Int(k) +
                       " of 4, clockwise from the top right");
        }
        b.Icon("heartMissing", Greyed(full), "PaHeartGaugeChildGauge_00 P_HeartNormal_00 in grey");
        const Image extra = layer("P_HeartExtra_00");
        b.Icon("heartExtra", extra, "PaHeartGaugeChildGauge_00 P_HeartExtra_00 (yellow heart)");
        for (int k = 1; k <= 4; ++k) {
            b.Icon("heartExtraQuarter" + Int(k), Quadrant(extra, k),
                   "PaHeartGaugeChildGauge_00 P_HeartExtra_00, quarter " + Int(k) + " of 4");
        }
        b.Icon("heartEmpty", layer("P_Base_00"),
               "PaHeartGaugeChildGauge_00 P_Base_00 (HeartW_00 in black)");
    });
    attempt("stamina", [&] {
        b.Icon("stamina", {b.MatLayer("PaStaminaGauge_00", "P_GaugeMain_00").img},
               "PaStaminaGauge_00 P_GaugeMain_00 (Stamina_00)");
    });
    attempt("rupee", [&] {
        const auto m = src.Material(T, "T_Num_00");
        b.Icon("rupee", Tint(src.Texture("Nt_RupeeIconNew_00^w"), m.black, m.white),
               "PaIconBtn_01 T_Num_00 with Nt_RupeeIconNew_00");
    });
    attempt("tileInfo", [&] { InfoArt{b, src, problems}.Run(); });
    attempt("gloom hearts", [&] {
        // the gloom-broken heart, whole and in quarters like `heart`
        const auto m = src.Material("PaHeartGaugeChildBreak_00", "P_BreakHeart_00");
        const Image full = Trimmed(Tint(src.Texture("HeartBreakW_00^s"), m.black, m.white));
        b.Icon("heartBroken", full, "PaHeartGaugeChildBreak_00 P_BreakHeart_00 (HeartBreakW_00)");
        for (int k = 1; k <= 4; ++k) {
            b.Icon("heartBrokenQuarter" + Int(k), Quadrant(full, k),
                   "PaHeartGaugeChildBreak_00 P_BreakHeart_00, quarter " + Int(k) +
                       " of 4, clockwise from the top right");
        }
    });
    attempt("death marker", [&] {
        b.Marker("pin_death", "PaMapIconDead_00", "P_Icon_00", {}, {}, {}, {}, 0,
                 "MapIconDead_64x64 in the layout's red");
    });
    // quest markers: the yellow ring of PaMapIconChallenge_00 (P_Icon_00 over its shadow P_Sh_00)
    for (const char* nm : {"pin_challenge", "pin_guide"}) {
        attempt(nm, [&] { b.Marker(nm, "PaMapIconChallenge_00", "P_Icon_00", "P_Sh_00"); });
    }

    Json fonts = Json::object();
    std::vector<std::string> font_files;
    try {
        fonts = BuildFonts(ctx.Files(), dir, font_files);
    } catch (const Cancelled&) {
        throw;
    } catch (const std::exception& e) {
        problems.push_back(std::string{"fonts: "} + e.what());
    }

    Json doc{{"version", 1},
             {"source", "TotK RomFS (owner's dump): UI/LayoutArchive/Common.Product.*.blarc"},
             {"colors", colors},
             {"fonts", fonts},
             {"images", b.images},
             {"colorSources", csrc},
             {"imageSources", b.sources}};
    if (b.has_layout) {
        for (const auto& [k, v] : b.layouts.items()) {
            doc[k] = v;
        }
    }
    if (!problems.empty()) {
        doc["problems"] = problems;
    }
    if (!WritePyJson(dir / "theme.json", doc, JsonStyle::Indent1, true)) {
        throw std::runtime_error("cannot write theme/theme.json");
    }
    // theme.py swaps in a fresh folder: drop what this build did not write
    std::set<std::string> keep = b.written;
    keep.insert("theme.json");
    keep.insert(font_files.begin(), font_files.end());
    std::vector<std::filesystem::path> stale;
    for (std::filesystem::recursive_directory_iterator it{dir, ec}, end; !ec && it != end;
         it.increment(ec)) {
        const auto rel = it->path().lexically_relative(dir).generic_string();
        if (it->is_directory()) {
            if (rel != "fonts") {
                stale.push_back(it->path());
                it.disable_recursion_pending();
            }
        } else if (!keep.contains(rel)) {
            stale.push_back(it->path());
        }
    }
    for (const auto& p : stale) {
        std::filesystem::remove_all(p, ec);
    }
    for (const auto& p : problems) {
        ctx.Log("theme: " + p);
    }
    std::vector<std::string> sorted;
    for (const auto& [k, v] : fonts.items()) {
        sorted.push_back(k);
    }
    std::sort(sorted.begin(), sorted.end());
    result = Json{{"colors", colors.size()},
                  {"images", b.images.size()},
                  {"fonts", sorted},
                  {"problems", problems}};
}

} // Anonymous namespace

std::unique_ptr<Part> MakeThemePart(const Json& options) {
    return std::make_unique<ThemePart>();
}

} // namespace CompanionAssets::Totk
