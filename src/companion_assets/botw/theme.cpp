// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's UI look (botw/theme.py): Layout/Common.sblarc (in Pack/Bootup.pack) holds the UI
// layouts (BFLYT), their animations (BFLAN) and every UI texture (timg/__Combined.bntx).
//
// Nothing here is a guessed color. Each color is a material color of a named pane in a named
// layout (or a frame of one of its color animations), and each image is a game texture drawn
// with that material's colors, the way the game draws it: out = black + (white - black) *
// texel, per channel. Writes theme/theme.json, theme/<name>.png and theme/fonts/.
//
// A failing piece is recorded in theme.json "problems" with the Python's message (str() of the
// Python exception), as theme.py does, and the rest is still built.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>
#include <regex>
#include <set>
#include <system_error>

#include "companion_assets/bflan.h"
#include "companion_assets/bflyt.h"
#include "companion_assets/bntx.h"
#include "companion_assets/botw/botw.h"
#include "companion_assets/fonts.h"
#include "companion_assets/png.h"
#include "companion_assets/pyjson.h"
#include "companion_assets/pymath.h"
#include "companion_assets/theme_kit.h"
#include "companion_assets/workers.h"

namespace CompanionAssets::Botw {

namespace {

using namespace ThemeKit;

constexpr const char* Common = "Layout/Common.sblarc";

// ---------------------------------------------------------------------------------------------
// Tables (theme.py)

struct ColorSpec {
    const char* name;
    const char* layout;
    const char* material;
    const char* anim; // nullptr: none
    int frame;
    int alpha; // -1: none
};

// name: (layout, material, animation or None, frame[, alpha]). An alpha is given only where the
// layout keeps the material transparent and an animation fades it in (the "decide" flash).
constexpr ColorSpec Colors[] = {
    {"background", "AppSystemWindow_00", "P_BG_03", nullptr, 0, -1},
    {"surface", "Pa_AppMapOpenEf_00", "P_DummyMapOpenBg_00", nullptr, 0, -1},
    {"panel", "PaIconBtn_00", "W_Base_01C", nullptr, 0, -1},
    {"raised", "PaCommonBtnThin_00", "W_Base_00C", nullptr, 0, -1},
    {"pressed", "PaCommonBtnThin_00", "W_BaseLine_02C", nullptr, 0, -1},
    {"border", "PaIconBtn_00", "W_BaseLine_00LT", "PaIconBtn_00_Select", 1, -1},
    {"borderQuiet", "PaCommonBtnThin_00", "W_BaseLine_02LT", nullptr, 0, -1},
    {"text", "PaIconBtn_00", "T_ItemNum_00", nullptr, 0, -1},
    {"textDim", "AppMap_00", "T_Text_00", nullptr, 0, -1},
    {"accent", "PaAppMapCursor_00", "T_Name_00", nullptr, 0, -1},
    {"select", "PaIconBtn_00", "Window_00LT", nullptr, 0, -1},
    {"lit", "PaCommonBtnThin_00", "W_Decide_00C", nullptr, 0, 255},
    {"litText", "PaCommonBtnThin_00", "W_Base_00C", nullptr, 0, -1},
    {"icon", "PaCategoryBtnS_00", "P_Icon_00", nullptr, 0, -1},
    {"danger", "AppCamera_00", "T_Full_00", nullptr, 0, -1},
    {"heart", "PaHeartTraceGaugeSlim_00", "P_Full_01", nullptr, 0, -1},
    {"stamina", "PaGanbariGauge_01", "P_FullL_00", nullptr, 0, -1},
    {"good", "MessageGet_00", "T_Text_00", nullptr, 0, -1},
    {"bad", "PaHeartTraceGaugeSlim_00", "P_Full_01", nullptr, 0, -1},
    {"scrim", "PaIconBtn_00", "W_Base_01C", nullptr, 0, -1},
    // extra names (not used by the app today)
    {"equipped", "PaIconBtn_00", "W_Equip_02C", nullptr, 0, -1},
    {"newMark", "PauseMenu_00", "T_New_00", nullptr, 0, -1},
    {"mapPointOff", "PaMapIconDungeon_00", "P_Icon_00", "PaMapIconDungeon_00_Color", 0, -1},
    {"mapPointOpen", "PaMapIconDungeon_00", "P_Icon_00", "PaMapIconDungeon_00_Color", 2, -1},
    {"mapTown", "PaMapIconVillage_00", "P_Icon_00", nullptr, 0, -1},
    {"mapPlayer", "PaMapIconPlayer_00", "P_Icon_00", nullptr, 0, -1},
    {"mapStamp", "PaMapIconBtn_00", "P_Stamp_00", nullptr, 0, -1},
    {"mapName", "AppMap_00", "T_Name_00", nullptr, 0, -1},
};

using NameTex = std::pair<const char*, const char*>;

// Category tab icons: tinted by PaCategoryBtnS_00 P_Icon_00
const std::vector<NameTex> CategoryIcons{
    {"weapons", "Nt_PauseIconL_00^s"},   {"bows", "Nt_PauseIconL_01^s"},
    {"shields", "Nt_PauseIconL_02^s"},   {"armor", "Nt_PauseIconL_03^s"},
    {"materials", "Nt_PauseIconL_04^s"}, {"food", "Nt_PauseIconL_05^s"},
    {"key", "Nt_PauseIconL_06^s"},       {"arrows", "Nt_PauseIcon_08^s"},
};

// Food effect icons, by botw/1 effect kind: the pause menu's own effect textures, drawn in the
// category icon color. Hearts use `heart`.
const std::vector<NameTex> EffectIcons{
    {"attack_up", "Nt_PauseIconAttack_00^t"},   {"defense_up", "Nt_PauseIconShieldUp_00^t"},
    {"cold_resist", "Nt_PauseIconCool_00^t"},   {"heat_resist", "Nt_PauseIconHot_00^t"},
    {"shock_resist", "Nt_PauseIconElect_00^t"}, {"fire_resist", "Nt_PauseIconFire_00^t"},
    {"speed", "Nt_PauseIconGoGo_00^t"},         {"stealth", "Nt_PauseIconNoise_00^t"},
    {"stamina", "Nt_PauseIconGanbari_04^f"},    {"extra_stamina", "Nt_PauseIconGanbariRe_00^t"},
};

struct MapIcon {
    const char* type;
    const char* layout;
    std::vector<const char*> materials;
    const char* anim; // for _Color, or nullptr
};

// Map point icons: type -> (layout, materials, anim for _Color or None)
const std::vector<MapIcon> MapIcons{
    {"shrine",
     "PaMapIconDungeon_00",
     {"P_Sh_00", "P_Icon_01", "P_Icon_00"},
     "PaMapIconDungeon_00_Color"},
    {"tower",
     "PaMapIconTower_00",
     {"P_Sh_00", "P_Icon_01", "P_Icon_00"},
     "PaMapIconTower_00_Color"},
    {"lab", "PaMapIconLabo_00", {"P_Sh_00", "P_Icon_01"}, "PaMapIconLabo_00_Color"},
    {"start", "PaMapIconStartPoint_00", {"P_Sh_00", "P_Icon_01"}, "PaMapIconStartPoint_00_Color"},
    {"stable", "PaMapIconHatago_00", {"P_Icon_00"}, nullptr},
    {"village", "PaMapIconVillage_00", {"P_Icon_00"}, nullptr},
    {"castle", "PaMapIconCastle_00", {"P_Icon_00"}, nullptr},
    {"landmark", "PaMapIconEtc_00", {"P_Icon_00"}, nullptr},
    {"travel_medallion", "PaMapIconWarpDLC_00", {"P_Sh_06", "P_Icon_07", "P_Icon_00"}, nullptr},
    {"divine_beast",
     "PaMapIconRemainsWind_00",
     {"P_Sh_00", "P_Icon_01"},
     "PaMapIconRemainsWind_00_Color"},
    {"divine_beast_water",
     "PaMapIconRemainsWater_00",
     {"P_Sh_00", "P_Icon_01"},
     "PaMapIconRemainsWater_00_Color"},
    {"divine_beast_fire",
     "PaMapIconRemainsFire_00",
     {"P_Sh_00", "P_Icon_01"},
     "PaMapIconRemainsFire_00_Color"},
    {"divine_beast_electric",
     "PaMapIconRemainsElectric_00",
     {"P_Sh_00", "P_Icon_01"},
     "PaMapIconRemainsElectric_00_Color"},
};

// Stamps (pins) on the map: drawn with the stamp material (PaMapIconBtn_00 P_Stamp_00).
const std::vector<NameTex> PinIcons{
    {"star", "Nt_PauseIconL_06^s"},      {"skull", "Nt_StampIconDokuroL_00^s"},
    {"leaf", "Nt_StampIconLeafL_00^s"},  {"gem", "Nt_StampIconStoneL_00^s"},
    {"chest", "Nt_StampIconTBoxL_00^s"},
};

// The map's own markers: the user pins by color, each a shadow pane and a picture pane in the
// layout's N_MapPin_00..04 groups.
struct MarkerPin {
    const char* name;
    const char* shadow;
    const char* icon;
};
const std::vector<MarkerPin> MarkerPins{{"red", "P_Sh_06", "P_Icon_09"},
                                        {"blue", "P_Sh_08", "P_Icon_10"},
                                        {"yellow", "P_Sh_09", "P_Icon_24"},
                                        {"green", "P_Sh_10", "P_Icon_25"},
                                        {"purple", "P_Sh_11", "P_Icon_26"}};
// Stamp kinds 27..35 (stamp_0..stamp_8) -> the frame of PaMapIconBtn_00_TexPattern that picks
// their picture (theme.py MARKER_STAMP_FRAMES).
constexpr int MarkerStampFrames[] = {15, 16, 17, 18, 19, 20, 34, 35, 36, 37};

// The pause menu's item tiles: the frames of PaIconBtnSpIcon_00_TexPattern per effect kind
const std::vector<std::pair<const char*, int>> TileFxFrames{
    {"extra_hearts", 1},  {"cold_resist", 2}, {"heat_resist", 3}, {"shock_resist", 4},
    {"speed", 5},         {"attack_up", 6},   {"defense_up", 7},  {"stealth", 8},
    {"extra_stamina", 0}, {"stamina", 18},    {"fire_resist", 19}};
constexpr const char* SpIcon = "PaIconBtnSpIcon_00";
const std::string TexPatternAnim = std::string{SpIcon} + "_TexPattern";
constexpr const char* PowerPart = "PaIconParamLB_00";
// The burst icon (x2, x3, x5) of a bow: the frame of PaIconParamLB_00_Number
const std::vector<std::pair<int, int>> BurstFrames{{2, 1}, {3, 2}, {5, 3}};

Json At(double cx, double cy, double w, double h, int tw, int th) {
    return Json{{"center", Json::array({R1(cx), R1(cy)})},
                {"size", Json::array({R1(w), R1(h)})},
                {"topLeft", Json::array({R1(tw / 2.0 + cx - w / 2), R1(th / 2.0 - cy - h / 2)})}};
}

/// The tile's power badge (Pa_Param_00, the part PaIconParamLB_00): theme.power_part.
Json PowerPartLayout(ThemeBuilder& b, ThemeSource& src, const Bflyt::Pane& par,
                     const std::vector<Bflyt::Pane>& param) {
    const auto pill = FindPane(param, "W_SubBase_00");
    const auto num = FindPane(param, "T_Num_00");
    const auto mark = FindPane(param, "P_NumberIcon_00");
    const auto& lay = src.Layout(PowerPart);
    const auto boxes = Bflyt::TextBoxes(src.Member(std::string{"blyt/"} + PowerPart + ".bflyt"));
    const auto bi = boxes.find("T_Num_00");
    if (bi == boxes.end()) {
        throw PyError("'T_Num_00'");
    }
    const auto& box = bi->second;
    const auto base = par.pos;
    const auto tile_panes = src.Panes("PaIconBtn_00");
    const auto line0 = FindPane(tile_panes, "W_BaseLine_00");
    const int tw = static_cast<int>(line0.size[0]), th = static_cast<int>(line0.size[1]);
    const auto at = [&](const std::array<double, 2>& pos, double w, double h) {
        return At(base[0] + pos[0], base[1] + pos[1], w, h, tw, th);
    };
    // The pill: black vertex colors, its corner texture CornerR3_00 and, over it, the faint
    // outline W_BaseLine_00
    const Rgba black{0, 0, 0, 0};
    const Image corner = Tint(src.Texture("CornerR3_00^s"), black, {0, 0, 0, 255});
    auto win = MakeWindow(corner, Rgba{0, 0, 0, 255});
    const auto line = FindPane(param, "W_BaseLine_00");
    const auto outline = MakeWindow(
        Tint(src.Texture("CornerLineR2_00^s"), black, {255, 255, 255, line.alpha}), std::nullopt);
    Over(win.img, outline.img);
    b.Put("tilePowerPill", win.img,
          std::string{PowerPart} + " W_SubBase_00 (black, CornerR3_00) + W_BaseLine_00 (alpha " +
              Int(line.alpha) + ")",
          win.slice);
    const auto patterns =
        Bflan::TexturePattern(src.Member(std::string{"anim/"} + PowerPart + "_Number.bflan"));
    const auto pi = patterns.find("P_NumberIcon_00");
    if (pi == patterns.end()) {
        throw PyError("'P_NumberIcon_00'");
    }
    std::map<long long, std::string> by_frame;
    for (const auto& [f, t] : pi->second) {
        by_frame[static_cast<long long>(f)] = t;
    }
    for (const auto& [shots, frame] : BurstFrames) {
        const auto m = src.Material(PowerPart, "P_NumberIcon_00");
        const auto it = by_frame.find(frame);
        if (it == by_frame.end()) {
            throw PyError(Int(frame));
        }
        b.Icon("tileBurst_" + Int(shots), Tint(src.Texture(it->second), m.black, m.white),
               std::string{PowerPart} + " P_NumberIcon_00 at " + PowerPart + "_Number frame " +
                   Int(frame) + " (" + it->second + ")");
    }
    if (box.material < 0 || static_cast<std::size_t>(box.material) >= lay.materials.size()) {
        throw PyError("list index out of range");
    }
    const auto& m = lay.materials[static_cast<std::size_t>(box.material)];
    Rgba color{};
    for (int i = 0; i < 4; ++i) {
        color[static_cast<std::size_t>(i)] =
            m.white[static_cast<std::size_t>(i)] * box.top[static_cast<std::size_t>(i)] / 255;
    }
    const int h = box.position[0];
    return Json{
        {"pill", at(pill.pos, pill.size[0], pill.size[1])},
        {"number", at(num.pos, num.size[0], num.size[1])},
        {"burst", at(mark.pos, mark.size[0] * mark.scale[0], mark.size[1] * mark.scale[1])},
        {"fontSize", Json::array({R1(box.font_size[0]), R1(box.font_size[1])})},
        {"color", HexColor(color)},
        {"align", h == 0   ? "center"
                  : h == 1 ? "left"
                           : "right"},
        {"italic", box.tilt > 0},
        {"note", "the number (T_Num_00) is centered in its pane inside the pill; weapons, bows "
                 "(attack), shields (guard) and armor (defense); a bow with a burst of 2, 3 or 5 "
                 "shots also shows tileBurst_N; the same style for a modified value (the game "
                 "shows base + modifier in one number)"},
    };
}

/// Tile and description art, and where the game puts it (theme.json "tileLayout", "descLayout").
void InfoArt(ThemeBuilder& b, ThemeSource& src) {
    const auto patterns = Bflan::TexturePattern(src.Member("anim/" + TexPatternAnim + ".bflan"));
    const auto pi = patterns.find("P_Icon_00");
    if (pi == patterns.end()) {
        throw PyError("'P_Icon_00'");
    }
    std::map<long long, std::string> by_frame;
    for (const auto& [f, t] : pi->second) {
        by_frame[static_cast<long long>(f)] = t;
    }
    for (const auto& [kind, frame] : TileFxFrames) {
        const auto it = by_frame.find(frame);
        if (it == by_frame.end()) {
            throw PyError(Int(frame));
        }
        const auto& tex = it->second;
        const auto m = src.Material(SpIcon, "P_Icon_00", TexPatternAnim, frame);
        const Image img = Tint(src.Texture(tex), m.black, m.white);
        const std::string why = std::string{SpIcon} + " P_Icon_00 at " + TexPatternAnim +
                                " frame " + Int(frame) + " (" + tex + ")";
        b.Icon(std::string{"tileFx_"} + kind, img, why);
        // the description row draws the same part, once per level
        Json entry = b.images[std::string{"tileFx_"} + kind];
        b.images[std::string{"descFx_"} + kind] = std::move(entry);
        b.sources[std::string{"descFx_"} + kind] =
            why + ", the same part in PaPauseInfoParamCook_00 Pa_SpIcon_00..02";
    }
    // the layout's own color for the mark is a dark red; the game's tile shows it in the red of
    // the description's hearts, so that material colors the tile's picture
    auto m = src.Material("PaPauseInfoParam_04", "P_Icon_00");
    b.Icon("tileHeart", Tint(src.Texture("Nt_HeartNewS_00^d"), m.black, m.white),
           "PaIconParamLB_00 P_HeartMark_00's picture (Nt_HeartNewS_00) in PaPauseInfoParam_04 "
           "P_Icon_00's red");
    // description row: hearts (PaPauseInfoParam_04), yellow hearts and the clock
    m = src.Material("PaPauseInfoParam_04", "P_Icon_00");
    const Image full = Tint(src.Texture("Nt_HeartNew_00^f"), m.black, m.white);
    b.Icon("descHeart", full, "PaPauseInfoParam_04 P_Icon_00 (Nt_HeartNew_00)");
    const Image t = Trimmed(full);
    for (int k = 1; k <= 4; ++k) {
        b.Icon("descHeartQuarter" + Int(k), Quadrant(t, k),
               "PaPauseInfoParam_04 P_Icon_00, quarter " + Int(k) +
                   " of 4, clockwise from the top right");
    }
    m = src.Material("PaPauseInfoParam_04", "P_IconInv_00");
    b.Icon("descHeartNone", Tint(src.Texture("Nt_HeartNew_00^f"), m.black, m.white),
           "PaPauseInfoParam_04 P_IconInv_00 (the heart of an item that restores none)");
    m = src.Material("PaPauseInfoParamCook_00", "P_ExHeart_00");
    b.Icon("descHeartExtra", Tint(src.Texture("Nt_HeartNew_00^f"), m.black, m.white),
           "PaPauseInfoParamCook_00 P_ExHeart_00 (the yellow heart of an extra-hearts dish)");
    m = src.Material("PaPauseInfoParamCook_00", "P_ClockIcon_00");
    b.Icon("descTimer", Tint(src.Texture("Nt_ClockIcon_00^s"), m.black, m.white),
           "PaPauseInfoParamCook_00 P_ClockIcon_00 (Nt_ClockIcon_00)");
    // where things are (the game's own pane positions; y is up, the origin the center)
    const auto tile = src.Panes("PaIconBtn_00");
    const auto param = src.Panes(PowerPart);
    const auto sp = src.Panes(SpIcon);
    const auto cook = src.Panes("PaPauseInfoParamCook_00");
    const auto hrt = src.Panes("PaPauseInfoParam_04");
    const auto base = FindPane(tile, "W_BaseLine_00");
    const int tw = static_cast<int>(base.size[0]), th = static_cast<int>(base.size[1]);
    const auto icon = FindPane(tile, "Pa_Icon_00");
    const auto spp = FindPane(tile, "Pa_SpIcon_00");
    const auto pic = FindPane(sp, "P_Icon_00");
    const auto hm = FindPane(param, "P_HeartMark_00");
    const auto par = FindPane(tile, "Pa_Param_00");
    const auto off = FindPane(param, "N_HeartMarkOff_00");
    const double hcx = par.pos[0] + off.t[0] + hm.t[0];
    const double hcy = par.pos[1] + off.t[1] + hm.t[1];
    const auto kak = FindPane(tile, "T_Kakeru_00");
    const auto num = FindPane(tile, "T_ItemNum_00");
    Json layout{
        {"size", Json::array({tw, th})},
        {"unit",
         "px, y up from the tile's center; topLeft is from the tile's top-left corner, y down"},
        {"icon", At(icon.pos[0], icon.pos[1], icon.size[0], icon.size[1], tw, th)},
        {"effect",
         At(spp.pos[0] + pic.t[0], spp.pos[1] + pic.t[1], pic.size[0], pic.size[1], tw, th)},
        {"heart", At(hcx, hcy, hm.size[0] * hm.scale[0], hm.size[1] * hm.scale[1], tw, th)},
        {"count",
         Json{{"times", At(kak.pos[0], kak.pos[1], kak.size[0], kak.size[1], tw, th)},
              {"number", At(num.pos[0], num.pos[1], num.size[0], num.size[1], tw, th)},
              {"align", "left"},
              {"note", "text panes of the pane size, the text starts at their left edge"}}},
    };
    layout["power"] = PowerPartLayout(b, src, par, param);
    b.layouts = Json{{"tileLayout", std::move(layout)}};
    b.has_layout = true;
    const auto clock = FindPane(cook, "P_ClockIcon_00");
    const auto time = FindPane(cook, "T_CookTime_00");
    const auto sp0 = FindPane(cook, "Pa_SpIcon_00");
    const auto sp1 = FindPane(cook, "Pa_SpIcon_01");
    const auto h0 = FindPane(hrt, "P_Icon_00");
    const auto h1 = FindPane(hrt, "P_Icon_01");
    const auto exh = FindPane(cook, "P_ExHeart_00");
    b.layouts["descLayout"] = Json{
        {"unit", "px; one row, x to the right, y up; the offsets are between the neighbours in the "
                 "game's panes"},
        {"heart",
         Json{{"size", Json::array({h0.size[0], h0.size[1]})}, {"step", R1(h1.t[0] - h0.t[0])}}},
        {"effect",
         Json{{"size", Json::array({pic.size[0], pic.size[1]})},
              {"step", R1(sp1.t[0] - sp0.t[0])},
              {"note", "one icon per effect level (1 to 3), the later ones over the earlier"}}},
        {"extraHeart", Json{{"size", Json::array({exh.size[0], exh.size[1]})}}},
        {"timer", Json{{"icon", Json::array({R1(clock.size[0] * clock.scale[0]),
                                             R1(clock.size[1] * clock.scale[1])})},
                       {"textOffset", R1(time.t[0] - clock.t[0])},
                       {"format", "m:ss"}}},
    };
}

// ---------------------------------------------------------------------------------------------

class ThemePart final : public Part {
public:
    std::string_view Name() const override {
        return "theme";
    }

