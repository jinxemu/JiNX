# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
"""Made-up inputs of the TotK `theme` part for synthetic_totk.py: a
UI/LayoutArchive/Common.Product.140.Nin_NX_NVN.blarc(.zs) with BFLYT layouts, BFLAN animations and
a BNTX of every texture totk/theme.py reads (under the names it asks for), and
Font/Font.Nin_NX_NVN.bfarc(.zs) with three obfuscated OpenType-like fonts. Nothing comes from the
game: every shape, color, size and non-required name is invented. Corners covered on purpose:
both byte orders, ASTC of several block sizes (sRGB too, void extents and random blocks), plain and
BCn textures, sizes that are not multiples of the block, pas1/pae1 nesting with a pane that owns
two blocks (an ali1 pane between them, the PaIconBtn_01 case of totk/layout.py), every pane origin,
texture patterns with unsorted and repeated keys, color curves, fonts with and without a family name.

SYNTHETIC_THEME_BROKEN=1 in the environment leaves pieces out, so the problem messages are
compared too. Called as write(w, formats, pools) with synthetic_totk.py's Writer and ASTC pools."""
import os
import struct

import numpy as np

import synthetic_theme as st
from synthetic_theme import color, disc, ring, diamond, heart, star, cross, soft, union, corner_fill, corner_line, bracket

ASTC_CODE = {(4, 4): 0x2D, (5, 4): 0x2E, (5, 5): 0x2F, (6, 5): 0x30, (6, 6): 0x31, (8, 5): 0x32,
             (8, 6): 0x33, (8, 8): 0x34, (10, 5): 0x35, (10, 6): 0x36, (10, 8): 0x37,
             (10, 10): 0x38, (12, 10): 0x39, (12, 12): 0x3A}
ASTC_SIZES = [(4, 4), (5, 5), (6, 6), (8, 8), (5, 4), (6, 5), (8, 5), (10, 6), (12, 12)]

COMMON = "UI/LayoutArchive/Common.Product.140.Nin_NX_NVN.blarc"
FONT_ARC = "Font/Font.Nin_NX_NVN.bfarc"

# pane name -> origin byte (horizontal | vertical << 2); default 4 as synthetic_theme writes
ORIGINS = {}


def _pane(magic, name, e, t=(0.0, 0.0), size=(0.0, 0.0), scale=(1.0, 1.0), alpha=255, extra=b""):
    nb = name.encode()[:23]
    body = struct.pack(e + "BBBB", 1, ORIGINS.get(name, 4), alpha, 0) + nb + bytes(24 - len(nb)) + bytes(8)
    body += struct.pack(e + "fff", t[0], t[1], 0.0) + struct.pack(e + "fff", 0, 0, 0)
    body += struct.pack(e + "ff", *scale) + struct.pack(e + "ff", *size)
    sec = body + extra
    sec += bytes(-(len(sec) + 8) % 4)
    return magic + struct.pack(e + "I", len(sec) + 8) + sec


st._pane = _pane   # bflyt() writes its panes with the origins above


def void_block(r, g, b, a):
    lo = 0x1FC | (3 << 10) | (((1 << 52) - 1) << 12)
    hi = (r * 257) | ((g * 257) << 16) | ((b * 257) << 32) | ((a * 257) << 48)
    return (lo | (hi << 64)).to_bytes(16, "little")


def astc_texture(name, w, h, shape, i, pools, srgb=False, tile="block", log2=2, noise=False):
    """(name, w, h, fmt, data, tile_mode, log2, comp_sel) of an ASTC texture: per block the mean
    color of the made-up picture (a void extent), some blocks random (noise)."""
    bw, bh = ASTC_SIZES[i % len(ASTC_SIZES)]
    img = st.rgba_of(w, h, shape, st.crc(name) & 255)
    nbx, nby = (w + bw - 1) // bw, (h + bh - 1) // bh
    pad = np.pad(img, ((0, nby * bh - h), (0, nbx * bw - w), (0, 0)), mode="edge").astype(np.float64)
    mean = pad.reshape(nby, bh, nbx, bw, 4).mean(axis=(1, 3))
    pool = pools.get(bw, bh)
    out = bytearray()
    for by in range(nby):
        for bx in range(nbx):
            if noise and (bx * 7 + by * 3 + i) % 9 == 0 and mean[by, bx, 3] > 100:
                out += pool[(bx + by * nbx) % len(pool)]
            else:
                c = [int(v + 0.5) for v in mean[by, bx]]
                out += void_block(*c)
    lin = bytes(out)
    fmt = (ASTC_CODE[(bw, bh)] << 8) | (6 if srgb else 1)
    if tile == "linear":
        pitch = (nbx * 16 + 31) // 32 * 32
        rows = [lin[y * nbx * 16:(y + 1) * nbx * 16] + bytes(pitch - nbx * 16) for y in range(nby)]
        return (name, w, h, fmt, b"".join(rows), 1, 0, 0x05040302)
    while log2 > 0 and nby <= (1 << (log2 - 1)) * 8:
        log2 -= 1
    return (name, w, h, fmt, st.swizzle(lin, nbx, nby, 16, 1 << log2), 0, log2, 0x05040302)


