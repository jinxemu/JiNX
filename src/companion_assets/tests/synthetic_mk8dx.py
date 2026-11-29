#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes a made-up RomFS in the layout and formats the `mk8dx/1` builder reads, and the output the
builder has to make of it, so the builder can be checked on any desktop with no game data. Every
picture, name and number is invented; only the folder, member and texture names the readers look for
are the real ones.

  python3 synthetic_mk8dx.py --out <romfs dir> --expect <expected.json>
  companion_assets_tool mk8dx            # runs this, builds, verifies (tests/mk8dx_check.cpp)

What is in the RomFS (every file the parts read):
  Common/Mush/Course.bin                      the marker file the profile is found by
  Course/<folder>/course_maptexture.bntx      one BC3 block-linear texture, 480 or 512 px, transparent
                                              outside the course; course_mapcamera.bin (44 bytes + LF,
                                              one with CR LF = 46 bytes)
  UI/USen/message.sarc, UI/EUen/message.sarc  Common.msbt (UTF-16, an inline tag, non-ASCII text)
  UI/cmn/common.sarc                          cm_L_CharaIcon_00.szs: Yaz0 SARC, unnamed members, a BNTX
  UI/cmn/race.sarc                            rc_L_ItemBox_00.szs, rc_L_LapCoin_00.szs (the same way)
  UI/cmn/race/ym_CupIcon<Name>_130x130^h.bntx 210 x 210 (not a multiple of the block)
  UI/USen/race.sarc                           rc_L_Rank_00.szs: the player color strips
  UI/USen/font.sarc                           three small BFFNT fonts (drawn glyphs, BC4 sheets)

The pictures are drawn in 4 x 4 blocks of one color (BC3: both alpha and color endpoints exact, all
indices 0), so the decoded pixels are known exactly. The expected file lists the keys, names, sizes,
toMap values (computed here from the camera), fits, a few pixels per picture and the course points
that must land on a marker block, and per font the glyph count and each code's contour count.
Needs numpy."""
import argparse
import json
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import synthetic_theme as st  # swizzle, bntx

SEL_ID = 0x05040302
RGBA8 = 0x0B01
BC3 = 0x1C01


# ---------------------------------------------------------------------------------------------
# Containers: Yaz0 (stored), SARC (named and unnamed members), MSBT (UTF-16)

def yaz0(data):
    out = bytearray(b"Yaz0" + struct.pack(">I", len(data)) + bytes(8))
    for i in range(0, len(data), 8):
        out.append(0xFF)
        out += data[i:i + 8]
    return bytes(out)


def name_hash(name):
    h = 0
    for c in name.encode():
        h = (h * 0x65 + c) & 0xFFFFFFFF
    return h


def sarc(members):
    """members: (name, data) for a named member, (None, data, hash) for an unnamed one (the reader
    calls it by its hash in hex)."""
    items = []
    for m in members:
        if m[0] is None:
            items.append((m[2], None, m[1]))
        else:
            items.append((name_hash(m[0]), m[0], m[1]))
    items.sort(key=lambda t: t[0])
    names = bytearray()
    attrs = []
    for h, name, data in items:
        if name is None:
            attrs.append(0)
        else:
            attrs.append(0x01000000 | (len(names) // 4))
            names += name.encode() + b"\0"
            names += bytes(-len(names) % 4)
    head = 0x14 + 0x0C + 16 * len(items) + 8 + len(names)
    data_off = (head + 0xFF) // 0x100 * 0x100
    body = bytearray()
    nodes = bytearray()
    for (h, name, data), attr in zip(items, attrs):
        start = (len(body) + 0xFF) // 0x100 * 0x100
        body += bytes(start - len(body))
        body += data
        nodes += struct.pack("<IIII", h, attr, start, start + len(data))
    out = bytearray(b"SARC" + struct.pack("<H", 0x14) + b"\xff\xfe")
    out += struct.pack("<IIHH", data_off + len(body), data_off, 0x100, 0)
    out += b"SFAT" + struct.pack("<HHI", 0x0C, len(items), 0x65) + nodes
    out += b"SFNT" + struct.pack("<HH", 8, 0) + names
    out += bytes(data_off - len(out)) + body
    return bytes(out)


def layout_pack(bntx_bytes, hash_bntx):
    """A layout pack the way the game has them: a Yaz0 SARC whose members have no names, one of
    them the BNTX (a made-up layout file comes first in the hash order)."""
    return yaz0(sarc([(None, b"FLYT" + bytes(60), 0x1111AAAA), (None, bntx_bytes, hash_bntx)]))


TAG = ""  # stands for an inline tag in a text


def msbt(labels):
    """labels: label (text of digits) -> text. UTF-16 little-endian, as the game's files."""
    names = list(labels)
    slots = 101
    groups = [[] for _ in range(slots)]
    for i, name in enumerate(names):
        h = 0
        for c in name.encode():
            h = (h * 0x492 + c) & 0xFFFFFFFF
        groups[h % slots].append((name, i))
    entries = bytearray()
    table = []
    base = 4 + 8 * slots
    for g in groups:
        table.append((len(g), base + len(entries)))
        for name, i in g:
            entries += bytes([len(name)]) + name.encode() + struct.pack("<I", i)
    lbl = struct.pack("<I", slots) + b"".join(struct.pack("<II", n, o) for n, o in table) + entries
    strings = []
    for name in names:
        units = b""
        for ch in labels[name]:
            if ch == TAG:
                units += struct.pack("<HHHH", 0x0E, 0, 3, 4) + bytes([1, 0, 2, 0])
            else:
                units += ch.encode("utf-16-le")
        strings.append(units + b"\0\0")
    offs, at = [], 4 + 4 * len(names)
    for s in strings:
        offs.append(at)
        at += len(s)
    txt = struct.pack("<I", len(names)) + b"".join(struct.pack("<I", o) for o in offs) + b"".join(strings)
    atr = struct.pack("<II", len(names), 0)
    body = b""
    for magic, data in ((b"LBL1", lbl), (b"ATR1", atr), (b"TXT2", txt)):
        sec = magic + struct.pack("<I", len(data)) + bytes(8) + data
        body += sec + b"\xab" * (-len(sec) % 16)
    head = b"MsgStdBn" + b"\xff\xfe" + b"\0\0" + bytes([1, 3]) + struct.pack("<HH", 3, 0)
    head += struct.pack("<I", 0x20 + len(body)) + bytes(10)
    return head + body


