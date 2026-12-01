#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes a made-up RomFS in the layout of Tears of the Kingdom's files that the asset builder
reads (jinx_companion_assets/totk), so the C++ builder can be compared with the Python one on the same
input. Nothing here comes from the game: every picture is a generated pattern, every name, table
and dictionary invented.

  python3 synthetic_totk.py --companion <companion repo>/tools/assets --out <dir> [--icons N]

What is in it:
- Pack/ZsDic.pack.zs with three made-up dictionaries (one trained by libzstd from made-up samples,
  two raw); every other file is "<name>.zs" compressed with the dictionary its name asks for
  (a few plain files too, which the builders must read as they are).
- UI/Map/MainField: the three layers' pictures at the game's sizes and ASTC block sizes (3000 px
  12x12, 840 px 8x8, 300/135/27 px 4x4; some cells in 10x10, 6x6, 5x5 and sRGB), block-linear,
  made of void-extent blocks (solid colors) mixed with random valid blocks (noise, both dual-plane
  and partitioned modes) and a few HDR void extents and reserved modes (the error color). 15
  made-up regions with borders inside the cells, so cells have one to four letters; a cell with an
  extra letter no region explains; cells with A/B states and nested A_A/A_B states; sky cells
  whose letter count differs from the surface's; sparse cells (most of the map is missing, as
  the builders must handle).
- UI/Map/MainFieldOpenMask/G_OpenMask_NN: each region's mask (RGBA8 or ASTC), a whole number of
  cells wide and high.
- Banc/{Main,Minus}Field LocationArea, Mals/USen.Product.142.sarc (Location, PouchContent and
  CookEffect messages), RSDB PouchActorInfo + Tag (a bit table), the cooking tables, and item icons
  in UI/Tex/Icon (256 px ASTC 4x4 and other formats, a broken one), with the corner cases the
  Python handles (repeated ids, unsafe ids, missing positions, nested positions, zoom words,
  names to strip, non-ASCII names, floats where ints are expected, ...).
- The theme's inputs when tests/synthetic_theme_totk.py is there.