SHAPES = [lambda s: star(s / 2, s / 2, s * 0.18, s * 0.42), lambda s: disc(s / 2, s / 2, s * 0.35),
          lambda s: ring(s / 2, s / 2, s * 0.2, s * 0.4), lambda s: diamond(s / 2, s / 2, s * 0.3, s * 0.42),
          lambda s: heart(s / 2, s * 0.45, s * 0.3), lambda s: cross(s / 2, s / 2, s * 0.4, s * 0.08),
          lambda s: union(disc(s * 0.35, s / 2, s * 0.2), disc(s * 0.65, s / 2, s * 0.2))]

BONUS = ["BonusIcon72_AttackCook_00^w", "BonusIcon72_ShieldCook_00^w", "BonusIcon72_Cool_00^s",
         "BonusIcon72_Hot_00^s", "BonusIcon72_Elect_00^s", "BonusIcon72_Fire_00^s", "BonusIcon72_GoGo_00^s",
         "BonusIcon72_Noise_00^s", "BonusIcon72_Ganbari_00^s", "BonusIcon72_GanbariEx_00^w",
         "BonusIcon72_Heart_00^s", "BonusIcon72_HeartRepair_00^w", "BonusIcon72_Luminous_00^s",
         "BonusIcon72_Slip_00^s", "BonusIcon72_Swim_00^s", "BonusIcon72_MiasmaGuard_00^w",
         "BonusIcon72_AttackHot_00^w", "BonusIcon72_AttackCold_00^w", "BonusIcon72_AttackThun_00^w"]
CATEGORY = ["IconWeapon_72x72^s", "IconBow_72x72^s", "IconShield_72x72^s", "IconEquipment_72x72^s",
            "IconMaterial_72x72^s", "IconCuisine_72x72^s", "IconTreasure_72x72^s", "IconArrow_72x72^s"]
PIN_ICONS = ["MapIconStar_72x72^w", "MapIconSkull_72x72^w", "MapIconLeaf_72x72^w", "MapIconOre_72x72^w",
             "MapIconTreasureBox_72x72^w", "MapIconWeapon_72x72^w", "MapIconHeart_72x72^w",
             "MapIconFairy_72x72^w", "MapIconHuman_72x72^w", "MapIconSquare_72x72^w"]
PIN_PICS = ["Nt_MapPinNew%dFL_00" % n for n in range(1, 7)]
PIN_SHADOWS = ["Nt_MapPinNewSh%d_00" % n for n in range(1, 4)]
STAMP_PICS = ["MapIconWeapon_72x72^w", "MapIconCuisine_72x72^w", "MapIconHuman_72x72^w",
              "MapIconSquare_72x72^w", "MapIconHeart_72x72^w", "MapIconStar_72x72^w",
              "MapIconTreasureBox_72x72^w", "MapIconSkull_72x72^w", "MapIconLeaf_72x72^w", "MapIconOre_72x72^w"]