# ---------------------------------------------------------------------------------------------
# Pictures: 4 x 4 blocks of one color, exact in BC3

def expand565(word):
    r, g, b = word >> 11, (word >> 5) & 63, word & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def art(w, h, block):
    """block(bx, by) -> (565 word, alpha). Returns the RGBA picture and the grid of (word, alpha)."""
    wu, hu = (w + 3) // 4, (h + 3) // 4
    grid = [[block(bx, by) for bx in range(wu)] for by in range(hu)]
    img = np.zeros((hu * 4, wu * 4, 4), np.uint8)
    for by in range(hu):
        for bx in range(wu):
            word, a = grid[by][bx]
            img[by * 4:by * 4 + 4, bx * 4:bx * 4 + 4] = (*expand565(word), a)
    return img[:h, :w].copy(), grid


def bc3_lin(grid):
    out = bytearray()
    for row in grid:
        for word, a in row:
            out += bytes([a, 0]) + bytes(6) + struct.pack("<HH", word, 0) + bytes(4)
    return bytes(out)


def tex_bc3(name, w, h, grid, log2):
    wu, hu = (w + 3) // 4, (h + 3) // 4
    return (name, w, h, BC3, st.swizzle(bc3_lin(grid), wu, hu, 16, 1 << log2), 0, log2, SEL_ID)


def tex_rgba(name, img, tile="block", log2=2):
    h, w = img.shape[:2]
    lin = img.tobytes()
    if tile == "linear":
        pitch = (w * 4 + 31) // 32 * 32
        data = b"".join(lin[y * w * 4:(y + 1) * w * 4] + bytes(pitch - w * 4) for y in range(h))
        return (name, w, h, RGBA8, data, 1, 0, SEL_ID)
    return (name, w, h, RGBA8, st.swizzle(lin, w, h, 4, 1 << log2), 0, log2, SEL_ID)


def terrain(bx, by, seed):
    """A dim made-up color per block (never one of the marker colors)."""
    r = 4 + (bx * 7 + by * 3 + seed * 11) % 16
    g = 8 + (bx + by * 5 + seed) % 32
    b = 4 + (bx * 3 + by + seed * 5) % 16
    return (r << 11) | (g << 5) | b


MARKERS = (0xF800, 0x07E0)  # red, green
HALO = 96  # the alpha of the blocks around the course (the glow of the real pictures); the builder makes its own glow
SCALE = 4  # map.png is the picture this many times larger


def inside(mask, bx, by):
    return mask(bx, by)