Needs numpy and libzstd (jinx_companion_assets.zstd).
"""
import argparse
import ctypes
import math
import os
import random
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
COLS, ROWS = 12, 10
MASK_PX = 135

# ASTC block sizes by lod (the game's: 12x12 for 3000 px, 8x8 for 840 px, 4x4 below)
LOD_PX = {0: 3000, 1: 840, 2: 300, 3: 135, 4: 27}
LOD_BLOCK = {0: (12, 12), 1: (8, 8), 2: (4, 4), 3: (4, 4), 4: (4, 4)}
ASTC_CODE = {(4, 4): 0x2D, (5, 4): 0x2E, (5, 5): 0x2F, (6, 5): 0x30, (6, 6): 0x31, (8, 5): 0x32,
             (8, 6): 0x33, (8, 8): 0x34, (10, 5): 0x35, (10, 6): 0x36, (10, 8): 0x37,
             (10, 10): 0x38, (12, 10): 0x39, (12, 12): 0x3A}

# Region borders, in cells: 5 column bands x 3 row bands, the borders wavy
XB = [0.0, 2.45, 4.7, 7.35, 9.6, 12.0]
YB = [0.0, 3.55, 6.4, 10.0]


def border_x(i, y):
    if i in (0, len(XB) - 1):
        return XB[i]
    return XB[i] + 0.18 * np.sin(y * 1.3 + i)


def border_y(j, x):
    if j in (0, len(YB) - 1):
        return YB[j]
    return YB[j] + 0.2 * np.cos(x * 0.9 + j)


def region_at(x, y):
    """The region (1..15) at map point (x, y) in cells, or 0 off the map."""
    if not (0 <= x < COLS and 0 <= y < ROWS):
        return 0
    cg = next(i for i in range(5) if x < border_x(i + 1, y))
    rg = next(j for j in range(3) if y < border_y(j + 1, x))
    return rg * 5 + cg + 1


def region_grid(px_per_cell, c0, r0, cw, ch):
    """The region at the centers of the pixels of cells c0..c0+cw-1, r0..r0+ch-1 (an array)."""
    xs = c0 + (np.arange(cw * px_per_cell) + 0.5) / px_per_cell
    ys = r0 + (np.arange(ch * px_per_cell) + 0.5) / px_per_cell
    X, Y = np.meshgrid(xs, ys)
    out = np.zeros(X.shape, np.int32)
    bx = [border_x(i, Y) for i in range(6)]
    by = [border_y(j, X) for j in range(4)]
    cg = np.zeros(X.shape, np.int32)
    rg = np.zeros(X.shape, np.int32)
    for i in range(1, 5):
        cg += (X >= bx[i]).astype(np.int32)
    for j in range(1, 3):
        rg += (Y >= by[j]).astype(np.int32)
    out[:] = rg * 5 + cg + 1
    return out


# ---- ASTC blocks --------------------------------------------------------------------------------

def void_block(r, g, b, a=255, hdr=False):
    lo = 0x1FC | (int(hdr) << 9) | (3 << 10) | (((1 << 52) - 1) << 12)
    hi = (r * 257) | ((g * 257) << 16) | ((b * 257) << 32) | ((a * 257) << 48)
    return (lo | (hi << 64)).to_bytes(16, "little")


class Pools:
    """Random valid-looking ASTC blocks per block size (the Python decoder's own check says they
    do not all decode to the error color), and some reserved-mode blocks."""

    def __init__(self, astc, seed=7):
        self.astc = astc
        self.rng = random.Random(seed)
        self.pools = {}

    def get(self, bw, bh):
        p = self.pools.get((bw, bh))
        if p is None:
            p = []
            while len(p) < 48:
                v = self.rng.getrandbits(128)
                while True:
                    m = self.rng.getrandbits(11)
                    bm = self.astc.block_mode(m)
                    if bm and bm[0] <= bw and bm[1] <= bh:
                        break
                v = (v & ~0x7FF) | m
                if len(p) % 3:
                    v &= ~(0x3 << 11)   # mostly one partition (more endpoint modes decode)
                blk = v.to_bytes(16, "little")
                px = self.astc.decode_block(blk, bw, bh, False)
                if any(q != self.astc.ERROR for q in px):
                    p.append(blk)
            self.pools[(bw, bh)] = p
        return p


def astc_texture(colors, alpha, noise, bw, bh, pools, err=None):
    """Linear blocks of a picture: colors (by, bx, 3) uint8 block colors, alpha (by, bx), noise
    (by, bx) int: 0 none, k > 0 the k-th random block of the pool; err (by, bx) bool: an HDR void
    extent or a reserved block (the error color)."""
    nby, nbx = colors.shape[:2]
    pool = pools.get(bw, bh)
    cache = {}
    out = bytearray(nbx * nby * 16)
    for by in range(nby):
        for bx in range(nbx):
            n = int(noise[by, bx])
            if err is not None and err[by, bx]:
                blk = void_block(0, 0, 0, 255, hdr=True) if (bx + by) % 2 else bytes(16)
            elif n:
                blk = pool[n % len(pool)]
            else:
                key = (int(colors[by, bx, 0]), int(colors[by, bx, 1]), int(colors[by, bx, 2]), int(alpha[by, bx]))
                blk = cache.get(key)
                if blk is None:
                    blk = cache[key] = void_block(*key)
            o = (by * nbx + bx) * 16
            out[o:o + 16] = blk
    return bytes(out)


# ---- the files ----------------------------------------------------------------------------------

class Writer:
    def __init__(self, root, zstd, formats, synth, swizzle):
        self.root, self.zstd, self.formats, self.synth, self.swizzle = root, zstd, formats, synth, swizzle
        self.dicts = None

    def path(self, rel):
        return os.path.join(self.root, *rel.split("/"))

    def plain(self, rel, data):
        self.synth.write(self.path(rel), data)

    def zs(self, rel, data):
        """<rel>.zs compressed with the dictionary the game's loader picks for that name."""
        from jinx_companion_assets.zstd import ZsDic
        name = rel + ".zs"
        self.synth.write(self.path(name), self.zstd.compress(data, 3, self.dicts[ZsDic.dict_for(name)]))

    def bntx_astc(self, name, w, h, lin, bw, bh, srgb=False, log2=4, linear=False):
        code = (ASTC_CODE[(bw, bh)] << 8) | (6 if srgb else 1)
        wu, hu = (w + bw - 1) // bw, (h + bh - 1) // bh
        if linear:
            pitch = (wu * 16 + 31) // 32 * 32
            rows = [lin[y * wu * 16:(y + 1) * wu * 16] + bytes(pitch - wu * 16) for y in range(hu)]
            return self.synth.bntx_raw(name, w, h, code, b"".join(rows), tile_mode=1)
        while log2 > 0 and hu <= (1 << (log2 - 1)) * 8:
            log2 -= 1
        return self.synth.bntx_raw(name, w, h, code, self.swizzle(lin, wu, hu, 16, 1 << log2),
                                   tile_mode=0, layout=log2)

    def bntx_rgba(self, name, w, h, rgba, log2=2):
        return self.synth.bntx_raw(name, w, h, 0x0B01, self.swizzle(rgba, w, h, 4, 1 << log2),
                                   tile_mode=0, layout=log2)