def texture_list(pools):
    T = []
    n = [0]

    def astc(name, w, h, shape, **kw):
        T.append(astc_texture(name, w, h, shape, n[0], pools, **kw))
        n[0] += 1

    def plain(name, w, h, shape, kind, tile="block", log2=0):
        T.append(st.texture(name, w, h, shape, kind, tile, log2))

    # window corners (BCn and plain, as BotW's), the slot and the cursor
    plain("Nt_WinBase_00^s", 16, 16, corner_fill(2, 7), "bc4", "block", 1)
    plain("Nt_WinBaseS_00^s", 14, 14, corner_fill(1, 5), "rgba", "linear")
    astc("Nt_WinLine_00^s", 16, 16, corner_line(3, 8, 2))
    plain("Nt_WinLineS_00^s", 12, 12, corner_line(0, 4, 1), "bc2", "linear")
    astc("Nt_WinDecide_00^s", 20, 20, corner_fill(4, 10), srgb=True)
    astc("Nt_CursorS_01", 20, 20, bracket(2, 3, 12))
    astc("Btn01_74x74^s", 74, 74, corner_fill(10, 37), tile="linear")
    astc("IconBtnParamBase_00^t", 18, 18, corner_fill(3, 9))
    for i, t in enumerate(CATEGORY):
        astc(t, 72, 72, SHAPES[i % len(SHAPES)](72), srgb=i % 3 == 1, noise=i % 2 == 0)
    for i, t in enumerate(BONUS):
        astc(t, 72, 72, SHAPES[(i + 2) % len(SHAPES)](72), srgb=i % 4 == 2, noise=i % 3 == 0)
    # map icons
    astc("MapIconSh_00^s", 44, 44, soft(22, 22, 21))
    astc("MapIconBase_00^s", 36, 36, ring(18, 18, 10, 16), srgb=True)
    astc("MapIconMark_00^s", 28, 28, star(14, 14, 5, 12), noise=True)
    plain("MapIconTowerB_00^s", 30, 34, diamond(15, 17, 12, 15), "bc3", "block", 1)
    astc("MapIconTowerT_00^s", 26, 30, star(13, 15, 4, 11))
    astc("MapIconCheckPoint_00^s", 32, 32, ring(16, 16, 6, 14))
    astc("MapIconCave_00^s", 40, 40, union(disc(20, 22, 12), diamond(20, 12, 6, 8)))
    astc("MapIconDragonTears_00^s", 36, 36, cross(18, 18, 14, 4))
    astc("MapIconBuildingVillage_58x58^w", 58, 58, diamond(29, 29, 22, 26))
    for i, t in enumerate(["MapIconBuildingStableInn_58x58^w", "MapIconBuildingCastle_58x58^w",
                           "MapIconBuildingEtc_58x58^w"]):
        astc(t, 58, 58, SHAPES[i](58), srgb=i == 1)
    astc("MapIconLabo_00^s", 34, 34, ring(17, 17, 7, 15))
    astc("MapIconKorok_00^s", 30, 30, union(disc(15, 12, 8), diamond(15, 22, 4, 6)))
    astc("MapIconSage_00^s", 32, 32, star(16, 16, 6, 14, 6))
    astc("MapIconWarp_00^s", 34, 34, ring(17, 17, 9, 15))
    for t, (a, b) in (("MapTabIconSh_Sky^s", (16, 15)), ("MapTabIconSh_Ground^s", (16, 14)),
                      ("MapTabIconSh_Cave^s", (16, 13))):
        astc(t, 40, 40, soft(20, 20, a))
    for i, t in enumerate(["MapTabIcon_Sky^s", "MapTabIcon_Ground^s", "MapTabIcon_Cave^s"]):
        astc(t, 32, 32, SHAPES[i + 3](32))
    # pins, stamps, markers
    astc("Nt_MapPinNew6F_00^s", 36, 36, union(disc(18, 13, 10), diamond(18, 24, 5, 11)))
    for i, t in enumerate(PIN_ICONS + ["MapIconCuisine_72x72^w"]):
        astc(t, 72, 72, SHAPES[(i + 1) % len(SHAPES)](72), srgb=i % 5 == 0)
    for i, t in enumerate(PIN_PICS):
        astc(t, 40, 40, union(disc(20, 15, 11), diamond(20, 27, 5, 12)), noise=i % 2 == 1)
    for i, t in enumerate(PIN_SHADOWS):
        astc(t, 56, 56, soft(28, 28, 26 - i))
    astc("MapIconDead_64x64", 64, 64, cross(32, 32, 24, 6))
    astc("MapIconChallenge_00^s", 30, 30, ring(15, 15, 8, 13))
    astc("MapIconChallengeSh_00^s", 46, 46, soft(23, 23, 22))
    astc("PlayerIcon_00^s", 30, 30, diamond(15, 15, 9, 14))
    astc("PlayerIconSh_00^s", 40, 40, soft(20, 20, 19))
    # hearts, stamina, rupee, description art
    astc("HeartW_00^s", 36, 32, heart(18, 15, 11))
    astc("HeartBreakW_00^s", 36, 32, union(heart(18, 15, 11)), srgb=True)
    astc("Nt_HeartNew_00^f", 36, 32, heart(18, 15, 11))
    astc("Nt_HeartMark_00^d", 21, 18, heart(10.5, 8.5, 6.5))
    astc("Stamina_00^s", 40, 40, ring(20, 20, 12, 18))
    astc("Nt_RupeeIconNew_00^w", 24, 32, diamond(12, 16, 8, 13))
    astc("Nt_StarIcon_00^d", 24, 24, star(12, 12, 4, 11))
    astc("Nt_ClockIcon_00^s", 28, 28, union(ring(14, 14, 9, 12), diamond(14, 10, 1.5, 5)))
    for i, t in enumerate(["Nt_NumberIcon_02^s", "Nt_NumberIcon_03^s", "Nt_NumberIcon_05^s", "Nt_NumberIcon_01^s"]):
        astc(t, 22, 22, SHAPES[(i + 1) % len(SHAPES)](22))
    plain("Dummy^r", 8, 8, disc(4, 4, 3), "rgba", "linear")
    # a texture of the same name twice: the later one wins
    astc("MapIconMark_00^s", 28, 28, star(14, 14, 6, 13, 6))
    return T