    std::vector<std::string> Required() const override {
        return {"Pack/Bootup.pack"};
    }

    std::vector<std::string> InputFiles(GameFiles& files) override {
        std::vector<std::string> out{"Pack/Bootup.pack"};
        for (auto& f : Fonts::InputFiles(files)) {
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
        const auto t0 = std::chrono::steady_clock::now();
        BuildTheme(ctx);
        seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        ctx.Progress("theme", 1, 1, true);
    }

    Json Result() const override {
        return result;
    }

    std::vector<std::string> Check(const std::filesystem::path& out) const override;

    u64 Bytes(const std::filesystem::path& out) const override {
        return FolderBytes(out / "theme");
    }

private:
    void BuildTheme(Context& ctx);

    double seconds = 0;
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
            auto m =
                src.Material(spec.layout, spec.material, spec.anim ? spec.anim : "", spec.frame);
            if (spec.alpha >= 0) {
                m.white[3] = spec.alpha;
            }
            colors[spec.name] = HexColor(m.white);
            csrc[spec.name] =
                std::string{spec.layout} + ":" + spec.material +
                (spec.anim ? std::string{" ("} + spec.anim + " frame " + Int(spec.frame) + ")"
                           : "") +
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

    // Frames (9-slices). Inventory slot: PaIconBtn_00, normal and selected (its _Select animation).
    const char* P = "PaIconBtn_00";
    const char* Sel = "PaIconBtn_00_Select";
    attempt("slot", [&] {
        b.Win("slot",
              {{P, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1},
               {P, "W_BaseLine_00LT", nullptr, nullptr, 0, -1}},
              "PaIconBtn_00 W_Base_01 + W_BaseLine_00");
    });
    attempt("slotPressed", [&] {
        b.Win("slotPressed",
              {{P, "W_Base_01LT", "W_Base_01C", Sel, 1, -1},
               {P, "W_BaseLine_00LT", nullptr, Sel, 1, -1}},
              "PaIconBtn_00 W_Base_01 + W_BaseLine_00 at PaIconBtn_00_Select frame 1");
    });
    attempt("slotEquipped", [&] {
        b.Win("slotEquipped",
              {{P, "W_Equip_02LT", "W_Equip_02C", nullptr, 0, -1},
               {P, "W_BaseLine_00LT", nullptr, nullptr, 0, -1}},
              "PaIconBtn_00 W_Equip_02 + W_BaseLine_00");
    });
    // The cursor: four corner brackets (Nt_CursorS_00), PaIconBtn_00 Window_00LT colors, no fill.
    attempt("select", [&] {
        b.Win("select", {{P, "Window_00LT", nullptr, nullptr, 0, -1}},
              "PaIconBtn_00 Window_00LT (Nt_CursorS_00)");
    });
    const char* C = "PaCommonBtnThin_00";
    attempt("button", [&] {
        b.Win("button",
              {{C, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1},
               {C, "W_BaseLine_02LT", nullptr, nullptr, 0, -1}},
              "PaCommonBtnThin_00 W_Base_01 + W_BaseLine_02");
    });
    attempt("buttonPressed", [&] {
        b.Win("buttonPressed",
              {{C, "W_Base_00LT", "W_Base_00C", nullptr, 0, -1},
               {C, "W_BaseLine_01LT", nullptr, nullptr, 0, -1}},
              "PaCommonBtnThin_00 W_Base_00 + W_BaseLine_01");
    });
    attempt("buttonPrimary", [&] {
        b.Win("buttonPrimary", {{C, "W_Decide_00LT", "W_Decide_00C", nullptr, 0, 255}},
              "PaCommonBtnThin_00 W_Decide_00 (shown at full alpha)");
    });
    const char* M = "PaAppMapStampListBtn_00";
    attempt("mapButton", [&] {
        b.Win("mapButton",
              {{M, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1},
               {M, "W_BaseLine_03LT", nullptr, nullptr, 0, -1}},
              "PaAppMapStampListBtn_00 W_Base_01 + W_BaseLine_03");
    });
    attempt("mapButtonPressed", [&] {
        b.Win("mapButtonPressed",
              {{M, "W_Base_00LT", "W_Base_00C", nullptr, 0, -1},
               {M, "W_BaseLine_00LT", nullptr, nullptr, 0, -1}},
              "PaAppMapStampListBtn_00 W_Base_00 + W_BaseLine_00");
    });
    attempt("mapButtonActive", [&] {
        b.Win("mapButtonActive", {{M, "W_Decide_00LT", "W_Decide_00C", nullptr, 0, -1}},
              "PaAppMapStampListBtn_00 W_Decide_00");
    });
    attempt("panel", [&] {
        b.Win("panel", {{P, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1}},
              "PaIconBtn_00 W_Base_01");
    });
    attempt("dialog", [&] {
        b.Win("dialog",
              {{M, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1},
               {M, "W_BaseLine_00LT", nullptr, nullptr, 0, -1}},
              "PaAppMapStampListBtn_00 W_Base_01 + W_BaseLine_00");
    });
    attempt("tab", [&] {
        b.Win("tab", {{C, "W_Base_01LT", "W_Base_01C", nullptr, 0, -1}},
              "PaCommonBtnThin_00 W_Base_01");
    });
    // The app draws the chosen tab's label in litText, so the chosen tab is lit (W_Decide) like a
    // primary button.
    attempt("tabActive", [&] {
        b.Win("tabActive", {{C, "W_Decide_00LT", "W_Decide_00C", nullptr, 0, 255}},
              "PaCommonBtnThin_00 W_Decide_00 (shown at full alpha)");
    });
    attempt("tabPressed", [&] {
        b.Win("tabPressed", {{C, "W_Base_00LT", "W_Base_00C", nullptr, 0, -1}},
              "PaCommonBtnThin_00 W_Base_00");
    });

    attempt("categoryTab", [&] {
        // The pause menu's category tab: an icon with corner lines (Nt_PauseCorner_00) when chosen.
        auto m = src.Material("PaCategoryBtnS_00", "P_Line_00");
        const Image corner =
            Scaled(Tint(src.Texture("Nt_PauseCorner_00^s"), m.black, m.white), 0.5);
        m = src.Material("PaCommonBtnThin_00", "W_Decide_00LT");
        // The frame is the lit color at 40% alpha with the game's corner lines on top.
        const Image lit =
            Tint(src.Texture("CornerR3_00^s"), m.black, {m.white[0], m.white[1], m.white[2], 102});
        Rgba fill = src.Material("PaCommonBtnThin_00", "W_Decide_00C").white;
        fill[3] = 102;
        const auto lines = MakeWindow(corner, std::nullopt);
        auto img = MakeWindow(lit, fill, lines.img.w - 2 * TrimOuter(lit).w);
        Over(img.img, lines.img);
        b.Put("categoryTabActive", img.img,
              "PaCommonBtnThin_00 W_Decide_00 at 40% alpha + PaCategoryBtnS_00 P_Line_00 "
              "(Nt_PauseCorner_00, half size)",
              lines.slice);
        const auto img2 = MakeWindow(corner, std::nullopt);
        b.Put("categoryTabCorners", img2.img,
              "PaCategoryBtnS_00 P_Line_00 (Nt_PauseCorner_00), half size: the game's own "
              "chosen-category look",
              img2.slice);
        const auto clear = MakeWindow(std::nullopt, std::nullopt);
        b.Put("categoryTab", clear.img, "PaCategoryBtnS_00: no frame when not chosen", clear.slice,
              std::nullopt, true);
    });

    // Icons
    for (const auto& [cat, tex] : CategoryIcons) {
        attempt(std::string{"icon_"} + cat, [&] {
            const auto m = src.Material("PaCategoryBtnS_00", "P_Icon_00");
            b.Icon(std::string{"icon_"} + cat, Tint(src.Texture(tex), m.black, m.white),
                   std::string{"PaCategoryBtnS_00 P_Icon_00 with "} + tex);
        });
    }
    for (const auto& [kind, tex] : EffectIcons) {
        attempt(std::string{"fx_"} + kind, [&] {
            const auto m = src.Material("PaCategoryBtnS_00", "P_Icon_00");
            b.Icon(std::string{"fx_"} + kind, Tint(src.Texture(tex), m.black, m.white),
                   std::string{"PaCategoryBtnS_00 P_Icon_00 with "} + tex);
        });
    }

    for (const auto& mi : MapIcons) {
        const std::string typ = mi.type;
        attempt("map_" + typ, [&] {
            struct State {
                std::string suffix;
                std::string anim;
                int frame;
            };
            std::vector<State> states;
            if (mi.anim) {
                states = {{"", mi.anim, 2}, {"_off", mi.anim, 0}};
            } else {
                states = {{"", "", 0}};
            }
            std::string mats;
            for (const auto* m : mi.materials) {
                mats += (mats.empty() ? "" : "+") + std::string{m};
            }
            for (const auto& s : states) {
                std::vector<std::optional<Image>> layers;
                for (const auto* m : mi.materials) {
                    auto l = b.MatLayer(mi.layout, m, s.anim, s.frame);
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

    attempt("pins", [&] {
        b.Icon("pin_pin", {b.MatLayer("PaMapIconBtn_00", "P_Icon_09").img},
               "PaMapIconBtn_00 P_Icon_09 (Nt_MapPinNewFL_00)");
        const auto m = src.Material("PaMapIconBtn_00", "P_Stamp_00");
        for (const auto& [name, tex] : PinIcons) {
            b.Icon(std::string{"pin_"} + name, Tint(src.Texture(tex), m.black, m.white),
                   std::string{"PaMapIconBtn_00 P_Stamp_00 with "} + tex);
        }
    });

    {
        // markers(): not inside attempt() in theme.py, so a missing animation fails the part
        const std::string L = "PaMapIconBtn_00";
        for (const auto& mp : MarkerPins) {
            attempt(std::string{"pin_"} + mp.name, [&] {
                b.Marker(std::string{"pin_"} + mp.name, L, mp.icon, mp.shadow, {}, {}, {}, 0,
                         "N_MapPin group");
            });
        }
        const auto pat = Bflan::TexturePattern(src.Member("anim/" + L + "_TexPattern.bflan"));
        for (std::size_t i = 0; i < std::size(MarkerStampFrames); ++i) {
            const int fr = MarkerStampFrames[i];
            attempt("pin_stamp_" + Int(static_cast<long long>(i)), [&] {
                const auto ps = pat.find("P_Stamp_00");
                if (ps == pat.end()) {
                    throw PyError("'P_Stamp_00'");
                }
                const auto icon_tex = Stepped(ps->second, fr);
                const auto pss = pat.find("P_StampSh_00");
                if (pss == pat.end()) {
                    throw PyError("'P_StampSh_00'");
                }
                const auto shadow_tex = Stepped(pss->second, fr);
                b.Marker("pin_stamp_" + Int(static_cast<long long>(i)), L, "P_Stamp_00",
                         "P_StampSh_00", icon_tex.value_or(""), shadow_tex.value_or(""), {}, 0,
                         L + "_TexPattern frame " + Int(fr));
            });
        }
        attempt("pin_death", [&] {
            b.Marker("pin_death", L, "P_IconDead_00", {}, {}, {}, {}, 0,
                     "Nt_MapDeadIconL_00 in red");
        });
        attempt("pin_challenge", [&] {
            b.Marker("pin_challenge", L, "P_Icon_08", "P_Sh_07", {}, {}, {}, 0,
                     "N_IconChallenge_00");
        });
        // PointGuide is the part Pa_MapIconPointGuide_00 of PaMapIcon_00, which instantiates
        // PaMapIconChallenge_00 with no override: that layout's own ring.
        attempt("pin_guide",
                [&] { b.Marker("pin_guide", "PaMapIconChallenge_00", "P_Icon_00", "P_Sh_00"); });
        attempt("pin_medallion", [&] {
            if (!b.images.contains("map_travel_medallion")) {
                throw PyError("'map_travel_medallion'");
            }
            Json e = b.images["map_travel_medallion"];
            e["anchor"] = Json::array({0.5, 0.5});
            Json why = b.sources["map_travel_medallion"];
            b.images["pin_medallion"] = std::move(e);
            b.sources["pin_medallion"] = std::move(why);
        });
    }

    attempt("player", [&] {
        auto sh = b.MatLayer("PaMapIconPlayer_00", "P_IconSh_00").img;
        auto ic = b.MatLayer("PaMapIconPlayer_00", "P_Icon_00").img;
        b.Icon("player", {sh, ic}, "PaMapIconPlayer_00 P_IconSh_00 + P_Icon_00");
    });
    attempt("heart", [&] {
        b.Icon("heart", {b.MatLayer("PaHeartTraceGaugeSlim_00", "P_Full_01").img},
               "PaHeartTraceGaugeSlim_00 P_Full_01 (Nt_HeartNew_00)");
    });
    attempt("heartEmpty", [&] {
        b.Icon("heartEmpty", {b.MatLayer("PaHeartTraceGaugeSlim_00", "Nt_HeartNewEmpty_00").img},
               "PaHeartTraceGaugeSlim_00 Nt_HeartNewEmpty_00");
    });
    attempt("heartPieces", [&] {
        // The HUD heart in pieces (without its empty margin): four quarters and the grey heart
        const auto layer = b.MatLayer("PaHeartTraceGaugeSlim_00", "P_Full_01").img;
        if (!layer) {
            NoneAttr();
        }
        const Image full = Trimmed(*layer);
        for (int k = 1; k <= 4; ++k) {
            b.Icon("heartQuarter" + Int(k), Quadrant(full, k),
                   "PaHeartTraceGaugeSlim_00 P_Full_01 (Nt_HeartNew_00), quarter " + Int(k) +
                       " of 4, clockwise from the top");
        }
        b.Icon("heartMissing", Greyed(full),
               "PaHeartTraceGaugeSlim_00 P_Full_01 (Nt_HeartNew_00) in grey");
    });
    attempt("stamina", [&] {
        b.Icon("stamina", {b.MatLayer("PaGanbariGauge_01", "P_FullL_00").img},
               "PaGanbariGauge_01 P_FullL_00 (Nt_GanbariLnnFull_00)");
    });
    attempt("rupee", [&] {
        b.Icon("rupee", {b.MatLayer("PauseMenuInfo_00", "P_Icon_00").img},
               "PauseMenuInfo_00 P_Icon_00 (Nt_RupeeIconNew_00)");
    });

    attempt("tileInfo", [&] { InfoArt(b, src); });

    Json fonts = Json::object();
    std::vector<std::string> font_files;
    try {
        fonts = Fonts::Build(
            ctx.Files(), dir, [&](const std::string& line) { ctx.Log(line); },
            [&](int n, const std::function<void(int)>& fn) {
                ParallelFor(ctx.Jobs(), ctx.LowPriority(), ctx.CancelFlag(), n, fn);
            },
            font_files);
    } catch (const Cancelled&) {
        throw;
    } catch (const std::exception& e) {
        problems.push_back(std::string{"fonts: "} + e.what());
    }

    Json doc{{"version", 1},
             {"source", "BotW RomFS (owner's dump): Layout/Common.sblarc"},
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
    for (const auto& f : font_files) {
        keep.insert(f);
    }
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
    Json names = Json::array();
    std::vector<std::string> sorted;
    for (const auto& [k, v] : fonts.items()) {
        sorted.push_back(k);
    }
    std::sort(sorted.begin(), sorted.end());
    for (const auto& k : sorted) {
        names.push_back(k);
    }
    result = Json{{"colors", colors.size()},
                  {"images", b.images.size()},
                  {"fonts", names},
                  {"problems", problems}};
}

std::vector<std::string> ThemePart::Check(const std::filesystem::path& out) const {
    return CheckTheme(out);
}

} // Anonymous namespace

std::unique_ptr<Part> MakeThemePart(const Json& options) {
    return std::make_unique<ThemePart>();
}

} // namespace CompanionAssets::Botw