def train_dictionary(samples):
    """A trained zstd dictionary (ZDICT_trainFromBuffer of the system libzstd), or None."""
    from jinx_companion_assets import zstd
    lib = zstd._load()
    try:
        fn = lib.ZDICT_trainFromBuffer
    except AttributeError:
        return None
    fn.restype = ctypes.c_size_t
    fn.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint]
    buf = b"".join(samples)
    sizes = (ctypes.c_size_t * len(samples))(*[len(s) for s in samples])
    cap = 8192
    out = ctypes.create_string_buffer(cap)
    src = ctypes.create_string_buffer(buf, len(buf))
    n = fn(out, cap, src, sizes, len(samples))
    if lib.ZSTD_isError(n):
        return None
    return out.raw[:n]


def picture(c, r, lod, letters_on, cell_regions, layer, pools, block=None, extra_dark=False):
    """(w, h, bw, bh, linear blocks) of a cell picture: lit where its region's letter is on."""
    px = LOD_PX[lod]
    bw, bh = block or LOD_BLOCK[lod]
    nbx, nby = (px + bw - 1) // bw, (px + bh - 1) // bh
    # block centers in cells
    cx = c + (np.arange(nbx) * bw + bw / 2) / px
    cy = r + (np.arange(nby) * bh + bh / 2) / px
    X, Y = np.meshgrid(cx, cy)
    owner = np.zeros(X.shape, np.int32)
    bxs = [border_x(i, Y) for i in range(6)]
    bys = [border_y(j, X) for j in range(4)]
    cg = sum((X >= bxs[i]).astype(np.int32) for i in range(1, 5))
    rg = sum((Y >= bys[j]).astype(np.int32) for j in range(1, 3))
    owner[:] = rg * 5 + cg + 1
    lit = np.zeros(X.shape, bool)
    for nn, on in zip(cell_regions, letters_on):
        if on and nn:
            lit |= owner == nn
    seed = {"surface": 0.0, "sky": 1.7, "depths": 3.1}[layer]
    a = np.sin(X * 1.7 + seed) * np.cos(Y * 1.3 - seed)
    b = np.sin((X + Y) * 2.9 + seed * 2)
    base = np.stack([0.45 + 0.3 * a, 0.5 + 0.25 * b, 0.4 + 0.2 * np.sin(X * 4.1 - Y * 3.3)], -1)
    dark = base * 0.25 + np.array([0.05, 0.08, 0.2])
    col = np.where(lit[..., None], base, dark)
    if extra_dark:
        col = col * 0.6
    q = (np.clip(col, 0, 1) * 5 + 0.5).astype(np.int32) * 51   # 6 levels per channel
    colors = q.astype(np.uint8)
    alpha = np.full(X.shape, 255, np.int32)
    if layer == "sky":
        # the sky outside its islands is transparent
        island = (np.sin(X * 2.3) * np.cos(Y * 1.9) > -0.35)
        alpha = np.where(island, 255, 0)
    hb = (np.arange(nby)[:, None] * 7 + np.arange(nbx)[None, :] * 13 + c * 5 + r * 3)
    noise = np.where(hb % 17 == 0, hb // 17 + 1, 0)
    if lod >= 2:
        noise[:] = 0   # the small pictures stay clean (the region search compares them)
    err = (hb % 211 == 5) if lod <= 1 else None
    return px, px, bw, bh, colors, alpha, noise, err


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--companion", required=True, help="the companion repo's tools/assets")
    ap.add_argument("--out", required=True)
    ap.add_argument("--icons", type=int, default=300, help="item icons to write (default 300)")
    a = ap.parse_args()
    sys.path.insert(0, a.companion)
    sys.path.insert(0, HERE)
    from jinx_companion_assets import astc, formats, msbt, zstd
    from tests import synth
    from make_synthetic_romfs import swizzle as np_swizzle

    def swizzle(lin, wu, hu, bpu, bh):
        return np_swizzle(lin, wu, hu, bpu, bh)

    root = a.out
    w = Writer(root, zstd, formats, synth, swizzle)
    rng = random.Random(42)
    pools = Pools(astc)

    # ---- the dictionaries
    samples = []
    for i in range(400):
        words = " ".join("%s%d" % (rng.choice(["Weapon_", "Item_", "Armor_", "Work/Actor/", "Location"]), rng.randrange(60))
                         for _ in range(rng.randrange(8, 40)))
        samples.append(words.encode() + bytes(rng.randrange(4)))
    trained = train_dictionary(samples)
    dicts = {"zs.zsdic": trained or (b"made-up words for the zs dictionary " * 40),
             "pack.zsdic": b"made-up pack words " * 30,
             "bcett.byml.zsdic": b"made-up bcett words " * 30}
    w.dicts = dicts
    w.plain("Pack/ZsDic.pack.zs", zstd.compress(formats.sarc_build(dicts)))
    print("dictionaries: zs.zsdic %s (%d bytes)" % ("trained" if trained else "raw", len(dicts["zs.zsdic"])))

    # ---- the regions and the cells
    surface_cells = [(c, r) for c in range(COLS) for r in range(ROWS)]   # all: a missing one would misplace masks
    sky_cells = [(c, r) for (c, r) in surface_cells if (c + r) % 3 == 0][:12]
    depths_cells = sorted({(c, r) for c in range(COLS) for r in range(ROWS) if (c * 5 + r * 11) % 7 < 2} | {(0, 0)})

    # the regions touching each cell (by mask pixels, as the builders count: at least 3)
    touch = {}
    full = region_grid(MASK_PX, 0, 0, COLS, ROWS)
    for r in range(ROWS):
        for c in range(COLS):
            blk = full[r * MASK_PX:(r + 1) * MASK_PX, c * MASK_PX:(c + 1) * MASK_PX]
            ids, counts = np.unique(blk, return_counts=True)
            touch[(c, r)] = sorted(int(i) for i, n in zip(ids, counts) if n >= 3)
    # (0, 0) must hold one region only (the depths' hidden look is its unrevealed picture)
    assert touch[(0, 0)] == [1], touch[(0, 0)]

    # the masks: the bounding box of each region in whole cells
    for nn in range(1, 16):
        cells = [k for k, v in touch.items() if nn in v]
        c0, c1 = min(k[0] for k in cells), max(k[0] for k in cells)
        r0, r1 = min(k[1] for k in cells), max(k[1] for k in cells)
        g = region_grid(MASK_PX, c0, r0, c1 - c0 + 1, r1 - r0 + 1)
        mw, mh = (c1 - c0 + 1) * MASK_PX, (r1 - r0 + 1) * MASK_PX
        on = (g == nn)
        name = "UI/Map/MainFieldOpenMask/G_OpenMask_%02d.bntx" % nn
        if nn % 3 == 0:
            # ASTC 4x4: alpha by block (void extents), white
            bw = bh = 4
            nbx, nby = (mw + 3) // 4, (mh + 3) // 4
            pad = np.zeros((nby * 4, nbx * 4), bool)
            pad[:mh, :mw] = on
            cov = pad.reshape(nby, 4, nbx, 4).mean(axis=(1, 3))
            alpha = np.where(cov >= 0.5, 255, 0)
            colors = np.full((nby, nbx, 3), 255, np.uint8)
            lin = astc_texture(colors, alpha, np.zeros((nby, nbx), np.int32), 4, 4, pools)
            w.zs(name, w.bntx_astc("mask", mw, mh, lin, bw, bh, log2=3))
        else:
            rgba = np.zeros((mh, mw, 4), np.uint8)
            rgba[..., :3] = 255
            rgba[..., 3] = np.where(on, 255, 0)
            w.zs(name, w.bntx_rgba("mask", mw, mh, rgba.tobytes(), log2=3))

    def letters_of(c, r, layer):
        regs = list(touch[(c, r)])
        if (c, r) == (11, 6) and layer in ("surface", "sky"):
            regs = regs + [0]   # a letter no region explains (stays revealed in every picture)
        return regs

    written = {"G": 0, "S": 0, "U": 0}

    def write_pic(prefix, c, r, lod, letters, regs_on, regs, layer, state="", block=None, srgb=False, extra_dark=False):
        pw, ph, bw, bh, colors, alpha, noise, err = picture(c, r, lod, regs_on, regs, layer, pools, block, extra_dark)
        lin = astc_texture(colors, alpha, noise, bw, bh, pools, err)
        tail = ""
        if letters:
            tail += "_" + letters
        if state:
            tail += "_" + state
        name = "UI/Map/MainField/%s_%02d-%02d_%02d%s.bntx" % (prefix, c, r, lod, tail)
        w.zs(name, w.bntx_astc("map", pw, ph, lin, bw, bh, srgb=srgb, linear=(c + r + lod) % 9 == 4 and lod >= 2))
        written[prefix] += 1

    def combos(n):
        for k in range(1 << n):
            yield "".join("T" if (k >> i) & 1 else "F" for i in range(n))

    for layer, prefix, cells in (("surface", "G", surface_cells), ("sky", "S", sky_cells)):
        for (c, r) in cells:
            regs = letters_of(c, r, layer)
            if layer == "sky" and (c, r) == sky_cells[1]:
                regs = regs[:-1] if len(regs) > 1 else regs + [regs[0]]   # a letter count the surface does not have
            n = len(regs)
            block0 = (10, 10) if (c + r) % 11 == 3 else (12, 12)
            srgb = (c * r) % 13 == 1
            states = [""]
            if layer == "surface" and (c, r) == (5, 5):
                states = ["A", "B"]          # two looks of the terrain: A is used
            if layer == "sky" and (c, r) == sky_cells[2]:
                states = ["A_A", "A_B", "A"]  # nested states: the deepest wins, the short name is an overlay
            for state in states:
                dark = state in ("B", "A_B")
                for letters in combos(n):
                    on = [ch == "T" or nn == 0 for ch, nn in zip(letters, regs)]
                    write_pic(prefix, c, r, 0, letters, on, regs, layer, state, block0, srgb, dark)
                    if letters in ("T" * n, "F" * n):
                        write_pic(prefix, c, r, 1, letters, on, regs, layer, state,
                                  (6, 6) if (c + r) % 5 == 1 else None, srgb, dark)
                    if layer == "surface" and (letters == "F" * n or letters == "T" * n or letters.count("T") == 1):
                        write_pic(prefix, c, r, 4, letters, on, regs, layer, state, None, False, dark)
                    if letters == "T" * n and (c + r) % 4 == 0:
                        write_pic(prefix, c, r, 2, letters, on, regs, layer, state, (5, 5), srgb, dark)
                        write_pic(prefix, c, r, 3, letters, on, regs, layer, state)
        print("%s: %d pictures" % (layer, written[prefix]), flush=True)
    for (c, r) in depths_cells:
        for lod in (0, 1):
            write_pic("U", c, r, lod, "", [], [], "depths", block=(12, 12) if lod == 0 else (8, 8))
    print("depths: %d pictures" % written["U"], flush=True)
    # names the catalog must skip or take as they are
    w.plain("UI/Map/MainField/G_01-01_00_TT.bntx", b"not zs: no match")
    w.plain("UI/Map/MainField/notes.txt", b"made-up")
    write_pic("G", 12, 3, 0, "T", [True], [1], "surface")   # outside the grid

    # ---- places
    write_places(w, formats, msbt, rng)
    # ---- items, recipes, icons
    write_items(w, formats, msbt, rng, pools, a.icons)
    # ---- the theme
    try:
        import synthetic_theme_totk
    except ImportError:
        synthetic_theme_totk = None
    if synthetic_theme_totk is not None:
        synthetic_theme_totk.write(w, formats, pools)
        print("theme inputs written")
    print("done: %s" % root)


LOCATION = "Work/Location/%s.game__location__Location.gyml"


def write_places(w, formats, msbt, rng):
    names = {}
    main, minus = {}, {}

    def put(doc, cat, pid, x, y, z, zoom=None, nest=False, name=None, ints=False):
        e = {"InstanceID": [str(len(names))], "LocationName": LOCATION % pid}
        t = [int(x), int(y), int(z)] if ints else [float(x), float(y), float(z)]
        e["Trans"] = [t, [0.0, 0.0, 0.0]] if nest else t
        if zoom is not None:
            e["TargetZoomLevel"] = zoom
        doc.setdefault(cat, []).append(e)
        if name is not None:
            names[pid] = name

    def pos(i, k):
        return -5800.0 + (i * 977.31 + k * 13.7) % 11600, ((i * 37.9) % 900) - 100, -4800.0 + (i * 613.77 + k * 7.1) % 9600

    for i in range(1, 16):
        x, y, z = pos(i, 1)
        put(main, "Tower", "Tower%02d" % i, x, y + 200, z, [""], nest=i % 4 == 0, name="Made-up Tower %d" % i)
    for i in range(40):
        x, y, z = pos(i, 2)
        y = 1500.0 if i % 6 == 0 else y   # in the sky
        put(main, "Shrine", "Dungeon%03d" % i, x, y, z, [""], name=("Shrine %d" % i) if i % 9 else None, ints=i % 7 == 3)
    put(main, "Shrine", "Dungeon005", 1.0, 2.0, 3.0, [""], name="A repeat")   # the first one wins
    put(main, "Shrine", "bad id", 4.0, 5.0, 6.0, [""], name="Unsafe")
    for i in range(8):
        x, y, z = pos(i, 3)
        put(main, "SkyArchipelago", "SkyIsland%02d" % i, x, 950.0 if i == 2 else 1800.0 + i, z, None, name="Island %d" % i)
    for cat, pre, n in (("Stable", "Stable", 5), ("City", "Village", 4), ("Dungeon", "Temple", 3), ("DragonTears", "Geoglyph", 4),
                        ("CaveEntranceSpecial", "Chasm", 6), ("CaveEntranceNormal", "Cave_Area_", 9),
                        ("CaveEntranceWell", "Well_", 5), ("Korok", "Korok", 3)):
        for i in range(n):
            x, y, z = pos(i + n * 11, len(cat))
            put(main, cat, "%s%02d" % (pre, i), x, y, z, ["Far"] if i % 2 else [""],
                name=None if (cat == "DragonTears" or i == 3) else "%s %d" % (cat, i))
    # labels: districts and spots, zoom words, non-ASCII and empty names
    for i in range(30):
        x, y, z = pos(i, 4)
        cat = ["District", "SpotBigMountain", "SpotMiddleLake", "SpotSmallRock", "SpotOther"][i % 5]
        zoom = [[""], ["Near,Nearest"], ["Farthest"], [" Far , Near "], None, ["Nowhere"]][i % 6]
        nm = ["Place %d" % i, "Plätze %d" % i, " Spaced %d " % i, "", "Grüße \U0001F600 %d" % i][i % 5] if i % 8 else None
        put(main, cat, "Area_%02d" % i, x, y + (1100.0 if i % 7 == 0 else 0.0), z, zoom, name=nm)
    main.setdefault("Shrine", []).append({"InstanceID": ["x"], "LocationName": LOCATION % "NoTrans"})
    main["Shrine"].append({"InstanceID": ["y"], "LocationName": LOCATION % "EmptyTrans", "Trans": []})
    put(main, "CheckPoint", "CheckPoint900", 100.0, 10.0, 100.0, [""], name="A surface Lightroot")
    for i in range(40):
        x, y, z = pos(i, 5)
        put(minus, "CheckPoint", "CheckPoint%03d" % i, x, -500.0, z, [""], nest=i % 5 == 1,
            name="Lightroot %d" % i if i % 6 else None)
    for i in range(12):
        x, y, z = pos(i, 6)
        put(minus, ["District", "SpotBigDepths", "SpotSmallDepths"][i % 3], "Depths_%02d" % i, x, -600.0, z,
            [""] if i % 2 else ["Nearest"], name="Deep place %d" % i)
    put(minus, "Dungeon", "DepthsTemple", 10.0, -700.0, 10.0, [""], name="Deep temple")
    w.zs("Banc/MainField/LocationArea/MainField.locationarea.byml", formats.byml_build(main, version=7))
    w.zs("Banc/MinusField/LocationArea/MinusField.locationarea.byml", formats.byml_build(minus, version=7))
    w.names_location = names


EFFECTS = ["AttackUp", "DefenseUp", "ResistCold", "ResistHot", "ResistElectric", "ResistBurn", "AllSpeed",
           "QuietnessUp", "StaminaRecover", "ExStaminaMaxUp", "LifeMaxUp", "LifeRepair", "LightEmission",
           "NotSlippy", "SwimSpeedUp", "MiasmaGuard", "AttackUpHot", "AttackUpCold", "AttackUpThunderstorm"]


def write_items(w, formats, msbt, rng, pools, n_icons):
    rows, labels = [], {}
    actors = []
    for i in range(40):
        a = "Weapon_Sword_%03d" % i
        actors.append(a)
        perf = [10 + i, 10000, -1, 12.0, True][i % 5]
        rows.append({"__RowId": a, "PouchCategory": "Weapon", "EquipmentPerformance": perf,
                     **({"PouchStockable": False} if i % 3 == 0 else {})})
        labels[a + "_Name"] = "Sword %d" % i if i % 6 else "  "
        if i % 2:
            labels[a + "_BaseName"] = "Sword"
        labels[a + "_Caption"] = "A made-up sword.\nIt cuts." if i % 4 else "   "
    for i in range(12):
        a = "Weapon_Bow_%03d" % i
        actors.append(a)
        rows.append({"__RowId": a, "PouchCategory": "Bow", "EquipmentPerformance": 5 + i,
                     "BowShotNum": [1, 2, 3, 5, 2.0, 4][i % 6]})
        labels[a + "_Name"] = "Bow %d" % i
        labels[a + "_Caption"] = "A made-up bow."
    for i in range(10):
        for kind, cat in (("Weapon_Shield_%03d", "Shield"), ("Armor_%03d_Head", "Armor")):
            a = kind % i
            actors.append(a)
            rows.append({"__RowId": a, "PouchCategory": cat, "EquipmentPerformance": 3 + i})
            labels[a + "_Name"] = "%s %d" % (cat, i)
    materials = []
    for i in range(50):
        a = ["Item_Fruit_%02d", "Item_Meat_%02d", "Animal_Insect_%02d", "Item_Enemy_%02d", "Item_Ore_%02d"][i % 5] % i
        materials.append(a)
        actors.append(a)
        row = {"__RowId": a, "PouchCategory": "Material", "PouchStockable": i % 7 != 0}
        if i % 3:
            row["HitPointRecover"] = [2, 0, 4.0, 1][i % 4]
        if i % 2:
            row["CureEffectType"] = EFFECTS[i % len(EFFECTS)] if i % 11 else "Nothing"
            row["CureEffectLevel"] = [1, 2, 0, 3.0][i % 4]
        rows.append(row)
        if i % 13 != 5:
            labels[a + "_Name"] = ["Apple %d", "Älpler meat %d", "bug %d", "Horn %d", "Ore %d"][i % 5] % i
        labels[a + "_Caption"] = "Made-up %d." % i
    dishes = []
    for i in range(20):
        a = "Item_Cook_A_%02d" % i
        dishes.append(a)
        actors.append(a)
        rows.append({"__RowId": a, "PouchCategory": "Food", "PouchStockable": False})
        if i % 9 != 4:
            labels[a + "_Name"] = "Dish %d" % i
    # names that are a prefix of others: sorted by the name, "Animal_Insect_A" before "Animal_Insect_AA",
    # where their labels ("..._A_Caption", "..._AA_Caption") sort the other way
    for suffix in ("A", "AA", "AB", "AI", "B", "A_X"):
        a = "Animal_Insect_" + suffix
        actors.append(a)
        rows.append({"__RowId": a, "PouchCategory": "Material", "PouchStockable": True})
        labels[a + "_Name"] = "Insect " + suffix
        labels[a + "_BaseName"] = "Base " + suffix
        labels[a + "_Caption"] = "A made-up insect " + suffix + "."
    rows.append({"__RowId": "Item_Cook_C_17", "PouchCategory": "Food"})
    labels["Item_Cook_C_17_Name"] = " Elixir "
    rows.append({"PouchCategory": "Weapon"})           # no row id
    rows.append({"__RowId": 12345, "PouchCategory": "Weapon"})
    rows.append({"__RowId": "Weapon_Sword_001", "PouchCategory": "Weapon", "EquipmentPerformance": 77})   # a repeat: wins
    labels["Unused_Actor_Name"] = "Not in the pouch"
    labels["Icon_Only_Name"] = "Has an icon only"
    w.zs("RSDB/PouchActorInfo.Product.143.rstbl.byml", formats.byml_build(rows, version=7))

    cook = {}
    for e in EFFECTS + ["HeartRepair"]:
        if e == "LifeRepair":
            continue
        if e != "AllSpeed":
            cook[e + "_Name"] = "%s-y " % e if e != "NotSlippy" else "  "
        cook[e + "_Desc"] = "Low %s." % e
        if EFFECTS.index(e) % 2 if e in EFFECTS else True:
            cook[e + "_Desc_02"] = "Mid %s." % e
        cook[e + "_Desc_03"] = "High %s." % e if e != "ResistCold" else " "
        cook[e + "_MedicineDesc"] = "Elixir %s." % e
    msgs = {"LocationMsg/Location.msbt": msbt.build(w.names_location),
            "ActorMsg/PouchContent.msbt": msbt.build(labels),
            "StaticMsg/CookEffect.msbt": msbt.build(cook),
            "StaticMsg/Other.msbt": msbt.build({"X": "y"})}
    w.zs("Mals/USen.Product.142.sarc", formats.sarc_build(msgs))

    # tags: a bit table, one row per actor and one bit per tag
    tags = sorted(["CookFruit", "CookMeat", "CookFish", "CookPlant", "CookMushroom", "CookInsect", "CookEnemy",
                   "CookOre", "CookSpice", "CookOther", "CookEMedicine", "CookLowPrice", "Other", "Weapon",
                   "CanEquip"])
    tagged = []
    for i, a in enumerate(materials + actors[:20] + ["Unknown_Actor"]):
        ts = set()
        if a in materials:
            ts.add(["CookFruit", "CookMeat", "CookInsect", "CookEnemy", "CookOre"][materials.index(a) % 5])
            if materials.index(a) % 4 == 0:
                ts.add("CookLowPrice")
            if materials.index(a) % 9 == 0:
                ts.add("CookSpice")
        else:
            ts.add("Weapon" if i % 2 else "CanEquip")
        tagged.append((a, ts))
    tagged.append((materials[3], {"CookOther"}))   # a repeated row: the last wins
    tagged.insert(5, ("Nothing_Tagged", set()))
    path, bits = [], 0
    for r, (a, ts) in enumerate(tagged):
        path += ["Work/Actor/", a, ".engine__actor__ActorParam.gyml"]
        for t in ts:
            bits |= 1 << (r * len(tags) + tags.index(t))
    nbytes = (len(tagged) * len(tags) + 7) // 8
    w.zs("RSDB/Tag.Product.143.rstbl.byml", formats.byml_build(
        {"TagList": tags, "PathList": path, "BitTable": bits.to_bytes(nbytes, "little"), "RankTable": b"\0\1"}, version=7))

    recipes, singles = [], []
    for i, d in enumerate(dishes):
        mats = []
        for k in range(1 + i % 4):
            if (i + k) % 3 == 0:
                mats.append({"TargetList": [{"Name": ["CookFruit", "CookMeat", "CookInsect", "CookSpice"][(i + k) % 4], "Type": "Tag"}]})
            else:
                mats.append({"TargetList": [{"Name": materials[(i * 3 + k) % 50], "Type": "Actor"},
                                            {"Name": materials[(i * 7 + k) % 50], "Type": "Actor"}]})
        r = {"ResultActorName": d, "MaterialList": mats}
        if i % 3 == 0:
            r["Bonus"] = {"Heart": [4, 0, 2.0][(i // 3) % 3]}
        recipes.append(r)
        if i % 4 == 0:
            recipes.append(dict(r))   # the same variant again: dropped
        if i % 5 == 0:
            singles.append({"ResultActorName": d, "MaterialList": [{"TargetList": [{"Name": materials[i], "Type": "Actor"}]}]})
    recipes.append({"ResultActorName": "Item_Unknown", "MaterialList": [{"TargetList": [{"Name": "CookFruit", "Type": "Tag"}]}]})
    recipes.append({"ResultActorName": dishes[1], "MaterialList": [{"TargetList": [{"Name": "Nope", "Type": "Actor"}]}]})
    recipes.append({"ResultActorName": dishes[2], "MaterialList": [{"TargetList": [{"Name": "CookFruit", "Type": "Tag"}]}] * 6})
    recipes.append({"ResultActorName": dishes[3], "MaterialList": []})
    w.zs("Cooking/CookingTable.game__cooking__Table.bgyml", formats.byml_build(
        {"RecipeList": recipes, "SingleRecipeList": singles, "SystemData": {"LifeRecoverRate": 2.5}}, version=7))
    w.plain("Cooking/RecipeCardTable/RecipeCardTable.game__cooking__RecipeCardTable.bgyml",
            formats.byml_build({"RecipeArray": [dishes[5], "Item_Missing", dishes[0], dishes[4], 7]}, version=7))

    # icons: 256 px ASTC 4x4 mostly
    names = [a for a in actors if a.startswith(("Weapon", "Armor", "Item_Fruit", "Item_Cook_A"))]
    names += ["Item_Cook_C_17_%s" % e for e in ("AttackUp", "HeartRepair", "ResistHot", "AllSpeed", "LifeMaxUp")]
    names += ["Armor_%03d_Head_Blue" % i for i in range(5)] + ["Icon_Only", "Not_In_Any_Table"]
    i = 0
    while len(names) < n_icons:
        names.append("Extra_Icon_%04d" % i)
        i += 1
    names = names[:max(n_icons, 1)]
    for k, n in enumerate(names):
        rel = "UI/Tex/Icon/%s.bntx" % n
        if k == 7:
            w.plain(rel + ".zs", b"\x28\xb5\x2f\xfd\x00\x01")   # a broken frame
            continue
        if k == 11:
            w.zs(rel, b"not a texture at all")
            continue
        size = 256 if k % 17 else 200
        bw, bh = [(4, 4), (4, 4), (4, 4), (8, 8), (6, 6), (5, 4)][k % 6]
        nbx, nby = (size + bw - 1) // bw, (size + bh - 1) // bh
        yy, xx = np.mgrid[0:nby, 0:nbx]
        cx, cy = xx - nbx / 2, yy - nby / 2
        inside = (cx * cx + cy * cy) < (nbx * 0.42) ** 2
        colors = np.stack([(xx * 9 + k * 17) % 256, (yy * 7 + k * 5) % 256, ((xx ^ yy) * 11 + k) % 256], -1)
        colors = (colors // 32 * 32 + 16).astype(np.uint8)
        alpha = np.where(inside, 255, np.where((xx + yy + k) % 5 == 0, 128, 0))
        noise = np.where(((xx * 3 + yy * 5 + k) % 23 == 0) & inside, xx + yy + 1, 0)
        lin = astc_texture(colors, alpha, noise, bw, bh, pools)
        w.zs(rel, w.bntx_astc("icon", size, size, lin, bw, bh, srgb=k % 4 == 1, log2=[4, 3, 2, 0][k % 4]))
    print("items: %d rows, %d labels, %d icons" % (len(rows), len(labels), len(names)))


if __name__ == "__main__":
    main()
