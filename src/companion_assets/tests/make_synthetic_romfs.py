#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes a made-up RomFS in the layout of Breath of the Wild's map files, at the real sizes
(3000 px MapTex_, 840 px MapTex1_, BC1, block-linear), so the C++ builder can be compared with the
Python one (jinx_companion_assets) on the same input. Nothing here comes from the game: every picture is
a generated pattern, every name invented.

  python3 make_synthetic_romfs.py --companion <companion repo>/tools/assets --out <dir> [--small]
                                  [--icons N]

--small writes 8 px cells instead (fast; for a quick check of the formats only, not for the
pixel comparison of the real sizes). The theme part's inputs (Layout/Common.sblarc, the fonts) come
from synthetic_theme.py; --theme-broken leaves pieces of them out, for the problem messages. Needs
numpy.

Besides the map it writes what the parts icons, items, points and recipes read (items.py etc.):
N item icons in UI/StockItem (144 px, BC1/BC3/BC4/BC5/BC7/RGBA8/R8, block-linear and pitch,
dye colors, a broken file), Actor/ActorInfo.product.sbyml, Cooking/CookData.sbyml,
GameData/gamedata.ssarc, Map/MainField/Static.smubin and the ActorType/*.msbt,
StaticMsg/CookEffect.msbt and LocationMarker.msbt messages, with the corner cases the Python
handles (first message file wins, names to strip, non-ASCII sorting, repeated ids, int and
missing positions, hashes nobody knows, recipes to drop and to merge).
"""
import argparse
import os
import sys

import numpy as np

COLS = "ZABCDEFGHIJK"


def swizzle(lin, wu, hu, bpu, bh):
    """Linear rows (hu x wu*bpu bytes) -> Tegra block-linear, the inverse of bntx.deswizzle."""
    pitch = wu * bpu
    gobs_x = (pitch + 63) // 64
    gob_rows = 8 * bh
    total = ((hu + gob_rows - 1) // gob_rows) * 512 * bh * gobs_x
    y = np.arange(hu)
    r = y % 8
    row = (y // gob_rows) * 512 * bh * gobs_x + ((y % gob_rows) // 8) * 512 + (r // 2) * 64 + (r % 2) * 16
    xb = np.arange(pitch)
    col = (xb // 64) * 512 * bh + ((xb % 64) // 32) * 256 + ((xb % 32) // 16) * 32 + xb % 16
    out = np.zeros(total, np.uint8)
    out[(row[:, None] + col[None, :]).ravel()] = np.frombuffer(lin, np.uint8)
    return out.tobytes()


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def cell_blocks(px, seed, dark, owner, show):
    """BC1 blocks (linear rows) of a px x px picture. owner(bx, by) -> tower of that block; the
    blocks of towers in `show` get the bright look, the others the dark one. A few blocks use the
    three-color mode with transparent pixels."""
    n = px // 4
    by, bx = np.mgrid[0:n, 0:n]
    q = 16  # colors change every 16 blocks, so the Python decoder's block cache works
    base_r = ((bx // q) * 37 + seed * 11) % 256
    base_g = ((by // q) * 53 + seed * 7) % 256
    base_b = (((bx + by) // q) * 29 + seed * 3) % 256
    own = owner(bx, by)
    lit = np.isin(own, list(show)) if show else np.zeros_like(own, bool)
    if dark:
        lit[:] = False
    r = np.where(lit, base_r, 20 + base_r // 8)
    g = np.where(lit, base_g, 30 + base_g // 8)
    b = np.where(lit, base_b, 60 + base_b // 8)
    c0 = rgb565(r.astype(np.int64), g.astype(np.int64), b.astype(np.int64))
    c1 = rgb565((r // 2).astype(np.int64), (g // 2).astype(np.int64), (b // 2).astype(np.int64))
    c0 = np.maximum(c0, c1 + 1).clip(0, 0xFFFF)
    pattern = ((bx * 7 + by * 13) % 8).astype(np.uint32)
    patterns = np.array([0x00000000, 0x55555555, 0xAAAAAAAA, 0xFFFFFFFF, 0x1B1B1B1B, 0xE4E4E4E4,
                         0x0F0FF0F0, 0x33CC33CC], np.uint32)
    bits = patterns[pattern]
    # a sprinkle of three-color blocks (c0 <= c1) whose index 3 is transparent
    trans = ((bx * 31 + by * 17 + seed) % 97) == 0
    c0t, c1t = np.where(trans, c1, c0), np.where(trans, c0, c1)
    bits = np.where(trans, np.uint32(0xFF00FF00), bits)
    blk = np.zeros((n, n, 8), np.uint8)
    blk[..., 0] = c0t & 0xFF
    blk[..., 1] = c0t >> 8
    blk[..., 2] = c1t & 0xFF
    blk[..., 3] = c1t >> 8
    for i in range(4):
        blk[..., 4 + i] = (bits >> (8 * i)) & 0xFF
    return blk.tobytes(), n


def crc(name):
    import zlib
    return zlib.crc32(name.encode()) & 0xFFFFFFFF


# (format, bytes per unit, block?) of the icon textures
ICON_FORMATS = [(0x2006, 16, True), (0x2001, 16, True), (0x1C01, 16, True), (0x1A01, 8, True),
                (0x0B01, 4, False), (0x0B06, 4, False), (0x1D01, 8, True), (0x1E01, 16, True),
                (0x0201, 1, False)]


def icon_texture(synth, rng, i, w, h):
    """A made-up BNTX of a w x h icon in one of ICON_FORMATS, block-linear or pitch."""
    fmt, bpu, block = ICON_FORMATS[i % len(ICON_FORMATS)]
    uw, uh = ((w + 3) // 4, (h + 3) // 4) if block else (w, h)
    lin = rng.integers(0, 256, uw * uh * bpu, dtype=np.uint8)
    if fmt >> 8 == 0x20:
        lin[0::16] |= 1 << (i % 7)  # BC7 mode bits: never the reserved mode 8
    if not block:
        # smooth plain pictures with some transparency (resize weighs color by alpha)
        y, x = np.mgrid[0:h, 0:w]
        px = np.stack([(x * 7 + i) % 256, (y * 5 + i) % 256, ((x ^ y) * 3) % 256,
                       np.where((x + y + i) % 11 == 0, 0, np.where((x * y) % 5 == 0, 128, 255))],
                      -1).astype(np.uint8)
        lin = px[..., :bpu].reshape(-1) if bpu < 4 else px.reshape(-1)
    comp = [0x05040302, 0x05040302, 0x01040302, 0x05020202][i % 4] if fmt >> 8 in (0x0B, 0x20, 0x1C) \
        else 0x05040302
    if i % 5 == 1:  # pitch (linear): rows padded to 32 bytes
        pitch = (uw * bpu + 31) // 32 * 32
        rows = lin.reshape(uh, uw * bpu)
        data = np.zeros((uh, pitch), np.uint8)
        data[:, :uw * bpu] = rows
        return synth.bntx_raw("icon", w, h, fmt, data.tobytes(), tile_mode=1, comp_sel=comp)
    bh_log2 = [2, 3, 4, 1][i % 4]
    return synth.bntx_raw("icon", w, h, fmt, swizzle(lin.tobytes(), uw, uh, bpu, 1 << bh_log2),
                          tile_mode=0, layout=bh_log2, comp_sel=comp)


def write_item_data(root, packed, messages, location_names, n_icons, formats, msbt, synth):
    """The made-up inputs of the parts icons, items, points and recipes (see the docstring)."""
    rng = np.random.default_rng(1234)
    stock = []
    actors = []
    actor_names = {}   # ActorType/<file>.msbt -> {label: text}
    effects = [("LifeMaxUp", "Hearty"), ("ResistHot", "Chilly"), ("ResistCold", "Spicy"),
               ("ResistElectric", "Electro"), ("Fireproof", "Fireproof"), ("AttackUp", "Mighty"),
               ("DefenseUp", "Tough"), ("Quietness", "Sneaky"), ("AllSpeed", "Hasty"),
               ("GutsRecover", "Energizing"), ("ExGutsMaxUp", "")]
    cure = ["AttackUp", "DefenseUp", "ResistCold", "ResistHot", "ResistElectric", "Fireproof",
            "MovingSpeed", "Quietness", "GutsRecover", "ExGutsMaxUp", "LifeMaxUp", "None", "Odd"]
    tags = ["CookFruit", "CookMeat", "CookFish", "CookPlant", "CookMushroom", "CookInsect",
            "CookEnemy", "CookOre", "CanStack", "CookSpice"]
    fancy = ["apple Syn", "Banana Syn", "\u00c9clair Syn", "zest Syn", "\u0130nce Syn",
             "\u03a9mega Syn", "\u00e9clat Syn", "Zebra Syn", "  Padded Syn  ", "\u3000Wide Syn\u3000",
             "\u00df Syn", "\u0414\u0443\u0431 Syn"]

    def name_for(i):
        return fancy[i % len(fancy)] + " %d" % i if i % 6 == 0 else "Syn Item %03d" % i

    # Ingredients, materials, weapons, armor, dishes: one icon each (some with dye colors)
    kinds = ["Item_Syn_Fruit", "Item_Syn_Meat", "Item_Syn_Fish", "Item_Syn_Plant", "Item_Syn_Shroom",
             "Animal_Syn_Insect", "Item_Syn_Enemy", "Item_Syn_Ore", "Weapon_Syn_Sword",
             "Weapon_Syn_Bow", "Weapon_Syn_Shield", "Armor_Syn_Head", "Item_Cook_Syn", "Obj_Syn_Key"]
    files = ["ActorType/ArmorHead.msbt", "ActorType/Item.msbt", "ActorType/WeaponBow.msbt",
             "ActorType/CookResult.msbt", "ActorType/Zzz_Late.msbt"]
    names_by_actor = {}
    count = max(16, n_icons - 2 - len(effects))
    for i in range(count):
        kind = kinds[i % len(kinds)]
        name = "%s_%03d" % (kind, i)
        icon = name + (".%02d" % (i % 3) if kind == "Armor_Syn_Head" and i % 3 else "")
        stock.append(icon)
        a = {"name": name, "tags": {}}
        if kind.startswith("Weapon"):
            a["profile"] = {"Weapon_Syn_Sword": "WeaponSmallSword", "Weapon_Syn_Bow": "WeaponBow",
                            "Weapon_Syn_Shield": "WeaponShield"}[kind]
            a["attackPower"] = (i * 7) % 60 if i % 17 else 12.5
            if kind == "Weapon_Syn_Shield":
                a["weaponCommonGuardPower"] = (i * 3) % 40
            if kind == "Weapon_Syn_Bow":
                a.update({"bowIsLeadShot": i % 4 == 0, "bowLeadShotNum": [3, 4, 2, 5][i % 4],
                          "bowIsRapidFire": i % 4 == 1, "bowRapidFireNum": [5, 3, 0, 2][i % 4]})
        elif kind == "Armor_Syn_Head":
            a["profile"] = "ArmorHead"
            a["armorDefenceAddLevel"] = i % 5
        elif kind == "Item_Cook_Syn":
            a["profile"] = "CookResult"
        else:
            a["profile"] = "Item"
            t = tags[kinds.index(kind)] if kinds.index(kind) < 8 else None
            if t:
                a["tags"]["tag%08x" % crc(t)] = crc(t)
            if i % 3 == 0:
                a["tags"]["tag%08x" % crc("CanStack")] = crc("CanStack")
            if i % 10 == 0:
                a["tags"]["tag%08x" % crc("CookSpice")] = crc("CookSpice")
            if i % 13 == 0:
                a["tags"]["tagOther"] = crc("CookOre")  # a second group
            a.update({"cureItemHitPointRecover": i % 9, "cureItemEffectType": cure[i % len(cure)],
                      "cureItemEffectLevel": (i // 3) % 4})
        actors.append(a)
        if i % 23 != 7:  # some items have no name
            label_file = files[i % len(files)]
            text = name_for(i) if i % 31 != 5 else "   "  # a blank name is no name
            actor_names.setdefault(label_file, {})[name + "_Name"] = text
            names_by_actor[name] = text
            if i % 2 == 0:
                actor_names[label_file][name + "_Desc"] = "A made-up thing.\nLine two of %d." % i
        if i % 29 == 4:
            # the same actor named again in a later file: the first file wins
            actor_names.setdefault("ActorType/Zzz_Late.msbt", {})[name + "_Name"] = "Late %d" % i
    # a name without an icon, and an actor listed twice (the later entry is a dict overwrite)
    actor_names["ActorType/Item.msbt"]["Item_Syn_NoIcon_Name"] = "No Icon"
    actors.append(dict(actors[1], cureItemHitPointRecover=99))
    # the elixir and its pictures per effect, and a broken icon file
    stock.append("Item_Cook_C_17")
    actors.append({"name": "Item_Cook_C_17", "profile": "CookResult", "tags": {}})
    actor_names["ActorType/CookResult.msbt"]["Item_Cook_C_17_Name"] = "Elixir"
    actor_names["ActorType/CookResult.msbt"]["Item_Cook_C_17_BaseName"] = " Elixir "
    for k, (game, adj) in enumerate(effects):
        if k % 4 != 3:
            stock.append("Item_Cook_C_17_" + game)
    for icon_index, icon in enumerate(stock):
        w, h = (144, 144) if icon_index % 50 else ((100, 100) if icon_index % 100 else (144, 72))
        tex = icon_texture(synth, rng, icon_index, w, h)
        synth.write(os.path.join(root, "UI/StockItem/%s.sbitemico" % icon),
                    formats.yaz0_compress_stored(b"FRES" + bytes(28) + tex))
    synth.write(os.path.join(root, "UI/StockItem/Item_Syn_Broken.sbitemico"), b"not a texture")
    synth.write(os.path.join(root, "UI/StockItem/readme.txt"), b"not an icon")

    info = {"Actors": actors, "Hashes": [crc(a["name"]) for a in actors]}
    synth.write(os.path.join(root, "Actor/ActorInfo.product.sbyml"),
                formats.yaz0_compress_stored(formats.byml_build(info)))

    # The cooking table: recipes of named and unnamed dishes, groups and ingredients
    dishes = [a["name"] for a in actors if a["name"].startswith("Item_Cook_Syn")]
    ingr = [a["name"] for a in actors if a.get("profile") == "Item"]
    recipes, singles = [], []
    for j, d in enumerate(dishes):
        r = {"Recipe": crc(d)}
        if j % 4 == 0:
            r["Tags"] = [[crc(tags[j % 8])], [crc(tags[(j + 1) % 8]), 12345]]
        elif j % 4 == 1:
            r["Actors"] = [[crc(ingr[j % len(ingr)]), crc(ingr[(j * 3) % len(ingr)])], crc(ingr[(j * 5) % len(ingr)])]
            r["Tags"] = [[crc(tags[j % 8])]]
            r["HB"] = j % 5
        elif j % 4 == 2:
            r["Actors"] = [[crc(ingr[(j + k) % len(ingr)])] for k in range(6 if j % 8 == 2 else 3)]
        else:
            r["Actors"] = [[crc("Item_Syn_Unknown")]]  # nothing the inventory holds
        recipes.append(r)
        if j % 3 == 0:
            singles.append({"Recipe": crc(d), "Tags": [crc(tags[j % 8])], "Num": 1})
        if j % 5 == 0:
            singles.append({"Recipe": crc(d), "Actors": [crc(ingr[j % len(ingr)]), crc(ingr[(j + 2) % len(ingr)])],
                            "Num": 1, "HB": 2})
    recipes.append({"Recipe": crc("Item_Cook_Unnamed"), "Actors": [[crc(ingr[0])]]})
    recipes.append({"Recipe": crc(dishes[0]), "Tags": [[crc(tags[0])], [crc(tags[1]), 12345]]})  # repeated
    singles.append({"Recipe": crc(dishes[0]), "Tags": [[crc(tags[0])], [crc(tags[1]), 12345]], "Num": 1})
    cook = {"Recipes": recipes, "SingleRecipes": singles, "System": {"LRMR": 1.8, "SSAE": 1}}
    packed["Cooking/CookData.sbyml"] = formats.yaz0_compress_stored(formats.byml_build(cook))

    # Messages: actor names, cooking effects
    eff = {}
    for k, (game, adj) in enumerate(effects):
        eff[game + "_Name"] = adj if k % 3 else " %s " % adj
        eff[game + "_Desc"] = "Gives %s.\nSecond line." % game
        if k % 2:
            eff[game + "_Desc_02"] = "More %s." % game
        if k % 5 == 0:
            eff[game + "_Desc_03"] = "  "
        eff[game + "_MedicineDesc"] = "An elixir of %s." % game
        if k % 3 == 0:
            eff[game + "_MedicineDesc_03"] = "Strong elixir of %s." % game
    for f, labels in actor_names.items():
        messages[f] = msbt.build(labels)
    messages["StaticMsg/CookEffect.msbt"] = msbt.build(eff)

    # Map markers and the save-flag names
    icons = ["Dungeon", "Tower", "Hatago", "Village", "RemainsWind", "RemainsWater", "RemainsFire",
             "RemainsElectric", "Labo", "StartPoint", "CheckPoint", "Castle", "ShopYorozu", "Dummy"]
    markers, flags_bool, flags_s32 = [], [], []
    for i in range(320):
        icon = icons[i % len(icons)] if i < 300 else "Dungeon"
        if icon == "Dungeon":
            mid = "Dungeon%03d" % (i // len(icons)) if i < 300 else "Dungeon%03d" % (i - 200)
        elif icon == "Tower":
            mid = "Tower%02d" % (i // len(icons) + 1)
        elif icon == "ShopYorozu":
            mid = None
        else:
            mid = "%s_Syn_%d" % (icon, i // len(icons) % 9)  # repeats: "<id>@<warp or count>"
        m = {"Icon": icon, "SaveFlag": "Location_%s" % (mid or "Shop%d" % i)}
        if mid is not None:
            m["MessageID"] = mid if i % 41 != 9 else ""
        if i % 37 != 3:
            t = {"X": -5990.0 + (i * 371.337) % 11980, "Y": (i * 13.125) % 400, "Z": -4990.0 + (i * 211.915) % 9980}
            if i % 19 == 0:
                t["X"] = int(t["X"])  # an int stays an int
            if i % 23 == 0:
                del t["Y"]
            if i % 47 == 0:
                t["Z"] = 0.125 + i  # a half to round
            m["Translate"] = t
        if icon in ("Dungeon", "Tower", "Hatago") and i % 5:
            m["WarpDestPosName"] = "StartPos_%s_%d" % (mid, i) if i % 7 else ""
            if i % 3:
                m["WarpDestMapName"] = "MainField/%s-%d" % (COLS[i % 12], i % 10)
        markers.append(m)
        if mid and i % 4 != 2:
            flags_s32.append({"DataName": m["SaveFlag"], "InitValue": 0})
        if mid and i % 3 == 0:
            flags_bool.append({"DataName": "Open_" + mid})
        if mid and i % 5 == 0:
            flags_bool.append({"DataName": "Clear_" + mid})
        if mid and i % 7 == 0:
            flags_bool.append({"DataName": "Enter_" + mid})
        if mid and mid.startswith("Tower") and i % 2 == 0:
            flags_bool.append({"DataName": "MapTower_" + mid[5:]})
        location_names[mid or ""] = None
    for i, mid in enumerate(sorted(k for k in location_names if k and location_names[k] is None)):
        if i % 6 != 5:
            location_names[mid] = "Marker %d" % i + (" \u00e9t\u00e9" if i % 4 == 0 else "")
    for k in [k for k, v in location_names.items() if v is None]:
        del location_names[k]
    flags_bool.append({"DataName": "IsGet_Obj_WarpDLC"})
    flags_bool.append({"DataName": 17})  # not a name
    packed["Map/MainField/Static.smubin"] = formats.yaz0_compress_stored(
        formats.byml_build({"LocationMarker": markers, "StartPos": []}))
    gamedata = {
        "/bool_data_0.bgdata": formats.byml_build({"bool_data": flags_bool}),
        "/s32_data_0.bgdata": formats.byml_build({"s32_data": flags_s32}),
        "/vector3f_data_0.bgdata": formats.yaz0_compress_stored(formats.byml_build(
            {"vector3f_data": [{"DataName": "WarpDLC_DestPos"}, 5, "x"], "Other": None, "More": {"DataName": "Nope"}})),
    }
    packed["GameData/gamedata.ssarc"] = formats.yaz0_compress_stored(formats.sarc_build(gamedata))
    print("item data: %d icons, %d actors, %d recipes, %d markers" %
          (len(stock), len(actors), len(recipes) + len(singles), len(markers)), flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--companion", required=True, help="the companion repo's tools/assets")
    ap.add_argument("--out", required=True)
    ap.add_argument("--small", action="store_true")
    ap.add_argument("--icons", type=int, default=1000, help="item icons to write (default 1000)")
    ap.add_argument("--theme-broken", action="store_true", help="theme inputs with pieces missing")
    a = ap.parse_args()
    sys.path.insert(0, a.companion)
    from jinx_companion_assets import formats, msbt
    from tests import synth

    root = a.out
    big, small = (8, 8) if a.small else (3000, 840)

    # 15 towers: 5 column groups x 3 row groups; cells on a group border belong to both sides
    cgroups = [(0, 2), (3, 4), (5, 7), (8, 9), (10, 11)]
    rgroups = [(0, 3), (4, 6), (7, 9)]

    def groups(v, gs, border):
        out = [i for i, (lo, hi) in enumerate(gs) if lo <= v <= hi]
        if v in border and out[0] + 1 < len(gs):
            out.append(out[0] + 1)
        return out

    masks, towers_of = {}, {}
    lists = [[] for _ in range(15)]
    for r in range(10):
        for c in range(12):
            ts = [rg * 5 + cg for rg in groups(r, rgroups, (3, 6)) for cg in groups(c, cgroups, (2, 5, 8))]
            name = "%s-%d" % (COLS[c], r)
            towers_of[(c, r)] = ts
            masks[name] = sum(1 << t for t in ts)
            for t in ts:
                lists[t].append(name)
    missing = {(0, 9)}  # a cell without any picture

    def owner_fn(c, r, px):
        n = px // 4
        # split the cell between its towers: left/right, then top/bottom
        cg = np.array(groups(c, cgroups, (2, 5, 8)))
        rg = np.array(groups(r, rgroups, (3, 6)))

        def owner(bx, by):
            return rg[(by * len(rg)) // n] * 5 + cg[(bx * len(cg)) // n]
        return owner, towers_of[(c, r)]

    def write_cell(prefix, px, c, r, suffix, show, dark=False, seed_add=0):
        owner, _ = owner_fn(c, r, px)
        data, n = cell_blocks(px, c * 10 + r + seed_add, dark, owner, show)
        bh = 16 if n >= 128 else 1
        tex = synth.bntx_raw("cell", px, px, 0x1A01, swizzle(data, n, n, 8, bh), tile_mode=0,
                             layout=4 if bh == 16 else 0)
        synth.write(os.path.join(root, "UI/MapTex/MainField/%s%s-%d%s.sbmaptex" % (prefix, COLS[c], r, suffix)),
                    formats.yaz0_compress_stored(b"FRES" + bytes(60) + tex))

    def subsets(mask):
        s = (mask - 1) & mask
        while s:
            yield s
            s = (s - 1) & mask

    for r in range(10):
        for c in range(12):
            if (c, r) in missing:
                continue
            ts = towers_of[(c, r)]
            mask = sum(1 << t for t in ts)
            write_cell("MapTex_", big, c, r, "", set(ts))
            write_cell("MapTex_", big, c, r, "_0", set(), dark=True)
            write_cell("MapTex1_", small, c, r, "", set(ts))
            write_cell("MapTex1_", small, c, r, "_0", set(), dark=True)
            for s in subsets(mask):
                show = {t for t in ts if s >> t & 1}
                write_cell("MapTex1_", small, c, r, "_%d" % s, show)
        print("row %d written" % r, flush=True)

    area = {"List": lists, "Mask": masks}
    locs = []
    names = {}
    for i in range(40):
        mid = "Area%02d" % i
        x = -5900.0 + (i * 293.7) % 11800
        z = -4900.0 + (i * 517.3) % 9800
        entry = {"MessageID": mid if i % 9 else mid + " ", "Translate": {"X": x, "Y": 0.0, "Z": z},
                 "ShowLevel": 1 << (i % 4), "Type": 6 if i % 5 == 0 else 1}
        locs.append(entry)
        if i % 7 != 3:
            names[mid] = "Place %d" % i + (" été" if i % 4 == 0 else "") + (" \U0001F600" if i == 8 else "")
    packed = {
        "UI/MapTex/MainFieldArea.byaml": formats.byml_build(area),
        "Map/MainField/Location.smubin": formats.yaz0_compress_stored(formats.byml_build(locs)),
    }
    messages = {}
    write_item_data(root, packed, messages, names, a.icons, formats, msbt, synth)
    import synthetic_theme  # the theme part's layouts, textures and fonts
    packed["Layout/Common.sblarc"] = synthetic_theme.common_sblarc(formats, a.theme_broken)
    synthetic_theme.write_fonts(root, formats, synth.write, a.theme_broken)
    synth.write(os.path.join(root, "Pack/Bootup.pack"), formats.sarc_build(packed))
    messages["StaticMsg/LocationMarker.msbt"] = msbt.build(names)
    msgs = formats.sarc_build(messages)
    synth.write(os.path.join(root, "Pack/Bootup_USen.pack"),
                formats.sarc_build({"Message/Msg_USen.product.ssarc": formats.yaz0_compress_stored(msgs)}))
    print("done: %s" % root)


if __name__ == "__main__":
    main()