mat = st.mat


def layouts():
    L = {}
    plain = lambda *names: [mat(n) for n in names]
    pic = lambda n, s, sc=1.0, a=255, t=(0, 0): ("pic1", n, t, (s, s), (sc, sc), a)
    L["AppMenuBG_00"] = (plain("P_BG_01"), [])
    L["PaMapTab_00"] = ([mat("P_Base_01", white=(18, 24, 30, 230)),
                         mat("P_Icon_00", ["MapTabIcon_Sky^s"], (240, 230, 190, 255))], [])
    L["AppMap_00"] = (plain("T_Text_00"), [])
    L["PaAppMapCursor_00"] = (plain("T_Name_00"), [])
    L["PaCommonBtnThin_00"] = ([
        mat("W_Base_00C", [], (70, 66, 58, 240)),
        mat("W_Base_00LT", ["Nt_WinBase_00^s"], (70, 66, 58, 240)),
        mat("W_Base_01LT", ["Nt_WinBaseS_00^s"], (24, 24, 26, 200), (5, 5, 5, 10)),
        mat("W_Base_01C", [], (24, 24, 26, 200)),
        mat("W_BaseLine_02LT", ["Nt_WinLine_00^s"], (120, 116, 100, 130)),
        mat("W_BaseLine_02C", [], (90, 88, 80, 255)),
        mat("W_BaseLine_03LT", ["Nt_WinLineS_00^s"], (200, 196, 170, 255)),
        mat("W_Decide_00LT", ["Nt_WinDecide_00^s"], (255, 230, 140, 60)),
        mat("W_Decide_00C", [], (255, 230, 140, 60)),
        mat("T_New_00", [], (250, 210, 60, 255)),
    ], [])
    L["PaAppMapStampListBtn_00"] = ([
        mat("W_Base_01LT", ["Nt_WinDecide_00^s"], (20, 22, 26, 210)),
        mat("W_Base_01C", [], (20, 22, 26, 210)),
        mat("W_BaseLine_03LT", ["Nt_WinLineS_00^s"], (150, 150, 150, 180)),
        mat("W_Base_00LT", ["Nt_WinBase_00^s"], (60, 60, 64, 230)),
        mat("W_Base_00C", [], (60, 60, 64, 230)),
        mat("W_BaseLine_00LT", ["Nt_WinLine_00^s"], (230, 230, 220, 255)),
        mat("W_Decide_00LT", ["Nt_WinBaseS_00^s"], (250, 200, 90, 255)),
        mat("W_Decide_00C", [], (250, 200, 90, 255)),
        mat("P_Stamp_00", ["MapIconStar_72x72^w"], (255, 120, 60, 255)),
        mat("P_Icon_01", ["Nt_MapPinNew6F_00^s"], (240, 70, 60, 255)),
    ], [])
    # The tile: P_Base_00 at the root, the parts in nested blocks; N_Param_00 owns two blocks (one for
    # N_ParamInvalid_00, then after an ali1 pane a second), so the parents need layout.tree's rule
    ORIGINS.update({"T_Kakeru_00": 1 | (0 << 2), "T_ItemNum_00": 1 | (2 << 2), "W_ParamBase_00": 2 | (1 << 2),
                    "T_Num_01": 0 | (0 << 2), "P_NumberIcon_00": 0, "P_HeartMark_00": 0, "Pa_SpIcon_00": 0,
                    "P_Base_00": 0, "N_Param_00": 0, "A_Param_00": 0, "RootPane": 0, "N_ParamInvalid_00": 0,
                    "P_IconEdge_00": 0, "P_Icon_00": 0, "P_Icon_01": 0, "N_On2_00": 0, "N_On3_00": 0,
                    "P_ExHeart_00": 2 | (2 << 2), "P_Star_00": 0, "P_Star_01": 0, "N_SpIconSize_00": 0})
    L["PaIconBtn_01"] = ([
        mat("P_Base_00", ["Btn01_74x74^s"], (30, 30, 34, 220), (8, 8, 8, 0)),
        mat("P_Base_01", ["Btn01_74x74^s"], (90, 86, 70, 240)),
        mat("P_Base_02", [], (20, 20, 20, 255)),
        mat("P_Equip_00", ["Btn01_74x74^s"], (40, 90, 150, 230)),
        mat("Window_01LT", ["Nt_CursorS_01"], (255, 252, 198, 0)),
        mat("T_Num_00", [], (255, 255, 255, 255)),
        mat("T_Num_01", [], (250, 240, 200, 255)),
        mat("P_CategoryIcon_00", ["IconWeapon_72x72^s"], (236, 228, 200, 255)),
        mat("P_HeartMark_00", ["Nt_HeartMark_00^d"], (64, 3, 3, 255)),
        mat("W_ParamBase_00LT", ["IconBtnParamBase_00^t"], (0, 0, 0, 200)),
        mat("P_NumberIcon_00", ["Nt_NumberIcon_01^s"], (255, 250, 230, 255)),
    ], [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pic1", "P_Base_00", (0, 0), (148.0, 148.0), (1, 1), 255),
        ("prt1", "Pa_SpIcon_00", (-52.3, 51.7), (40, 40), (1, 1), 255),
        ("pic1", "P_HeartMark_00", (50.5, 50.25), (28, 24), (0.9, 0.9), 255),
        ("txt1", "T_Kakeru_00", (-40, -56), (18, 24), (1, 1), 255, {"material": "T_Num_00", "text": "x"}),
        ("txt1", "T_ItemNum_00", (-22.5, -56), (50, 30), (1, 1), 255, {"material": "T_Num_00"}),
        ("pan1", "N_Param_00", (12.0, -50.0), (0, 0), (1.25, 0.8), 255), ("pas1",),
        ("pan1", "N_ParamInvalid_00", (3, 3), (0, 0), (2, 2), 255),
        ("pae1",),
        ("ali1", "A_Param_00", (1.5, -0.5), (60, 20), (1, 1), 255),
        ("pas1",),
        ("wnd1", "W_ParamBase_00", (8.0, 2.0), (62.5, 26.0), (1, 1), 150),
        ("txt1", "T_Num_01", (10.2, 0.3), (44, 25.6), (1.1, 1.0), 255,
         {"material": "T_Num_01", "top": (255, 200, 100, 230), "fontSize": (21.6, 24.0), "tilt": 12.5, "position": 0}),
        ("pic1", "P_NumberIcon_00", (30, 16), (24, 24), (0.75, 0.75), 255),
        ("pae1",),
        ("pae1",),
    ])
    L["PaPauseIconCapture_00"] = ([], [("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
                                       ("pic1", "P_IconEdge_00", (0, 4), (112.0, 112.0), (1, 1), 255), ("pae1",)])
    L["PaBonusIcon_00"] = ([mat("P_Icon_00", ["BonusIcon72_AttackCook_00^w"], (255, 255, 255, 255))], [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pic1", "P_Icon_00", (0, 0), (36.6, 36.6), (1, 1), 255), ("pae1",)])
    L["PaPauseInfoParam_04"] = ([mat("P_Icon_00", ["Nt_HeartNew_00^f"], (235, 50, 50, 255)),
                                 mat("P_IconInv_00", ["Nt_HeartNew_00^f"], (90, 90, 90, 160))], [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pic1", "P_Icon_00", (0, 0), (36, 32), (0.95, 0.95), 255),
        ("pic1", "P_Icon_01", (38.4, 0), (36, 32), (0.95, 0.95), 255), ("pae1",)])
    L["PaPauseInfoParamCook_00"] = ([mat("P_ExHeart_00", ["Nt_HeartNew_00^f"], (250, 220, 60, 255))], [
        ("pan1", "N_Cook_00", (5, 0), (0, 0), (0.9, 0.9), 255), ("pas1",),
        ("pic1", "P_ExHeart_00", (160, 0), (36, 32), (1, 1), 255), ("pae1",)])
    L["PaPauseStar_00"] = ([mat("P_Star_00", ["Nt_StarIcon_00^d"], (250, 230, 80, 255))], [
        ("pic1", "P_Star_00", (0, 0), (24, 24), (1, 1), 255),
        ("pic1", "P_Star_01", (27.3, 0), (24, 24), (1, 1), 255)])
    L["PaBonusStatus_00"] = ([mat("T_Time_00", [], (230, 230, 220, 255))], [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pan1", "N_SpIconSize_00", (0, 0), (0, 0), (0.8, 0.8), 255), ("pas1",),
        ("prt1", "Pa_SpIcon_00", (0, 0), (36, 36), (0.75, 0.75), 255),
        ("pan1", "N_On2_00", (10, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("prt1", "Pa_SpIcon_01", (22.2, 0), (36, 36), (1, 1), 255), ("pae1",),
        ("pan1", "N_On3_00", (41.1, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("prt1", "Pa_SpIcon_02", (22.2, 0), (36, 36), (1, 1), 255), ("pae1",),
        ("pae1",),
        ("txt1", "T_Time_00", (90, 0), (60, 24), (1, 1), 255),
        ("pae1",)])
    L["PaHeartGaugeChildGauge_00"] = ([mat("P_Pinch_00", [], (255, 60, 40, 255)),
                                       mat("P_HeartNormal_00", ["HeartW_00^s"], (230, 40, 40, 255)),
                                       mat("P_HeartExtra_00", ["HeartW_00^s"], (250, 210, 50, 255)),
                                       mat("P_Base_00", ["HeartW_00^s"], (10, 10, 10, 200))], [])
    L["PaHeartGaugeChildBreak_00"] = ([mat("P_BreakHeart_00", ["HeartBreakW_00^s"], (150, 60, 200, 255))], [])
    L["PaStaminaGauge_00"] = ([mat("P_GaugeMain_00", ["Stamina_00^s"], (80, 220, 90, 255))], [])
    L["PaMapIconPlayer_00"] = ([mat("P_IconSh_00", ["PlayerIconSh_00^s"], (0, 0, 0, 140)),
                                mat("P_Icon_01", ["PlayerIcon_00^s"], (255, 250, 210, 255))], [])
    icon3 = lambda a, b, c: [mat("P_Sh_00", ["MapIconSh_00^s"], (0, 0, 0, 150)),
                             mat(a, ["MapIconBase_00^s"]), mat(b, [c])]
    L["PaMapIconDungeon_00"] = (icon3("P_Icon_01", "P_Icon_00", "MapIconMark_00^s"), [])
    L["PaMapIconTower_00"] = ([mat("P_Sh_00", ["MapIconSh_00^s"], (0, 0, 0, 150)),
                               mat("P_IconB_00", ["MapIconTowerB_00^s"]), mat("P_IconT_00", ["MapIconTowerT_00^s"])], [])
    L["PaMapIconDungeonCheckPoint_00"] = ([mat("P_Sh_00", ["MapIconSh_00^s"], (0, 0, 0, 120)),
                                           mat("P_Icon_00", ["MapIconCheckPoint_00^s"])], [])
    L["PaMapIconCave_00"] = ([mat("P_Stamp_00", ["MapIconCave_00^s"])], [])
    L["PaMapIconDragonTears_00"] = ([mat("P_BtnSh_00", ["MapIconSh_00^s"], (0, 0, 0, 100)),
                                     mat("P_BtnIcon_00", ["MapIconDragonTears_00^s"])], [])
    L["PaMapIconBuilding_00"] = ([mat("P_IconSh_00", ["MapIconSh_00^s"], (0, 0, 0, 130)),
                                  mat("P_Icon_00", ["MapIconBuildingVillage_58x58^w"], (200, 180, 120, 255))], [])
    L["PaMapIconLabo_00"] = ([mat("P_Sh_00", ["MapIconSh_00^s"]), mat("P_Icon_00", ["MapIconLabo_00^s"])], [])
    L["PaMapIconStartPoint_00"] = ([mat("P_BtnSh_00", ["MapIconSh_00^s"]), mat("P_BtnIcon_00", ["MapIconMark_00^s"])], [])
    L["PaMapIconKorok_00"] = ([mat("P_Korok_00", ["MapIconKorok_00^s"], (120, 220, 80, 255))], [])
    L["PaMapIconSage_00"] = ([mat("P_Icon_00", ["MapIconSage_00^s"])], [])
    # P_Icon_01 without a texture: theme.py leaves that layer out
    L["PaMapIconWarpMarker_00"] = ([mat("P_Sh_00", ["MapIconSh_00^s"], (0, 0, 0, 140)), mat("P_Icon_01"),
                                    mat("P_Icon_00", ["MapIconWarp_00^s"])], [])
    L["PaAppMapPinBtn_00"] = ([mat("P_IconMain_00", ["Nt_MapPinNew1FL_00"], (255, 255, 255, 255)),
                               mat("P_IconSh_00", ["Nt_MapPinNewSh1_00"], (255, 255, 255, 200))], [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pan1", "N_IsCurrent_00", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        pic("P_IconSh_00", 60, 1.0, 190), pic("P_IconMain_00", 40, 0.9, 240), ("pae1",), ("pae1",)])
    L["PaMapIconStamp_00"] = ([mat("P_Stamp_00", ["MapIconWeapon_72x72^w"], (255, 240, 220, 255))],
                              [pic("P_Stamp_00", 44, 1.0, 255)])
    L["PaMapIconDead_00"] = ([mat("P_Icon_00", ["MapIconDead_64x64"], (230, 30, 30, 255))], [pic("P_Icon_00", 40, 1.0)])
    L["PaMapIconChallenge_00"] = ([mat("P_Icon_00", ["MapIconChallenge_00^s"], (255, 200, 80, 255)),
                                   mat("P_Sh_00", ["MapIconChallengeSh_00^s"], (0, 0, 0, 150))],
                                  [pic("P_Icon_00", 30, 1.0), pic("P_Sh_00", 46, 1.0, 240)])
    return L


def animations():
    A = {}
    step = lambda *kv: [(f, v) for f, v in kv]
    color_anim = lambda mats, big: (st.bflan([
        (mats[0], [("FLMC", [(4, 1, step((0, 90), (1, 160), (2, 250))), (5, 1, step((0, 90), (2, 220))),
                             (6, 2, [(0, 120.0), (2, 60.0)]), (0, 1, step((2, 30)))])]),
        (mats[1], [("FLMC", [(4, 1, step((0, 60), (2, 240))), (7, 2, [(0, 128.0), (2, 255.0)])])]),
        ("P_Sh_00", [("FLMC", [(7, 2, [(0, 100.0), (1, 140.0), (2, 180.0)])])]),
    ], (), big), big)
    A["PaMapIconDungeon_00_Color"] = color_anim(("P_Icon_00", "P_Icon_01"), False)
    A["PaMapIconTower_00_Color"] = color_anim(("P_IconT_00", "P_IconB_00"), True)
    files = ["Dummy^r"] + BONUS
    keys = [(float(i), 1 + i) for i in range(len(BONUS))] + [(3.0, 1), (25.0, 2)]   # repeats: the first frame wins
    A["PaBonusIcon_00_Pattern"] = (st.bflan([
        ("P_Icon_00", [("FLTP", keys[::-1]),
                       ("FLMC", [(4, 2, [(0, 40.0), (18, 250.0)]), (5, 2, [(0, 250.0), (18, 30.0)]),
                                 (6, 1, step((0, 200), (10, 120))), (1, 2, [(0, 0.0), (18, 60.0)])])])], files), False)
    A["PaIconBtn_01_ParamType"] = (st.bflan([
        ("P_NumberIcon_00", [("FLTP", [(0.0, 0), (1.0, 4), (2.0, 1), (3.0, 2), (4.0, 3), (4.0, 3)])])],
        ["Dummy^r", "Nt_NumberIcon_02^s", "Nt_NumberIcon_03^s", "Nt_NumberIcon_05^s", "Nt_NumberIcon_01^s"], True), True)
    pin_files = PIN_PICS + PIN_SHADOWS
    A["PaAppMapPinBtn_00_Pattern"] = (st.bflan([
        ("P_IconMain_00", [("FLTP", [(float(n), n) for n in (5, 0, 1, 2, 3, 4)]),
                           ("FLMC", [(4, 1, step((0, 250), (1, 60), (2, 250), (3, 70), (4, 170), (5, 120))),
                                     (5, 1, step((0, 110), (1, 120), (2, 190), (3, 220), (4, 90), (5, 210))),
                                     (6, 1, step((0, 90), (1, 250), (2, 50), (3, 90), (4, 240), (5, 250)))])]),
        ("P_IconSh_00", [("FLTP", [(0.0, 6), (2.0, 7), (4.5, 8)])]),
    ], pin_files), False)
    A["PaMapIconStamp_00_Pattern"] = (st.bflan([
        ("P_Stamp_00", [("FLTP", [(float(n), n) for n in range(10)] + [(9.0, 9)])])], STAMP_PICS, True), True)
    return A


def break_inputs(L, A, T, fonts):
    """Pieces missing or unusable: a layout, a material, a pane, textures, a pattern frame, a
    material without a texture, a transparent material, a text box, a font."""
    del L["PaMapIconKorok_00"]
    L["PaMapIconSage_00"] = ([mat("P_Other_00", ["MapIconSage_00^s"])], [])
    L["PaMapIconDead_00"] = (L["PaMapIconDead_00"][0], [])
    mats, panes = L["PaIconBtn_01"]
    L["PaIconBtn_01"] = ([mat(m[0], [], m[2], m[1]) if m[0] == "P_HeartMark_00" else m for m in mats],
                         [p for p in panes if len(p) < 2 or p[1] != "T_ItemNum_00"])
    L["PaHeartGaugeChildGauge_00"] = ([mat(m[0], [], m[2], m[1]) if m[0] == "P_HeartExtra_00" else m
                                       for m in L["PaHeartGaugeChildGauge_00"][0]], [])
    L["PaStaminaGauge_00"] = ([mat("P_GaugeMain_00", ["Stamina_00^s"], (80, 220, 90, 0))], [])
    # the pins' pattern without the shadow pane (each pin a problem; a missing animation of
    # markers() would fail the whole part, as in theme.py)
    A["PaAppMapPinBtn_00_Pattern"] = (st.bflan([
        ("P_IconMain_00", [("FLTP", [(float(n), n) for n in range(6)])])], PIN_PICS), False)
    files = ["Dummy^r"] + BONUS
    A["PaBonusIcon_00_Pattern"] = (st.bflan([
        ("P_Icon_00", [("FLTP", [(float(i), 1 + i) for i in range(len(BONUS) - 2)])])], files), False)
    T[:] = [t for t in T if t[0] not in ("Nt_ClockIcon_00^s", "MapTabIcon_Cave^s")]
    del fonts["scft/Nin-ZeldaGlyphs-v2-Deco.bfotf"]


def otf(family, pid=3, odd=False):
    """An OpenType-like font: the "OTTO" header, a dummy table and a name table (or none)."""
    names = []
    if family is not None:
        s = family.encode("utf-16-be") + (b"\x00" if odd else b"")
        names = [(pid, 1, 0x409, 16, s), (pid, 1, 0x409, 1, s)]
    strings, recs = b"", []
    for p, e, lang, nid, s in names:
        recs.append(struct.pack(">6H", p, e, lang, nid, len(s), len(strings)))
        strings += s
    name = struct.pack(">HHH", 0, len(recs), 6 + 12 * len(recs)) + b"".join(recs) + strings
    head = b"OTTO" + struct.pack(">HHHH", 2, 32, 1, 0)
    dummy = b"made-up glyph data " * 7
    off_d = 12 + 32
    off_n = off_d + len(dummy)
    tables = struct.pack(">4sIII", b"CFF ", 0, off_d, len(dummy)) + struct.pack(">4sIII", b"name", 0, off_n, len(name))
    return head + tables + dummy + name


def write(w, formats, pools):
    import importlib
    fonts_mod = importlib.import_module("jinx_companion_assets.fonts")
    broken = os.environ.get("SYNTHETIC_THEME_BROKEN") == "1"
    L, A, T = layouts(), animations(), texture_list(pools)
    fonts = {"scft/ninP_RodinNTLG-M_DH_003_subset.bfotf": fonts_mod.obfuscate(otf("Made-up Rodin M"), 0x5EED1234),
             "scft/ninP_RodinNTLG-B_DH_003_subset.bfotf": fonts_mod.obfuscate(otf("Mädé-up Rödin B \U0001F600", odd=True), 0x1234ABCD),
             "scft/Nin-ZeldaGlyphs-v2-Deco.bfotf": fonts_mod.obfuscate(otf("No family", pid=1), 0x0BADF00D),
             "scft/Other.bfotf": b"not a font"}
    if broken:
        break_inputs(L, A, T, fonts)
    big = {"PaMapIconBuilding_00", "PaBonusStatus_00", "PaAppMapPinBtn_00"}
    files = {}
    for name, (mats, panes) in L.items():
        files["blyt/%s.bflyt" % name] = st.bflyt(name, mats, panes, name in big)
    for name, (data, _big) in A.items():
        files["anim/%s.bflan" % name] = data
    files["timg/__Combined.bntx"] = st.bntx(T)
    w.zs(COMMON, formats.sarc_build(files))
    w.zs(FONT_ARC, formats.sarc_build(fonts))