def course_picture(w, mask, seed, markers):
    """The map picture: terrain blocks where mask is true, halo blocks (alpha 96) around them,
    transparent elsewhere, and a marker block at each of `markers` (block coordinates)."""
    n = w // 4
    mark = {pos: MARKERS[i] for i, pos in enumerate(markers)}

    def block(bx, by):
        if (bx, by) in mark:
            return (mark[(bx, by)], 255)
        if mask(bx, by):
            return (terrain(bx, by, seed), 255)
        near = any(mask(bx + dx, by + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
        return (terrain(bx, by, seed + 1), HALO) if near else (1, 0)
    return art(w, w, block)


def ellipse(cx, cy, rx, ry):
    return lambda bx, by: ((bx - cx) / rx) ** 2 + ((by - cy) / ry) ** 2 <= 1.0


def rect(x0, y0, x1, y1, notch=None):
    def f(bx, by):
        if notch and notch[0] <= bx < notch[2] and notch[1] <= by < notch[3]:
            return False
        return x0 <= bx < x1 and y0 <= by < y1
    return f


def disc_mask(n):
    c = n / 2 - 0.5
    return lambda bx, by: (bx - c) ** 2 + (by - c) ** 2 <= (n * 0.46) ** 2


# ---------------------------------------------------------------------------------------------
# Cameras

def f32(v):
    return float(np.float32(v))


def camera_record(cam, crlf=False):
    vals = [f32(v) for v in (*cam["pos"], *cam["tgt"], *cam["up"], cam["w"], cam["h"])]
    return struct.pack("<11f", *vals) + (b"\r\n" if crlf else b"\n")


def cam_values(cam):
    return [f32(v) for v in (*cam["pos"], *cam["tgt"], *cam["up"], cam["w"], cam["h"])]


def norm(a):
    return a / np.linalg.norm(a)


def clean(v):
    r = round(float(v), 6)
    return 0.0 if r == 0 else r


def basis(cam):
    v = cam_values(cam)
    pos, tgt, up = (np.array(v[i:i + 3], np.float64) for i in (0, 3, 6))
    f = norm(tgt - pos)
    r = norm(np.cross(f, up))
    u = np.cross(r, f)
    return pos, tgt, f, r, u, v[9], v[10]


def to_map(cam, w, h):
    pos, tgt, f, r, u, cw, ch = basis(cam)
    sx, sy = w / cw, h / ch
    return [[clean(r[0] * sx), clean(r[1] * sx), clean(r[2] * sx), clean(w * 0.5 - tgt @ r * sx)],
            [clean(-u[0] * sy), clean(-u[1] * sy), clean(-u[2] * sy), clean(h * 0.5 + tgt @ u * sy)]]


def world_at(cam, w, h, u_px, v_px, along):
    """A world point whose projection is the picture position (u_px, v_px); `along` moves it along
    the viewing direction, which an orthographic camera does not see."""
    pos, tgt, f, r, u, cw, ch = basis(cam)
    a = (u_px / w - 0.5) * cw
    b = (0.5 - v_px / h) * ch
    p = tgt + a * r + b * u + along * f
    return [float(p[0]), float(p[1]), float(p[2])]


def fit_of(img):
    h, w = img.shape[:2]
    ys, xs = np.nonzero(img[..., 3] > 0)
    x0, x1, y0, y1 = int(xs.min()), int(xs.max()), int(ys.min()), int(ys.max())
    bw, bh = x1 + 1 - x0, y1 + 1 - y0
    side = min(max(bw, bh) + 2 * 0.02 * max(bw, bh), float(min(w, h)))
    cx, cy = x0 + bw / 2, y0 + bh / 2
    u0 = min(max(cx - side / 2, 0.0), w - side)
    v0 = min(max(cy - side / 2, 0.0), h - side)
    return [round(u0, 2), round(v0, 2), min(round(u0 + side, 2), float(w)), min(round(v0 + side, 2), float(h))]


def px(img, x, y):
    p = [int(c) for c in img[y, x]]
    return [x, y, p if p[3] else [0, 0, 0, 0]]


# ---------------------------------------------------------------------------------------------
# Fonts: pixel-art glyphs on BC4 sheets

BITMAPS = {  # 3 x 5, no two pixels touch only at a corner
    "0": "111101101101111", "1": "010110010010111", "2": "111001111100111", "3": "111001111001111",
    "4": "101101111001001", "5": "111100111001111", "6": "111100111101111", "7": "111001001001001",
    "8": "111101111101111", "9": "111101111001111", "A": "111101111101101", "C": "111100100100111",
    "E": "111100111100111", "H": "101101111101101", "L": "100100100100111", "T": "111010010010010",
    "U": "101101101101111",
}
CW, CH, CPR, SW, SH = 20, 24, 6, 128, 512
PITCH_X, PITCH_Y = CW + 1, CH + 1


def glyph_bits(ch):
    """The glyph at 4x scale in a CW x CH cell: boolean array."""
    cell = np.zeros((CH, CW), bool)
    for i, c in enumerate(BITMAPS[ch]):
        if c == "1":
            r, k = divmod(i, 3)
            cell[2 + 4 * r:6 + 4 * r, 4 + 4 * k:8 + 4 * k] = True
    return cell


def contour_count(bits):
    """Outer boundaries plus holes of a boolean picture (4-connected both ways)."""
    h, w = bits.shape
    pad = np.pad(bits, 1)
    seen = np.zeros(pad.shape, bool)
    n = 0
    for y in range(h + 2):
        for x in range(w + 2):
            if seen[y, x]:
                continue
            val = pad[y, x]
            stack = [(y, x)]
            seen[y, x] = True
            while stack:
                cy, cx = stack.pop()
                for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    yy, xx = cy + dy, cx + dx
                    if 0 <= yy < h + 2 and 0 <= xx < w + 2 and not seen[yy, xx] and pad[yy, xx] == val:
                        seen[yy, xx] = True
                        stack.append((yy, xx))
            if val:
                n += 1  # a part of the letter
            elif (y, x) != (0, 0):
                n += 1  # a hole (the background around the glyph is the one at the corner)
    return n


def dilate(bits):
    out = bits.copy()
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            out |= np.roll(np.roll(bits, dy, 0), dx, 1)
    return out


def bc4_decode(data, wu, hu):
    b = np.frombuffer(data, np.uint8).reshape(wu * hu, 8).astype(np.int64)
    a0, a1 = b[:, 0], b[:, 1]
    pal = np.zeros((len(b), 8), np.int64)
    pal[:, 0], pal[:, 1] = a0, a1
    for i in range(1, 7):
        pal[:, i + 1] = ((7 - i) * a0 + i * a1) // 7
    bits = np.zeros(len(b), np.uint64)
    for i in range(6):
        bits |= b[:, 2 + i].astype(np.uint64) << np.uint64(8 * i)
    idx = np.stack([(bits >> np.uint64(3 * i)) & np.uint64(7) for i in range(16)], axis=1).astype(np.int64)
    vals = np.take_along_axis(pal, idx, axis=1)
    return vals.reshape(hu, wu, 4, 4).transpose(0, 2, 1, 3).reshape(hu * 4, wu * 4)


def bffnt(chars, cmaps, outline, letter_widths):
    """chars: the glyphs in index order; cmaps: [(kind, ...)]; outline: bake a half-coverage outline
    around each letter. Returns (file, widths) with the file's glyph widths as the sheet measures."""
    cov = np.zeros((SH, SW), np.uint8)
    for g, ch in enumerate(chars):
        row, col = divmod(g, CPR)
        bits = glyph_bits(ch)
        cell = np.where(bits, 255, np.where(dilate(bits), 128, 0) if outline else 0).astype(np.uint8)
        cov[row * PITCH_Y:row * PITCH_Y + CH, col * PITCH_X:col * PITCH_X + CW] = cell
    lin = st.bc4(np.stack([cov[::-1]] * 4, -1), 0)
    decoded = bc4_decode(lin, SW // 4, SH // 4)[::-1]
    sheet = st.swizzle(lin, SW // 4, SH // 4, 8, 16)
    widths = []
    for g, ch in enumerate(chars):
        row, col = divmod(g, CPR)
        cell = decoded[row * PITCH_Y:row * PITCH_Y + CH, col * PITCH_X:col * PITCH_X + CW]
        cols = np.nonzero((cell > 96).any(axis=0))[0]
        ink = int(cols.max() - cols.min() + 1)
        shown = int(np.ptp(np.nonzero(glyph_bits(ch).any(axis=0))[0]) + 1) if letter_widths else ink
        widths.append(((g % 3) - 1, shown, shown + 2 + g % 3))
    n = len(chars)
    blocks = []
    finf = b"FINF" + struct.pack("<I", 0x20) + struct.pack("<BBBBHHbBBB", 1, CH, CW, 20, 28, 0, 0, 0, 12, 1)
    blocks.append(finf + bytes(0x20 - len(finf)))
    blocks.append(b"TGLP" + struct.pack("<I", 0x20) + struct.pack("<BBBBIHHHHHHI", CW, CH, 1, 0, len(sheet), 19, 0x000C,
                                                                  CPR, SH // PITCH_Y, SW, SH, 0))  # offset set below
    cwdh = b"CWDH" + struct.pack("<I", 0) + struct.pack("<HHI", 0, n - 1, 0)
    cwdh += b"".join(struct.pack("<bBB", *w) for w in widths)
    cwdh += bytes(-len(cwdh) % 4)
    blocks.append(cwdh[:4] + struct.pack("<I", len(cwdh)) + cwdh[8:])

    def cmap(lo, hi, method, data):
        b = b"CMAP" + struct.pack("<I", 0) + struct.pack("<IIHHI", lo, hi, method, 0, 0) + data
        b += bytes(-len(b) % 4)
        return b[:4] + struct.pack("<I", len(b)) + b[8:]
    for c in cmaps:
        if c[0] == "range":      # method 0: consecutive codes from a glyph
            blocks.append(cmap(c[1], c[2], 0, struct.pack("<H", c[3])))
        elif c[0] == "table":    # method 1: a glyph per code, 0xFFFF for none
            blocks.append(cmap(c[1], c[2], 1, struct.pack("<%dH" % len(c[3]), *c[3])))
        else:                    # method 2: pairs
            pairs = c[1]
            blocks.append(cmap(0, 0xFFFF, 2, struct.pack("<HH", len(pairs), 0) +
                               b"".join(struct.pack("<IHH", code, g, 0) for code, g in pairs)))
    head_len = 0x14 + sum(len(b) for b in blocks)
    sheet_off = (head_len + 0xFF) // 0x100 * 0x100
    blocks[1] = blocks[1][:0x1C] + struct.pack("<I", sheet_off)
    body = b"".join(blocks)
    data = body + bytes(sheet_off - head_len) + sheet
    head = b"FFNT" + b"\xff\xfe" + struct.pack("<HIIH", 0x14, 0x04010000, 0x14 + len(data), len(blocks)) + b"\0\0"
    return head + data


def font_expect(codes, chars, glyph_of):
    """codes: code -> glyph index. The TTF has one glyph per index plus .notdef; each code's contour
    count is its letter's."""
    return {"glyphs": len(set(glyph_of.values())) + 1,
            "codes": {str(code): contour_count(glyph_bits(chars[g])) for code, g in codes.items()}}


def make_fonts():
    digits = list("0123456789")
    race = bffnt(digits, [("range", 0xFF10, 0xFF19, 0)], False, False)
    race_codes = {0xFF10 + i: i for i in range(10)}
    race_codes.update({0x30 + i: i for i in range(10)})  # folded to ASCII by the builder
    title_chars = list("ACEH")
    title_pairs = [(0x41, 0), (0x43, 1), (0x45, 2), (0x48, 3), (0x61, 0)]
    title = bffnt(title_chars, [("pairs", title_pairs)], True, True)
    text_chars = list("ACEHLTU")
    table = [0xFFFF] * (0x55 - 0x41 + 1)
    for g, ch in enumerate(text_chars):
        table[ord(ch) - 0x41] = g
    text = bffnt(text_chars, [("table", 0x41, 0x55, table)], True, True)
    expect = {
        "race": dict(file="theme/fonts/PointNum.ttf", **font_expect(race_codes, digits, race_codes)),
        "title": dict(file="theme/fonts/MARIOFont.ttf", **font_expect(dict(title_pairs), title_chars, dict(title_pairs))),
        "text": dict(file="theme/fonts/messageFontOutline.ttf",
                     **font_expect({ord(c): g for g, c in enumerate(text_chars)}, text_chars,
                                   {ord(c): g for g, c in enumerate(text_chars)})),
    }
    return {"turbo_PointNum.bffnt": race, "turbo_MARIOFont.bffnt": title,
            "turbo_messageFontOutline_50.bffnt": text}, expect


# ---------------------------------------------------------------------------------------------
# The game

# (folder, name label, map size or None, camera or None, record has CR, kind)
TOP = dict(pos=(1200, 4000, -300), tgt=(1200, 0, -300), up=(0, 0, -1), w=3600, h=3600)
OBLIQUE = dict(pos=(-400, 2200, 2600), tgt=(100, 60, -200), up=(0, 2, 0), w=5200.5, h=4800.25)
TURNED = dict(pos=(50, 900, 50), tgt=(50, 0, 50), up=(1, 0, 0), w=2000, h=2400)
SEASON = dict(pos=(0, 3000, 0), tgt=(0, 0, 0), up=(0, 0, 1), w=2800, h=2800)
LONG_UP = dict(pos=(500, 1500, -500), tgt=(500, 0, -500), up=(3, 0, -4), w=3300, h=3300)
SIDE = dict(pos=(0, 0, 2500), tgt=(0, 0, 0), up=(0, -1, 0), w=3000, h=3000)
ARENA = dict(pos=(0, 2000, 0), tgt=(0, 0, 0), up=(0, 0, -1), w=2400, h=2000)
STILL = dict(pos=(10, 10, 10), tgt=(10, 10, 10), up=(0, 1, 0), w=1000, h=1000)

# folder -> (size, mask, camera, CR LF, markers in blocks, seed)
COURSES = {
    "Gu_FirstCircuit": (480, ellipse(60, 52, 40, 28), TOP, False, [(60, 52), (80, 60)], 1),
    "Gu_WaterPark": (512, rect(20, 30, 110, 100, notch=(50, 50, 70, 70)), OBLIQUE, True, [(30, 40), (100, 90)], 2),
    "Gu_Cake": (None, None, OBLIQUE, False, [], 3),
    "Gu_Ocean": (480, lambda bx, by: False, TOP, False, [], 4),
    "Gu_Techno": (512, ellipse(64, 64, 20, 50), STILL, False, [], 5),
    "Gu_Desert": (480, ellipse(60, 60, 30, 55), TURNED, False, [(60, 60), (70, 100)], 6),
    "Du_Animal_Spring": (512, disc_mask(128), SEASON, False, [(64, 64), (40, 90)], 7),
    "Du_Animal_Summer": (512, disc_mask(128), SEASON, False, [(64, 64), (40, 90)], 7),
    "Cnsw_11": (480, rect(10, 20, 100, 90), LONG_UP, False, [(20, 30), (90, 80)], 8),
    "Cnsw_35": (512, ellipse(64, 64, 55, 30), SIDE, False, [(64, 64), (90, 70)], 9),
    "Bu_Moon": (480, rect(30, 30, 90, 90), ARENA, False, [(40, 40), (80, 80)], 10),
}
# The builder's order: the table's. Only the courses above, in the table's order.
TABLE_ORDER = ["Gu_FirstCircuit", "Gu_WaterPark", "Gu_Cake", "Gu_Ocean", "Gu_Techno", "Gu_Desert",
               "Du_Animal_Spring", "Du_Animal_Summer", "Cnsw_11", "Cnsw_35", "Bu_Moon"]
CUPS_OF = {"Gu_FirstCircuit": "mushroom", "Gu_WaterPark": "mushroom", "Gu_Cake": "mushroom",
           "Gu_Ocean": "star", "Gu_Techno": "star", "Gu_Desert": "special",
           "Du_Animal_Spring": "crossing", "Du_Animal_Summer": "crossing", "Cnsw_11": "booster00",
           "Cnsw_35": "booster05", "Bu_Moon": "battle"}
CUP_LABEL = {"mushroom": 1301, "star": 1303, "special": 1304, "crossing": 1311, "booster00": 11601,
             "booster05": 11606}
COURSE_LABEL = {"Gu_FirstCircuit": 1401, "Gu_WaterPark": 1402, "Gu_Cake": 1403, "Gu_Ocean": 1410,
                "Gu_Techno": 1407, "Gu_Desert": 1413, "Du_Animal_Spring": 1492,
                "Du_Animal_Summer": 1492, "Cnsw_11": 11801, "Cnsw_35": 11821, "Bu_Moon": 11405}

LABELS = {  # no label 1413 (the unnamed course), 1304 / 1303 / 11606 (cups without a name)
    1301: "Cup One", 1311: "Cup Three", 11601: "Booster Cup One", 1309: "Cup Two",
    1401: "Test Circuit One", 1402: "Café Splash 日", 1403: "Sugar Loop", 1407: "Neon Pit",
    1410: "Blank Bay", 1492: "Four " + TAG + "Seasons", 11801: "Booster Alpha", 11821: "Booster Beta",
    11405: "Arena Gamma", 1001: "Driver One", 1004: "Driver Two", 1020: "Guest Driver",
}

CUP_ICONS = [("Mushroom", "mushroom", 1301), ("DLC02", "egg", 1309), ("Charger00", "booster00", 11601),
             ("Charger05", "booster05", 11606)]
PLAYERS = {1: (230, 57, 70), 2: (29, 120, 220), 3: (60, 180, 75), 4: (250, 190, 30)}


def write(root, rel, data):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def build_courses(root, expect):
    courses = {}
    for folder in TABLE_ORDER:
        size, mask, cam, crlf, markers, seed = COURSES[folder]
        key = "".join(c if c in "abcdefghijklmnopqrstuvwxyz0123456789_" else "_" for c in folder.lower())
        write(root, "Course/%s/course_mapcamera.bin" % folder, camera_record(cam, crlf))
        entry = {"name": "", "cup": CUPS_OF[folder], "map": False}
        if size is not None:
            img, grid = course_picture(size, mask, seed, markers)
            write(root, "Course/%s/course_maptexture.bntx" % folder,
                  st.bntx([tex_bc3("course_maptexture", size, size, grid, 4 if size == 480 else 3)]))
            visible = bool((img[..., 3] > 0).any())
            if folder != "Gu_Techno" and visible:
                big = size * SCALE
                entry["map"] = True
                fit = fit_of(img)
                entry.update(w=big, h=big, toMap=to_map(cam, big, big), fit=[round(v * SCALE, 2) for v in fit])
                pts, pixels = [], [[0, 0, [0, 0, 0, 0]]]

                def center(bx, by):
                    """The picture is enlarged 4x with a bicubic filter, whose taps stay inside the
                    block at these pixels: the block's own color, exactly."""
                    return bx * 16 + 8, by * 16 + 8

                def block_px(bx, by):
                    word, a = grid[by][bx]
                    x, y = center(bx, by)
                    return [x, y, [*expand565(word), a] if a else [0, 0, 0, 0]]
                for i, (bx, by) in enumerate(markers):
                    u, v = bx * 4 + 2, by * 4 + 2
                    pts.append({"world": world_at(cam, size, size, u, v, 137.5 * (i + 1)),
                                "uv": [u * SCALE, v * SCALE], "rgba": [*expand565(MARKERS[i]), 255]})
                    pixels.append(block_px(bx, by))
                inner = next((bx, by) for by, row in enumerate(grid) for bx, (word, a) in enumerate(row)
                             if a == 255 and word not in MARKERS)
                pixels.append(block_px(*inner))
                # a halo block with a course block to its right: going outward from the course (right to
                # left) the alpha falls from opaque to the glow within a pixel or two, then no more
                # steps than the glow's own (not steps of the 4 px blocks)
                edges = []
                for by, row in enumerate(grid):
                    for bx in range(len(row) - 1):
                        if row[bx][1] == HALO and row[bx + 1][1] == 255 and not edges:
                            edges.append({"y": center(bx, by)[1], "x0": center(bx, by)[0],
                                          "x1": center(bx + 1, by)[0], "glow": 140})
                entry["points"] = pts
                entry["pixels"] = pixels
                entry["edges"] = edges
        entry["key"] = key
        entry["folder"] = folder
        courses[folder] = entry
    # a folder the builder's table does not list: nothing is made of it
    write(root, "Course/Gu_Extra/course_mapcamera.bin", camera_record(TOP))
    img, grid = course_picture(480, ellipse(60, 60, 30, 30), 99, [])
    write(root, "Course/Gu_Extra/course_maptexture.bntx", st.bntx([tex_bc3("course_maptexture", 480, 480, grid, 4)]))
    return courses


def build_ui(root):
    """The icon, item, cup, coin and strip pictures; returns what is expected of them."""
    exp = {}
    # drivers: face icons 64 x 64 in cm_L_CharaIcon_00.szs of UI/cmn/common.sarc
    def face(seed, kind, tile="block"):
        img, grid = art(64, 64, lambda bx, by: ((terrain(bx, by, seed), 255) if (bx - 7.5) ** 2 + (by - 7.5) ** 2 <= 49 else (1, 0)))
        return img, grid
    icons = []
    drivers = []
    for stem, variant_seeds, kind in (("Mario", {"": 21}, "bc3"), ("Yoshi", {"00": 22, "03": 23, "08": 24}, "rgba"),
                                      ("ZzDriver", {"": 25}, "bc3")):
        for digits, seed in variant_seeds.items():
            name = "tc_MapChara_%s%s^l" % (stem, digits)
            img, grid = face(seed, kind)
            if kind == "bc3" or digits == "03":
                icons.append(tex_bc3(name, 64, 64, grid, 3))
            else:
                icons.append(tex_rgba(name, img, "linear" if digits == "08" else "block", 3))
            drivers.append((stem, int(digits or 0), img))
    icons.append(tex_rgba("tc_Other_Face^l", face(30, "rgba")[0], "block", 3))  # not a driver icon
    write(root, "UI/cmn/common.sarc",
          sarc([("cm_L_CharaIcon_00.szs", layout_pack(st.bntx(icons), 0x7777BBBB))]))
    exp["drivers"] = drivers

    # items: 192 x 192 in rc_L_ItemBox_00.szs of UI/cmn/race.sarc, the coin in rc_L_LapCoin_00.szs
    def item_pic(seed, shape):
        return art(192, 192, lambda bx, by: ((terrain(bx, by, seed), 255) if shape(bx, by) else (1, 0)))
    shapes = {
        "tc_Item_Alpha^l": (31, lambda bx, by: abs(bx - 23.5) + abs(by - 23.5) <= 20),
        "tc_Item_Alpha^h": (32, lambda bx, by: abs(bx - 23.5) + abs(by - 23.5) <= 14),
        "tc_Item_Beta3^l": (33, lambda bx, by: (bx - 23.5) ** 2 + (by - 23.5) ** 2 <= 400),
        "tc_Item_Bell-Bomb^l": (34, lambda bx, by: 8 <= bx < 40 and 10 <= by < 44),
        "tc_NotAnItem^l": (35, lambda bx, by: True),
    }
    items = []
    pics = {}
    for name, (seed, shape) in shapes.items():
        img, grid = item_pic(seed, shape)
        pics[name] = img
        items.append(tex_bc3(name, 192, 192, grid, 4))
    coin = np.zeros((64, 64, 4), np.uint8)
    for y in range(64):
        for x in range(64):
            if (x - 31.5) ** 2 + (y - 31.5) ** 2 <= 28 ** 2:
                coin[y, x] = (250 - y, 200 - x // 2, 30 + (x + y) % 40, 255)
    decoy = np.zeros((16, 16, 4), np.uint8)
    decoy[...] = (1, 2, 3, 255)
    race_pack = sarc([
        ("rc_L_ItemBox_00.szs", layout_pack(st.bntx(items), 0x6666CCCC)),
        ("rc_L_LapCoin_00.szs", layout_pack(st.bntx([tex_rgba("ym_Coin_00^s", coin, "block", 3),
                                                      tex_rgba("ym_Coin_01^s", decoy, "linear")]), 0x5555DDDD)),
    ])
    write(root, "UI/cmn/race.sarc", race_pack)
    exp["items"] = pics
    exp["coin"] = coin

    # cups: 210 x 210 BNTX files in UI/cmn/race/
    cups = {}
    for i, (icon, key, label) in enumerate(CUP_ICONS):
        img, grid = art(210, 210, lambda bx, by, i=i: ((terrain(bx, by, 40 + i), 255)
                                                      if (bx - 26) ** 2 + (by - 26) ** 2 <= 26 ** 2 else (1, 0)))
        write(root, "UI/cmn/race/ym_CupIcon%s_130x130^h.bntx" % icon,
              st.bntx([tex_bc3("ym_CupIcon%s_130x130^h" % icon, 210, 210, grid, 4)]))
        cups[key] = img
    # a normal map and a line picture that the builder does not read
    _, grid = art(210, 210, lambda bx, by: (0x8410, 255))
    write(root, "UI/cmn/race/ym_CupIconMushroomNml_130x130^h.bntx",
          st.bntx([tex_bc3("ym_CupIconMushroomNml_130x130^h", 210, 210, grid, 4)]))
    exp["cups"] = cups

    # the player color strips of the rank list (UI/USen/race.sarc: rc_L_Rank_00.szs)
    strips = []
    colors = {}
    for n, (r, g, b) in PLAYERS.items():
        strip = np.zeros((8, 32, 4), np.uint8)
        strip[...] = (r // 2, g // 2, b // 2, 255)
        strip[3:5, 15:17] = (r, g, b, 255)  # the middle pixel is (16, 4)
        strip[4, 16] = (r, g, b, 255)
        strips.append(tex_rgba("tc_RC_%dP_00^l" % n, strip, "linear" if n < 3 else "block", 1))
        colors["player%d" % n] = "#%02x%02x%02x" % (r, g, b)
    strips.append(tex_rgba("tc_RC_5P_00^l", np.full((8, 32, 4), 77, np.uint8), "block", 1))
    write(root, "UI/USen/race.sarc", sarc([("rc_L_Rank_00.szs", layout_pack(st.bntx(strips), 0x4444EEEE))]))
    exp["colors"] = colors
    return exp


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--expect", required=True)
    args = ap.parse_args()
    root = args.out
    write(root, "Common/Mush/Course.bin", b"made-up course parameter table\n")

    courses = build_courses(root, None)

    en = dict(LABELS)
    texts = {str(k): v for k, v in en.items()}
    write(root, "UI/USen/message.sarc", sarc([("Common.msbt", msbt(texts)),
                                              ("Menu.msbt", msbt({"1401": "not this one"}))]))
    write(root, "UI/EUen/message.sarc", sarc([("Common.msbt", msbt({"1401": "not this one either"}))]))

    ui = build_ui(root)
    fonts, font_expect_ = make_fonts()
    write(root, "UI/USen/font.sarc", sarc([(name, data) for name, data in fonts.items()]))

    # ---- what the builder has to make of it ----
    def label(n):
        return en.get(n, "").replace(TAG, "")  # the builder skips inline tags

    exp = {"language": "USen", "files": [], "courses": [], "racers": [], "items": [], "cups": [],
           "theme": {}, "results": {}}
    files = ["courses.json", "racers.json", "items.json", "cups.json", "theme/theme.json", "theme/coin.png"]
    no_map, unnamed = [], []
    for order, folder in enumerate(TABLE_ORDER):
        c = courses[folder]
        name = label(COURSE_LABEL[folder])
        if folder == "Du_Animal_Summer" and name:
            name += " (summer)"
        row = {"key": c["key"], "name": name or folder, "cup": c["cup"], "cupName": label(CUP_LABEL.get(c["cup"], 0)),
               "order": order, "battle": c["cup"] == "battle", "map": c["map"]}
        if not name:
            unnamed.append(c["key"])
        if c["map"]:
            row.update({k: c[k] for k in ("w", "h", "toMap", "fit", "points", "pixels", "edges")})
            files += ["courses/%s/map.png" % c["key"], "courses/%s/camera.json" % c["key"]]
        else:
            no_map.append(c["key"])
        exp["courses"].append(row)
    maps = sum(1 for c in exp["courses"] if c["map"])
    exp["results"]["courses"] = {"courses": len(TABLE_ORDER), "language": "USen", "maps": maps,
                                 "noMap": no_map, "unnamed": unnamed}

    # racers: the table's order (Mario, Yoshi, the Mii), then the rest by key
    by_key = {}
    for stem, variant, img in ui["drivers"]:
        by_key.setdefault(stem.lower(), {"stem": stem, "icons": {}})["icons"][variant] = img
    order = [("mario", 1001), ("yoshi", 1004), ("mii", 1020), ("zzdriver", 0)]
    n_icons, r_unnamed = 0, []
    for key, lab in order:
        d = by_key.get(key, {"stem": "Mii", "icons": {}})
        nm = label(lab) if lab else ""
        if not nm:
            r_unnamed.append(key)
        icons = {}
        for variant, img in sorted(d["icons"].items()):
            icons[str(variant)] = {"file": "racers/%s_%d.png" % (key, variant), "w": 64, "h": 64,
                                   "pixels": [px(img, 0, 0), px(img, 32, 32), px(img, 63, 63), px(img, 11, 20)]}
            files.append("racers/%s_%d.png" % (key, variant))
            n_icons += 1
        exp["racers"].append({"key": key, "name": nm or d["stem"], "icons": icons})
    exp["results"]["racers"] = {"drivers": len(order), "icons": n_icons, "unnamed": r_unnamed, "language": "USen"}

    # items: sorted by the texture's full name; the first picture of a key wins
    seen = []
    for name in sorted(ui["items"]):
        if not name.startswith("tc_Item_"):
            continue
        base = name.split("^")[0][len("tc_Item_"):]
        key = "".join(c if c in "abcdefghijklmnopqrstuvwxyz0123456789_" else "_" for c in base.lower())
        if key in seen:
            continue
        seen.append(key)
        img = ui["items"][name]
        exp["items"].append({"key": key, "file": "items/%s.png" % key, "w": 192, "h": 192,
                             "pixels": [px(img, 0, 0), px(img, 96, 96), px(img, 191, 191), px(img, 100, 50), px(img, 40, 150)]})
        files.append("items/%s.png" % key)
    exp["results"]["items"] = {"items": len(seen)}

    c_unnamed = []
    for i, (icon, key, lab) in enumerate(CUP_ICONS):
        nm = label(lab)
        if not nm:
            c_unnamed.append(key)
        img = ui["cups"][key]
        exp["cups"].append({"key": key, "name": nm or key, "order": i, "file": "cups/%s.png" % key, "w": 210, "h": 210,
                            "pixels": [px(img, 0, 0), px(img, 105, 105), px(img, 209, 209), px(img, 209, 100), px(img, 30, 60)]})
        files.append("cups/%s.png" % key)
    exp["results"]["cups"] = {"cups": len(CUP_ICONS), "unnamed": c_unnamed, "language": "USen"}

    coin = ui["coin"]
    exp["theme"] = {"colors": ui["colors"],
                    "coin": {"file": "theme/coin.png", "w": 64, "h": 64,
                             "pixels": [px(coin, 0, 0), px(coin, 32, 32), px(coin, 10, 30), px(coin, 63, 63), px(coin, 31, 5)]},
                    "fonts": font_expect_, "problems": []}
    files += [f["file"] for f in font_expect_.values()]
    exp["results"]["theme"] = {"colors": 4, "images": 1, "fonts": 3, "problems": []}
    exp["files"] = sorted(files)

    with open(args.expect, "w", encoding="utf-8") as f:
        json.dump(exp, f, ensure_ascii=False, indent=1)
    print("wrote %s and %s" % (args.out, args.expect))


if __name__ == "__main__":
    main()
