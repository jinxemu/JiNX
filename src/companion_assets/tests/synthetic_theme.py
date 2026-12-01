# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
"""Made-up inputs of the `theme` part for make_synthetic_romfs.py: a Layout/Common.sblarc with
BFLYT layouts, BFLAN animations and a BNTX of every texture botw/theme.py reads (under the names it
asks for), a BFFNT bitmap font (Font/Font_US.sbfarc) and an obfuscated OpenType-like font
(Font/ZeldaGlyphs-v2-Deco.sbfotf). Nothing comes from the game: every shape, color, size and
non-required name is invented. The files cover the readers' corners on purpose: both byte orders,
plain, block-linear and BCn textures (with sizes that are not multiples of 4), material curves of
both key kinds, unsorted and duplicate texture-pattern keys, nested panes, duplicate pane names,
the font's three code-map kinds, a glyph sheet the layout search has to look for."""
import struct
import zlib

import numpy as np


def crc(s):
    return zlib.crc32(s.encode())


def color(name, alpha=255):
    c = crc(name)
    return (64 + (c & 191), 64 + ((c >> 8) & 191), 64 + ((c >> 16) & 191), alpha)


# ---------------------------------------------------------------------------------------------
# Shapes: alpha coverage (0..1) of a w x h texture, 4x supersampled

def coverage(w, h, inside, k=4):
    ys, xs = np.mgrid[0:h * k, 0:w * k]
    m = inside((xs + 0.5) / k, (ys + 0.5) / k).astype(np.float64)
    return m.reshape(h, k, w, k).mean(axis=(1, 3))


def corner_fill(m, r):
    def f(x, y):
        inside = (x >= m) & (y >= m)
        cut = (x < m + r) & (y < m + r) & ((x - m - r) ** 2 + (y - m - r) ** 2 > r * r)
        return inside & ~cut
    return f


def corner_line(m, r, t):
    outer, inner = corner_fill(m, r), corner_fill(m + t, max(1, r - t))
    return lambda x, y: outer(x, y) & ~inner(x, y)


def bracket(m, t, n):
    return lambda x, y: (((y >= m) & (y < m + t)) | ((x >= m) & (x < m + t))) & (x >= m) & (y >= m) & (x < m + n) & (y < m + n)


def disc(cx, cy, r):
    return lambda x, y: (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def ring(cx, cy, r0, r1):
    return lambda x, y: ((x - cx) ** 2 + (y - cy) ** 2 <= r1 * r1) & ((x - cx) ** 2 + (y - cy) ** 2 >= r0 * r0)


def diamond(cx, cy, rx, ry):
    return lambda x, y: np.abs(x - cx) / rx + np.abs(y - cy) / ry <= 1


def heart(cx, cy, s):
    def f(x, y):
        u, v = (x - cx) / s, -(y - cy) / s
        return (u * u + v * v - 1) ** 3 - u * u * v ** 3 <= 0
    return f


def star(cx, cy, r0, r1, n=5):
    def f(x, y):
        a = np.arctan2(y - cy, x - cx)
        d = np.hypot(x - cx, y - cy)
        k = np.cos(np.pi / n) / np.cos((a % (2 * np.pi / n)) - np.pi / n)
        return d <= r0 + (r1 - r0) * (k - np.cos(np.pi / n)) / (1 - np.cos(np.pi / n))
    return f


def cross(cx, cy, r, t):
    return lambda x, y: ((np.abs((x - cx) - (y - cy)) < t) | (np.abs((x - cx) + (y - cy)) < t)) & (np.abs(x - cx) < r) & (np.abs(y - cy) < r)


def soft(cx, cy, r):
    """A soft shadow: the value itself, not a hard shape (returns floats)."""
    return lambda x, y: np.clip(1.0 - np.hypot(x - cx, y - cy) / r, 0, 1) ** 1.5


def union(*fs):
    return lambda x, y: np.maximum.reduce([f(x, y).astype(np.float64) for f in fs])


def rgba_of(w, h, shape, seed):
    a = coverage(w, h, shape)
    ys, xs = np.mgrid[0:h, 0:w]
    img = np.zeros((h, w, 4), np.uint8)
    img[..., 0] = 255 - (xs * 37 + seed) % 64
    img[..., 1] = 255 - (ys * 23 + seed * 3) % 48
    img[..., 2] = 200 + ((xs + ys + seed) % 56)
    img[..., 3] = np.clip(np.round(a * 255), 0, 255).astype(np.uint8)
    return img


# ---------------------------------------------------------------------------------------------
# Texture encoders (linear data, rows of units)

def blocks(img):
    """h x w x c -> (bh, bw, 16, c), the edges repeated to whole blocks."""
    h, w = img.shape[:2]
    bh, bw = (h + 3) // 4, (w + 3) // 4
    pad = np.pad(img, ((0, bh * 4 - h), (0, bw * 4 - w), (0, 0)), mode="edge")
    return pad.reshape(bh, 4, bw, 4, -1).transpose(0, 2, 1, 3, 4).reshape(bh, bw, 16, -1)


def bc4_blocks(v):
    """(n, 16) values -> (n, 8) BC4 bytes (eight-value mode)."""
    v = v.astype(np.int64)
    a0, a1 = v.max(axis=1), v.min(axis=1)
    same = a0 == a1
    a0 = np.where(same & (a0 < 255), a0 + 1, a0)
    a1 = np.where(same & (a1 == 255), 254, a1)
    pal = np.stack([a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)], axis=1)
    idx = np.abs(v[:, :, None] - pal[:, None, :]).argmin(axis=2).astype(np.uint64)
    bits = np.zeros(len(v), np.uint64)
    for i in range(16):
        bits |= idx[:, i] << np.uint64(3 * i)
    out = np.zeros((len(v), 8), np.uint8)
    out[:, 0], out[:, 1] = a0, a1
    for i in range(6):
        out[:, 2 + i] = (bits >> np.uint64(8 * i)) & np.uint64(255)
    return out


def bc4(img, ch=3):
    b = blocks(img[..., ch:ch + 1])[..., 0]
    return bc4_blocks(b.reshape(-1, 16)).tobytes()


def _565(c):
    return ((c[..., 0] >> 3) << 11) | ((c[..., 1] >> 2) << 5) | (c[..., 2] >> 3)


def _expand(c):
    r, g, b = c >> 11, (c >> 5) & 63, c & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], axis=-1)


def bc1_blocks(rgb, alpha=None, force_four=False):
    """(n, 16, 3) -> (n, 8). Blocks with a pixel below alpha 128 use the three-color mode with
    index 3 transparent (unless force_four, the BC2/BC3 color part)."""
    rgb = rgb.astype(np.int64)
    lum = rgb @ np.array([3, 6, 1])
    hi = rgb[np.arange(len(rgb)), lum.argmax(axis=1)]
    lo = rgb[np.arange(len(rgb)), lum.argmin(axis=1)]
    c0, c1 = _565(hi), _565(lo)
    c0 = np.where(c0 == c1, np.minimum(c0 + 1, 0xFFFF), c0)
    c1 = np.where(c0 == c1, c1 - 1, c1)
    trans = np.zeros(len(rgb), bool) if alpha is None or force_four else (alpha < 128).any(axis=1)
    four = ~trans
    big, small = np.maximum(c0, c1), np.minimum(c0, c1)
    c0, c1 = np.where(four, big, small), np.where(four, small, big)
    e0, e1 = _expand(c0), _expand(c1)
    pal4 = np.stack([e0, e1, (2 * e0 + e1) // 3, (e0 + 2 * e1) // 3], axis=1)
    pal3 = np.stack([e0, e1, (e0 + e1) // 2, np.full_like(e0, 100000)], axis=1)
    pal = np.where(four[:, None, None], pal4, pal3)
    d = ((rgb[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(axis=3)
    idx = d.argmin(axis=2)
    if alpha is not None and not force_four:
        idx = np.where(trans[:, None] & (alpha < 128), 3, idx)
    bits = np.zeros(len(rgb), np.uint64)
    for i in range(16):
        bits |= idx[:, i].astype(np.uint64) << np.uint64(2 * i)
    out = np.zeros((len(rgb), 8), np.uint8)
    out[:, 0], out[:, 1], out[:, 2], out[:, 3] = c0 & 255, c0 >> 8, c1 & 255, c1 >> 8
    for i in range(4):
        out[:, 4 + i] = (bits >> np.uint64(8 * i)) & np.uint64(255)
    return out


def bc1(img):
    b = blocks(img).reshape(-1, 16, 4)
    return bc1_blocks(b[..., :3], b[..., 3]).tobytes()


def bc3(img):
    b = blocks(img).reshape(-1, 16, 4)
    return np.concatenate([bc4_blocks(b[..., 3]), bc1_blocks(b[..., :3], force_four=True)], axis=1).tobytes()


def bc2(img):
    b = blocks(img).reshape(-1, 16, 4)
    a = (b[..., 3].astype(np.uint64) >> np.uint64(4))
    bits = np.zeros(len(b), np.uint64)
    for i in range(16):
        bits |= a[:, i] << np.uint64(4 * i)
    alpha = np.zeros((len(b), 8), np.uint8)
    for i in range(8):
        alpha[:, i] = (bits >> np.uint64(8 * i)) & np.uint64(255)
    return np.concatenate([alpha, bc1_blocks(b[..., :3], force_four=True)], axis=1).tobytes()


def bc7_random(w, h, seed):
    """Random BC7 blocks of every mode (the decoders are compared, not a picture)."""
    rng = np.random.default_rng(seed)
    n = ((w + 3) // 4) * ((h + 3) // 4)
    out = rng.integers(0, 256, (n, 16), dtype=np.uint8)
    mode = rng.integers(0, 8, n)
    first = (np.left_shift(1, mode) | (out[:, 0].astype(np.int64) << (mode + 1))) & 255
    out[:, 0] = first.astype(np.uint8)
    return out.tobytes()


def swizzle(lin, wu, hu, bpu, bh):
    """Linear rows -> Tegra block-linear, the inverse of bntx.deswizzle."""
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


# kind: (format, units are blocks, bytes per unit, encoder, comp_sel)
SEL_ALPHA_R = 0x02010101  # R, G, B = one; A = R
SEL_ALPHA_G = 0x03010101  # A = G
SEL_ID = 0x05040302
KINDS = {
    "rgba": (0x0B01, False, 4, lambda img, s: img.tobytes(), SEL_ID),
    "rgba_srgb": (0x0B06, False, 4, lambda img, s: img.tobytes(), SEL_ID),
    "bgra": (0x0C01, False, 4, lambda img, s: img[..., [2, 1, 0, 3]].tobytes(), SEL_ID),
    "r8": (0x0201, False, 1, lambda img, s: img[..., 3].tobytes(), SEL_ALPHA_R),
    "rg8": (0x0901, False, 2, lambda img, s: np.stack([img[..., 0], img[..., 3]], -1).tobytes(), SEL_ALPHA_G),
    "bc1": (0x1A01, True, 8, lambda img, s: bc1(img), SEL_ID),
    "bc2": (0x1B01, True, 16, lambda img, s: bc2(img), SEL_ID),
    "bc3": (0x1C01, True, 16, lambda img, s: bc3(img), SEL_ID),
    "bc4": (0x1D01, True, 8, lambda img, s: bc4(img), SEL_ALPHA_R),
    "bc7": (0x2001, True, 16, None, SEL_ID),
}


def texture(name, w, h, shape, kind, tile, log2=0):
    """(name, w, h, fmt, data, tile_mode, block height log2, comp_sel)"""
    fmt, block, bpu, enc, sel = KINDS[kind]
    seed = crc(name) & 255
    if kind == "bc7":
        lin = bc7_random(w, h, crc(name))
    else:
        lin = enc(rgba_of(w, h, shape, seed), seed)
    wu, hu = ((w + 3) // 4, (h + 3) // 4) if block else (w, h)
    if tile == "linear":
        pitch = (wu * bpu + 31) // 32 * 32
        rows = [lin[y * wu * bpu:(y + 1) * wu * bpu] + bytes(pitch - wu * bpu) for y in range(hu)]
        return (name, w, h, fmt, b"".join(rows), 1, 0, sel)
    return (name, w, h, fmt, swizzle(lin, wu, hu, bpu, 1 << log2), 0, log2, sel)


def bntx(textures):
    """A BNTX holding the given textures (little-endian)."""
    n = len(textures)
    info_at = 0x40
    brti_at = (info_at + 8 * n + 0xFF) // 0x100 * 0x100
    names_at = brti_at + 0x100 * n
    names = bytearray()
    name_offs = []
    for t in textures:
        nb = t[0].encode()
        name_offs.append(names_at + len(names))
        names += struct.pack("<H", len(nb)) + nb + b"\0"
        names += bytes(-len(names) % 4)
    ptrs_at = names_at + len(names)
    data_at = (ptrs_at + 8 * n + 0x1FF) // 0x200 * 0x200
    data = bytearray()
    offs = []
    for t in textures:
        offs.append(data_at + len(data))
        data += t[4] + bytes(-len(t[4]) % 0x200)
    out = bytearray(data_at)
    out[0:4] = b"BNTX"
    out[0x0C:0x0E] = b"\xff\xfe"
    out[0x20:0x24] = b"NX  "
    struct.pack_into("<IQ", out, 0x24, n, info_at)
    for i, (name, w, h, fmt, d, tile_mode, log2, sel) in enumerate(textures):
        p = brti_at + 0x100 * i
        struct.pack_into("<Q", out, info_at + 8 * i, p)
        out[p:p + 4] = b"BRTI"
        struct.pack_into("<BBHHHH2xIIiiiIII", out, p + 0x10, 0, 2, tile_mode, 0, 1, 1, fmt, 0, w, h, 1, 1, log2, 0)
        q = p + 0x10 + 0x2C + 20
        struct.pack_into("<IIIB", out, q, len(d), 512, sel, 1)
        struct.pack_into("<QQQ", out, q + 16, name_offs[i], 0, ptrs_at + 8 * i)
        struct.pack_into("<Q", out, ptrs_at + 8 * i, offs[i])
    out[names_at:names_at + len(names)] = names
    return bytes(out) + bytes(data)


# ---------------------------------------------------------------------------------------------
# The textures theme.py reads (by the names it asks for) and a few made-up ones

def texture_list():
    T = []
    add = lambda *a: T.append(texture(*a))
    # window corners
    add("Nt_WinBase_00^s", 16, 16, corner_fill(2, 7), "bc4", "block", 1)
    add("Nt_WinBaseS_00^s", 14, 14, corner_fill(1, 5), "rgba", "linear")
    add("Nt_WinLine_00^s", 16, 16, corner_line(3, 8, 2), "bc3", "block", 0)
    add("Nt_WinLineS_00^s", 12, 12, corner_line(0, 4, 1), "bc2", "linear")
    add("Nt_WinDecide_00^s", 20, 20, corner_fill(4, 10), "bgra", "block", 2)
    add("Nt_CursorS_00", 20, 20, bracket(2, 3, 12), "rgba", "block", 3)
    add("Nt_PauseCorner_00^s", 26, 26, corner_line(3, 6, 3), "bc4", "linear")
    add("CornerR3_00^s", 12, 12, corner_fill(1, 3), "r8", "block", 0)
    add("CornerLineR2_00^s", 10, 10, corner_line(1, 2, 1), "rg8", "linear")
    # category and effect icons
    shapes = [lambda s: star(s / 2, s / 2, s * 0.18, s * 0.42), lambda s: disc(s / 2, s / 2, s * 0.35),
              lambda s: ring(s / 2, s / 2, s * 0.2, s * 0.4), lambda s: diamond(s / 2, s / 2, s * 0.3, s * 0.42),
              lambda s: heart(s / 2, s * 0.45, s * 0.3), lambda s: cross(s / 2, s / 2, s * 0.4, s * 0.08),
              lambda s: union(disc(s * 0.35, s / 2, s * 0.2), disc(s * 0.65, s / 2, s * 0.2))]
    kinds = ["bc4", "bc3", "rgba", "bc7", "bc1", "r8", "bc2", "rgba_srgb", "bgra", "rg8"]
    cat = ["Nt_PauseIconL_00^s", "Nt_PauseIconL_01^s", "Nt_PauseIconL_02^s", "Nt_PauseIconL_03^s",
           "Nt_PauseIconL_04^s", "Nt_PauseIconL_05^s", "Nt_PauseIconL_06^s", "Nt_PauseIcon_08^s"]
    for i, n in enumerate(cat):
        add(n, 48, 48, shapes[i % len(shapes)](48), kinds[i % len(kinds)], "block" if i % 2 else "linear", i % 5)
    fx = ["Nt_PauseIconAttack_00^t", "Nt_PauseIconShieldUp_00^t", "Nt_PauseIconCool_00^t", "Nt_PauseIconHot_00^t",
          "Nt_PauseIconElect_00^t", "Nt_PauseIconFire_00^t", "Nt_PauseIconGoGo_00^t", "Nt_PauseIconNoise_00^t",
          "Nt_PauseIconGanbari_04^f", "Nt_PauseIconGanbariRe_00^t"]
    for i, n in enumerate(fx):
        w, h = (30, 26) if i == 3 else (32, 32)
        add(n, w, h, shapes[(i + 2) % len(shapes)](min(w, h)), kinds[(i + 3) % len(kinds)], "linear" if i % 3 else "block", i % 3)
    # stamps
    for i, n in enumerate(["Nt_StampIconDokuroL_00^s", "Nt_StampIconLeafL_00^s", "Nt_StampIconStoneL_00^s",
                           "Nt_StampIconTBoxL_00^s"]):
        add(n, 40, 40, shapes[(i + 4) % len(shapes)](40), ["bc4", "rgba", "bc3", "bc1"][i], "block", 2)
    add("Nt_StampSh_00^s", 56, 56, soft(28, 28, 27), "bc4", "block", 3)
    add("Nt_StampSh_01^s", 52, 52, soft(26, 26, 25), "r8", "linear")
    # map icons
    add("Nt_MapIconSh_00^s", 44, 44, soft(22, 22, 21), "bc4", "block", 2)
    add("Nt_MapIconBase_00^s", 36, 36, ring(18, 18, 10, 16), "bc3", "linear")
    add("Nt_MapIconMark_00^s", 28, 28, star(14, 14, 5, 12), "rgba", "block", 1)
    add("Nt_MapIconTown_00^s", 32, 32, diamond(16, 16, 12, 14), "bc1", "block", 1)
    add("Nt_MapIconCastle_00^s", 34, 30, union(diamond(17, 15, 14, 6), disc(17, 9, 6)), "bc2", "linear")
    add("Nt_MapIconMedal_00^s", 30, 30, ring(15, 15, 6, 13), "bc7", "block", 0)
    # markers
    add("Nt_MapPinNewFL_00", 36, 36, union(disc(18, 13, 10), diamond(18, 24, 5, 11)), "bc4", "block", 2)
    for i, n in enumerate(["Nt_MapPinB_00", "Nt_MapPinY_00", "Nt_MapPinG_00", "Nt_MapPinP_00"]):
        add(n, 40, 40, shapes[i](40), ["rgba", "bc3", "bc4", "bgra"][i], "linear" if i % 2 else "block", i)
    add("Nt_MapPinSh_00", 64, 64, soft(32, 32, 31), "bc4", "block", 4)
    add("Nt_MapPinSh_01", 48, 48, soft(24, 24, 22), "rgba", "linear")
    add("Nt_MapDeadIconL_00", 40, 40, cross(20, 20, 15, 4), "bc4", "block", 2)
    add("Nt_MapChallenge_00", 30, 30, ring(15, 15, 8, 13), "bc3", "block", 1)
    add("Nt_MapChallengeSh_00", 46, 46, soft(23, 23, 22), "r8", "block", 2)
    add("Nt_PlayerIcon_00", 30, 30, diamond(15, 15, 9, 14), "rgba", "block", 1)
    add("Nt_PlayerIconSh_00", 40, 40, soft(20, 20, 19), "bc4", "linear")
    # hearts, stamina, rupee
    add("Nt_HeartNew_00^f", 36, 32, heart(18, 15, 11), "bc4", "block", 2)
    add("Nt_HeartNewEmpty_00", 36, 32, union(heart(18, 15, 11)), "bc3", "linear")
    add("Nt_HeartNewS_00^d", 21, 18, heart(10.5, 8.5, 6.5), "rgba", "linear")
    add("Nt_GanbariLnnFull_00", 40, 40, ring(20, 20, 12, 18), "bc4", "block", 2)
    add("Nt_RupeeIconNew_00", 24, 32, diamond(12, 16, 8, 13), "bc1", "linear")
    # item tile marks (PaIconBtnSpIcon_00_TexPattern), burst icons, clock
    for i in range(12):
        add("Nt_SpIcon_%02d^t" % i, 24, 24, shapes[i % len(shapes)](24), kinds[i % len(kinds)], "block" if i % 2 else "linear", i % 3)
    for i, n in enumerate(["Nt_NumberIcon_02^s", "Nt_NumberIcon_03^s", "Nt_NumberIcon_05^s"]):
        add(n, 22, 22, shapes[(i + 1) % len(shapes)](22), ["bc4", "rgba", "bc3"][i], "block", 1)
    add("Nt_ClockIcon_00^s", 28, 28, union(ring(14, 14, 9, 12), diamond(14, 10, 1.5, 5)), "bc4", "block", 1)
    add("Dummy^r", 8, 8, disc(4, 4, 3), "rgba", "linear")
    # two textures of the same name: the later one wins
    add("Nt_MapIconMark_00^s", 28, 28, star(14, 14, 6, 13, 6), "bc4", "block", 1)
    return T


# ---------------------------------------------------------------------------------------------
# BFLYT

def _pane(magic, name, e, t=(0.0, 0.0), size=(0.0, 0.0), scale=(1.0, 1.0), alpha=255, extra=b""):
    nb = name.encode()[:23]
    body = struct.pack(e + "BBBB", 1, 4, alpha, 0) + nb + bytes(24 - len(nb)) + bytes(8)
    body += struct.pack(e + "fff", t[0], t[1], 0.0) + struct.pack(e + "fff", 0, 0, 0)
    body += struct.pack(e + "ff", *scale) + struct.pack(e + "ff", *size)
    sec = body + extra
    sec += bytes(-(len(sec) + 8) % 4)
    return magic + struct.pack(e + "I", len(sec) + 8) + sec


def bflyt(layout, materials, panes, big=False):
    """materials: [(name, black, white, [texture names])]; panes: list of ("pas1",) / ("pae1",) /
    (magic, name, t, size, scale, alpha[, text box dict])."""
    e = ">" if big else "<"
    texs = []
    for _n, _b, _w, ts in materials:
        for t in ts:
            if t not in texs:
                texs.append(t)
    secs = []
    secs.append(b"lyt1" + struct.pack(e + "I", 0x14) + bytes(12))
    names = b""
    offs = []
    for t in texs:
        offs.append(4 * len(texs) + len(names))
        names += t.encode() + b"\0"
    body = struct.pack(e + "HH", len(texs), 0) + struct.pack(e + "%dI" % len(texs), *offs) + names
    body += bytes(-(len(body) + 8) % 4)
    secs.append(b"txl1" + struct.pack(e + "I", len(body) + 8) + body)
    secs.append(b"fnl1" + struct.pack(e + "I", 0x18) + struct.pack(e + "HH", 1, 0) + struct.pack(e + "I", 4) + b"Font\0\0\0\0")
    recs = []
    for i, (n, black, white, ts) in enumerate(materials):
        nb = n.encode()
        idx = [texs.index(t) for t in ts]
        if n == "P_Icon_00" and layout == "PaMapIconEtc_00":
            idx.append(250)  # a texture reference past the list (skipped)
        flags = len(idx) | (0x5A << 8)
        rec = nb + bytes(28 - len(nb)) + struct.pack(e + "I", flags) + bytes(4) + bytes(black) + bytes(white)
        for k in idx:
            rec += struct.pack(e + "HBB", k, 0, 0)
        rec += bytes(20)  # texture transforms (not read)
        recs.append(rec)
    offs = []
    body = b""
    for r in recs:
        offs.append(8 + 4 + 4 * len(recs) + len(body))
        body += r
    body = struct.pack(e + "HH", len(recs), 0) + struct.pack(e + "%dI" % len(recs), *offs) + body
    body += bytes(-(len(body) + 8) % 4)
    secs.append(b"mat1" + struct.pack(e + "I", len(body) + 8) + body)
    mat_index = {m[0]: i for i, m in enumerate(materials)}
    for p in panes:
        if p[0] in ("pas1", "pae1"):
            secs.append(p[0].encode() + struct.pack(e + "I", 8))
            continue
        magic, name, t, size, scale, alpha = p[:6]
        extra = b""
        if magic == "pic1":
            extra = bytes([255, 255, 255, 255] * 4) + struct.pack(e + "HBB", mat_index.get(name, 0), 1, 0) + bytes(32)
        elif magic == "txt1":
            box = p[6] if len(p) > 6 else {}
            text = box.get("text", "12").encode("utf-16-le") + b"\0\0"
            tail = struct.pack(e + "HHHH", len(text), len(text), mat_index.get(box.get("material", name), 0), 0)
            tail += bytes([box.get("position", 0), 0, 0, 0])
            tail += struct.pack(e + "f", box.get("tilt", 0.0)) + struct.pack(e + "I", 8 + 76 + 0x4C)
            tail += bytes(box.get("top", (255, 255, 255, 255))) + bytes(box.get("bottom", (200, 200, 200, 255)))
            tail += struct.pack(e + "ffff", *box.get("fontSize", (20.0, 20.0)), 0.0, 0.0)
            tail += bytes(0x4C - len(tail)) + text
            extra = tail
        elif magic == "wnd1":
            extra = bytes(28)
        elif magic == "prt1":
            extra = struct.pack(e + "II", 0, 0) + b"PartName\0\0\0\0"
        secs.append(_pane(magic.encode(), name, e, t, size, scale, alpha, extra))
    secs.append(b"grp1" + struct.pack(e + "I", 0x24) + b"RootGroup" + bytes(0x24 - 8 - 9))
    data = b"".join(secs)
    bom = b"\xfe\xff" if big else b"\xff\xfe"
    return b"FLYT" + bom + struct.pack(e + "HIIH", 0x14, 0x08000000, 0x14 + len(data), len(secs)) + b"\0\0" + data


# ---------------------------------------------------------------------------------------------
# BFLAN

def bflan(entries, files=(), big=False):
    """entries: [(name, [tag])]; tag: ("FLMC", [(target, curve type, [(frame, value[, slope])])]) or
    ("FLTP", [(frame, file index)])."""
    e = ">" if big else "<"
    nfiles = len(files)
    fn_offs, names = [], b""
    for f in files:
        fn_offs.append(4 * nfiles + len(names))
        names += f.encode() + b"\0"
    head_len = 20 + 4 * nfiles + len(names)
    head_len += -head_len % 4
    ent_blobs = []
    for name, tags in entries:
        tag_blobs = []
        for kind, items in tags:
            if kind == "FLMC":
                tgts = []
                for target, ctype, keys in items:
                    k = b""
                    for key in keys:
                        if ctype == 2:
                            k += struct.pack(e + "fff", key[0], key[1], key[2] if len(key) > 2 else 0.0)
                        else:
                            k += struct.pack(e + "fHH", key[0], int(key[1]), 0)
                    tgts.append(bytes([0, target, ctype, 0]) + struct.pack(e + "HH", len(keys), 0) + struct.pack(e + "I", 12) + k)
            else:
                k = b"".join(struct.pack(e + "fHH", f, idx, 0) for f, idx in items)
                tgts = [bytes([0, 0, 1, 0]) + struct.pack(e + "HH", len(items), 0) + struct.pack(e + "I", 12) + k]
            off = 8 + 4 * len(tgts)
            offs, body = [], b""
            for t in tgts:
                offs.append(off + len(body))
                body += t
            tag_blobs.append(kind.encode() + bytes([len(tgts), 0, 0, 0]) + struct.pack(e + "%dI" % len(tgts), *offs) + body)
        nb = name.encode()
        off = 32 + 4 * len(tag_blobs)
        offs, body = [], b""
        for t in tag_blobs:
            offs.append(off + len(body))
            body += t
        ent = nb + bytes(28 - len(nb)) + bytes([len(tag_blobs), 0, 0, 0]) + struct.pack(e + "%dI" % len(tag_blobs), *offs) + body
        ent_blobs.append(ent + bytes(-len(ent) % 4))
    table_at = head_len
    pos = table_at + 4 * len(ent_blobs)
    ent_offs = []
    for b in ent_blobs:
        ent_offs.append(pos)
        pos += len(b)
    body = struct.pack(e + "HBBHH", 20, 0, 0, nfiles, len(entries)) + struct.pack(e + "I", table_at)
    body += struct.pack(e + "%dI" % nfiles, *fn_offs) + names
    body += bytes(head_len - 8 - len(body))
    body += struct.pack(e + "%dI" % len(ent_offs), *ent_offs) + b"".join(ent_blobs)
    pai1 = b"pai1" + struct.pack(e + "I", len(body) + 8) + body
    pat1 = b"pat1" + struct.pack(e + "I", 0x20) + bytes(0x18)
    data = pat1 + pai1
    bom = b"\xfe\xff" if big else b"\xff\xfe"
    return b"FLAN" + bom + struct.pack(e + "HIIH", 0x14, 0x08000000, 0x14 + len(data), 2) + b"\0\0" + data


# ---------------------------------------------------------------------------------------------
# The layouts and animations

def mat(name, textures=(), white=None, black=(0, 0, 0, 0)):
    return (name, black, white or color(name), list(textures))


def layouts():
    L = {}
    plain = lambda *names: [mat(n) for n in names]
    L["AppSystemWindow_00"] = (plain("P_BG_03"), [])
    L["Pa_AppMapOpenEf_00"] = ([mat("P_DummyMapOpenBg_00", white=(12, 20, 28, 200))], [])
    L["AppMap_00"] = (plain("T_Text_00", "T_Name_00"), [])
    L["PaAppMapCursor_00"] = (plain("T_Name_00"), [])
    L["AppCamera_00"] = (plain("T_Full_00"), [])
    L["MessageGet_00"] = (plain("T_Text_00"), [])
    L["PauseMenu_00"] = ([mat("T_New_00", white=(250, 210, 60, 255))], [])
    L["PaIconBtn_00"] = ([
        mat("W_Base_01LT", ["Nt_WinBase_00^s"], (30, 30, 34, 220), (8, 8, 8, 0)),
        mat("W_Base_01C", [], (30, 30, 34, 220)),
        mat("W_BaseLine_00LT", ["Nt_WinLine_00^s"], (180, 170, 140, 160)),
        mat("T_ItemNum_00", [], (255, 255, 255, 255)),
        mat("Window_00LT", ["Nt_CursorS_00"], (255, 236, 120, 255)),
        mat("W_Equip_02LT", ["Nt_WinBaseS_00^s"], (40, 90, 150, 230)),
        mat("W_Equip_02C", [], (40, 90, 150, 230)),
    ], [
        ("pan1", "RootPane", (0, 0), (128, 128), (1, 1), 255), ("pas1",),
        ("pan1", "N_Base_00", (0.5, -1.25), (0, 0), (1, 1), 255), ("pas1",),
        ("wnd1", "W_BaseLine_00", (0, 0), (121.6, 118.4), (1, 1), 255),
        ("pae1",),
        ("prt1", "Pa_Icon_00", (0, 6.3), (96, 96), (1, 1), 255),
        ("prt1", "Pa_SpIcon_00", (-42.1, 41.7), (30, 30), (1, 1), 255),
        ("prt1", "Pa_Param_00", (20.2, -44.4), (60, 24), (1, 1), 255),
        ("txt1", "T_Kakeru_00", (-30, -44), (16, 20), (1, 1), 255, {"material": "T_ItemNum_00", "text": "x"}),
        ("txt1", "T_ItemNum_00", (-10.5, -44), (40, 24), (1, 1), 255),
        ("pae1",),
    ])
    L["PaCommonBtnThin_00"] = ([
        mat("W_Base_00C", [], (70, 66, 58, 240)),
        mat("W_Base_00LT", ["Nt_WinBase_00^s"], (70, 66, 58, 240)),
        mat("W_Base_01LT", ["Nt_WinBaseS_00^s"], (24, 24, 26, 200), (5, 5, 5, 10)),
        mat("W_Base_01C", [], (24, 24, 26, 200)),
        mat("W_BaseLine_01LT", ["Nt_WinLineS_00^s"], (220, 210, 170, 255)),
        mat("W_BaseLine_02LT", ["Nt_WinLine_00^s"], (120, 116, 100, 130)),
        mat("W_BaseLine_02C", [], (90, 88, 80, 255)),
        mat("W_Decide_00LT", ["Nt_WinDecide_00^s"], (255, 230, 140, 60)),
        mat("W_Decide_00C", [], (255, 230, 140, 60)),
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
    ], [])
    L["PaCategoryBtnS_00"] = ([mat("P_Icon_00", ["Nt_PauseIconL_00^s"], (236, 228, 200, 255)),
                               mat("P_Line_00", ["Nt_PauseCorner_00^s"], (255, 240, 160, 255))], [])
    L["PaHeartTraceGaugeSlim_00"] = ([mat("P_Full_01", ["Nt_HeartNew_00^f"], (230, 40, 40, 255)),
                                      mat("Nt_HeartNewEmpty_00", ["Nt_HeartNewEmpty_00"], (60, 30, 30, 200))], [])
    L["PaGanbariGauge_01"] = ([mat("P_FullL_00", ["Nt_GanbariLnnFull_00"], (80, 220, 90, 255))], [])
    L["PauseMenuInfo_00"] = ([mat("P_Icon_00", ["Nt_RupeeIconNew_00"], (90, 200, 120, 255))], [])
    L["PaMapIconPlayer_00"] = ([mat("P_IconSh_00", ["Nt_PlayerIconSh_00"], (0, 0, 0, 140)),
                                mat("P_Icon_00", ["Nt_PlayerIcon_00"], (255, 250, 210, 255))], [])
    icon3 = lambda: [mat("P_Sh_00", ["Nt_MapIconSh_00^s"], (0, 0, 0, 150)),
                     mat("P_Icon_01", ["Nt_MapIconBase_00^s"]), mat("P_Icon_00", ["Nt_MapIconMark_00^s"])]
    for n in ["PaMapIconDungeon_00", "PaMapIconTower_00"]:
        L[n] = (icon3(), [])
    for n in ["PaMapIconLabo_00", "PaMapIconStartPoint_00", "PaMapIconRemainsWind_00", "PaMapIconRemainsWater_00",
              "PaMapIconRemainsFire_00", "PaMapIconRemainsElectric_00"]:
        L[n] = (icon3()[:2], [])
    L["PaMapIconHatago_00"] = ([mat("P_Icon_00", ["Nt_MapIconTown_00^s"])], [])
    L["PaMapIconVillage_00"] = ([mat("P_Icon_00", ["Nt_MapIconTown_00^s"], (200, 180, 120, 255))], [])
    L["PaMapIconCastle_00"] = ([mat("P_Icon_00", ["Nt_MapIconCastle_00^s"])], [])
    L["PaMapIconEtc_00"] = ([mat("P_Icon_00", ["Nt_MapIconMark_00^s"])], [])
    # P_Sh_06 without a texture: theme.py leaves that layer out
    L["PaMapIconWarpDLC_00"] = ([mat("P_Sh_06"), mat("P_Icon_07", ["Nt_MapIconMedal_00^s"]),
                                 mat("P_Icon_00", ["Nt_MapIconMark_00^s"])], [])
    pin_mats = [mat("P_Stamp_00", ["Nt_StampIconDokuroL_00^s"], (255, 120, 60, 255)),
                mat("P_StampSh_00", ["Nt_StampSh_00^s"], (0, 0, 0, 160)),
                mat("P_Icon_09", ["Nt_MapPinNewFL_00"], (240, 70, 60, 255)),
                mat("P_Sh_06", ["Nt_MapPinSh_00"], (255, 60, 40, 200)),
                mat("P_Icon_10", ["Nt_MapPinB_00"], (70, 120, 250, 255)),
                mat("P_Sh_08", ["Nt_MapPinSh_00"], (60, 100, 255, 190)),
                mat("P_Icon_24", ["Nt_MapPinY_00"], (250, 200, 50, 255)),
                mat("P_Sh_09", ["Nt_MapPinSh_01"], (255, 190, 40, 210)),
                mat("P_Icon_25", ["Nt_MapPinG_00"], (70, 220, 90, 255)),
                mat("P_Sh_10", ["Nt_MapPinSh_00"], (60, 230, 80, 220)),
                mat("P_Icon_26", ["Nt_MapPinP_00"], (180, 90, 240, 255)),
                mat("P_Sh_11", ["Nt_MapPinSh_01"], (170, 80, 255, 255)),
                mat("P_IconDead_00", ["Nt_MapDeadIconL_00"], (230, 30, 30, 255)),
                mat("P_Icon_08", ["Nt_MapChallenge_00"], (255, 220, 90, 255)),
                mat("P_Sh_07", ["Nt_MapChallengeSh_00"], (0, 0, 0, 170))]
    pin = lambda n, s, sc=1.0, a=255, t=(0, 0): ("pic1", n, t, (s, s), (sc, sc), a)
    L["PaMapIconBtn_00"] = (pin_mats, [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pan1", "N_MapPin_00", (1.5, -2), (0, 0), (1, 1), 255), ("pas1",),
        pin("P_Sh_06", 50, 1.0, 180), pin("P_Icon_09", 36, 1.0, 255), ("pae1",),
        ("pan1", "N_MapPin_01", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        pin("P_Sh_08", 80, 0.9, 200), pin("P_Icon_10", 40, 0.75, 230), ("pae1",),
        ("pan1", "N_MapPin_02", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        pin("P_Sh_09", 30, 1.0, 255), pin("P_Icon_24", 48, 1.0), ("pae1",),
        ("pan1", "N_MapPin_03", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        pin("P_Sh_10", 120, 1.0, 255), pin("P_Icon_25", 36, 0.5), ("pae1",),
        ("pan1", "N_MapPin_04", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        pin("P_Sh_11", 70, 1.0, 101), pin("P_Icon_26", 33.3, 1.0, 250), ("pae1",),
        pin("P_Stamp_00", 40, 1.0), pin("P_StampSh_00", 56, 1.1, 128),
        pin("P_IconDead_00", 40, 1.0), ("pan1", "N_IconChallenge_00", (3, 3), (0, 0), (1, 1), 255), ("pas1",),
        pin("P_Icon_08", 30, 1.2), pin("P_Sh_07", 44, 1.0, 230), ("pae1",),
        # a second pane of the name: the later one is the one theme.py uses
        pin("P_Sh_06", 64, 1.0, 190),
        ("pae1",),
    ])
    L["PaMapIconChallenge_00"] = ([mat("P_Icon_00", ["Nt_MapChallenge_00"], (255, 200, 80, 255)),
                                   mat("P_Sh_00", ["Nt_MapChallengeSh_00"], (0, 0, 0, 150))],
                                  [pin("P_Icon_00", 30, 1.0), pin("P_Sh_00", 46, 1.0, 240)])
    L["PaIconBtnSpIcon_00"] = ([mat("P_Icon_00", ["Nt_SpIcon_00^t"], (255, 255, 255, 255))], [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pic1", "P_Icon_00", (1.1, -0.9), (33.3, 33.3), (1, 1), 255), ("pae1",)])
    L["PaPauseInfoParam_04"] = ([mat("P_Icon_00", ["Nt_HeartNew_00^f"], (235, 50, 50, 255)),
                                 mat("P_IconInv_00", ["Nt_HeartNew_00^f"], (90, 90, 90, 160))], [
        ("pic1", "P_Icon_00", (0, 0), (36, 32), (1, 1), 255),
        ("pic1", "P_Icon_01", (38.4, 0), (36, 32), (1, 1), 255)])
    L["PaPauseInfoParamCook_00"] = ([mat("P_ExHeart_00", ["Nt_HeartNew_00^f"], (250, 220, 60, 255)),
                                     mat("P_ClockIcon_00", ["Nt_ClockIcon_00^s"], (240, 240, 230, 255)),
                                     mat("T_CookTime_00", [], (255, 255, 255, 255))], [
        ("pic1", "P_ClockIcon_00", (10, 0), (28, 28), (0.85, 0.85), 255),
        ("txt1", "T_CookTime_00", (43.7, 0), (60, 24), (1, 1), 255),
        ("prt1", "Pa_SpIcon_00", (80, 0), (30, 30), (1, 1), 255),
        ("prt1", "Pa_SpIcon_01", (104.5, 0), (30, 30), (1, 1), 255),
        ("prt1", "Pa_SpIcon_02", (129, 0), (30, 30), (1, 1), 255),
        ("pic1", "P_ExHeart_00", (160, 0), (36, 32), (1, 1), 255)])
    L["PaIconParamLB_00"] = ([mat("W_SubBase_00C", [], (0, 0, 0, 255)),
                              mat("P_NumberIcon_00", ["Nt_NumberIcon_02^s"], (255, 250, 230, 255)),
                              mat("T_Num_00", [], (250, 240, 200, 255)),
                              mat("P_HeartMark_00", ["Nt_HeartNewS_00^d"], (64, 3, 3, 255))], [
        ("pan1", "RootPane", (0, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("wnd1", "W_SubBase_00", (0, 0), (58.5, 22.0), (1, 1), 255),
        ("txt1", "T_Num_00", (1.2, 0.3), (50, 20), (1, 1), 255,
         {"top": (255, 200, 100, 255), "fontSize": (17.6, 20.0), "tilt": 0.0, "position": 0 | (1 << 2)}),
        ("pic1", "P_NumberIcon_00", (24, 14), (22, 22), (0.8, 0.8), 255),
        ("wnd1", "W_BaseLine_00", (0, 0), (58.5, 22.0), (1, 1), 8),
        ("pan1", "N_HeartMarkOff_00", (-20.5, 0), (0, 0), (1, 1), 255), ("pas1",),
        ("pic1", "P_HeartMark_00", (2.25, -0.75), (20, 18), (0.9, 0.9), 255), ("pae1",),
        ("pae1",)])
    return L


def animations():
    A = {}
    step = lambda *kv: [(f, v) for f, v in kv]
    A["PaIconBtn_00_Select"] = (bflan([
        ("W_BaseLine_00LT", [("FLMC", [(4, 2, [(0, 180.0), (1, 255.0), (2, 200.0)]),
                                       (5, 2, [(0, 170.0), (1, 230.5), (2, 100.0)]),
                                       (6, 2, [(0, 140.0), (1, 64.5), (2, 10.0)]),
                                       (7, 1, step((0, 160), (1, 255)))])]),
        ("W_Base_01LT", [("FLMC", [(3, 1, step((0, 0), (2, 40))), (4, 2, [(0, 10.0), (2, 210.0)])])]),
        ("W_Base_01C", [("FLMC", [(4, 2, [(0, 300.0)]), (5, 2, [(0, -20.0)]), (7, 2, [(0, 250.0), (2, 255.0)])])]),
    ]), False)
    color_anim = lambda big: (bflan([
        ("P_Icon_00", [("FLMC", [(4, 1, step((0, 90), (1, 160), (2, 250))), (5, 1, step((0, 90), (2, 220))),
                                 (6, 2, [(0, 120.0), (2, 60.0)]), (0, 1, step((2, 30)))])]),
        ("P_Icon_01", [("FLMC", [(4, 1, step((0, 60), (2, 240))), (7, 2, [(0, 128.0), (2, 255.0)])])]),
        ("P_Sh_00", [("FLMC", [(7, 2, [(0, 100.0), (1, 140.0), (2, 180.0)])])]),
    ]), big)
    for n in ["PaMapIconDungeon_00", "PaMapIconTower_00", "PaMapIconLabo_00", "PaMapIconStartPoint_00",
              "PaMapIconRemainsWind_00", "PaMapIconRemainsWater_00", "PaMapIconRemainsFire_00",
              "PaMapIconRemainsElectric_00"]:
        A[n + "_Color"] = color_anim(n == "PaMapIconRemainsFire_00")
    sp_files = ["Dummy^r"] + ["Nt_SpIcon_%02d^t" % i for i in range(12)]
    keys = [(float(f), 1 + (f % 12)) for f in range(20)] + [(7.9, 12), (5.0, 3)]
    A["PaIconBtnSpIcon_00_TexPattern"] = (bflan([
        ("P_Icon_00", [("FLTP", keys),
                       ("FLMC", [(4, 2, [(0, 40.0), (19, 250.0)]), (5, 2, [(0, 250.0), (19, 30.0)]),
                                 (6, 1, step((0, 200), (10, 120))), (1, 2, [(0, 0.0), (19, 60.0)])])]),
        ("N_Other_00", []),
    ], sp_files), False)
    A["PaIconParamLB_00_Number"] = (bflan([
        ("P_NumberIcon_00", [("FLTP", [(0.0, 0), (1.0, 1), (2.0, 2), (3.0, 3)])])],
        ["Dummy^r", "Nt_NumberIcon_02^s", "Nt_NumberIcon_03^s", "Nt_NumberIcon_05^s"]), False)
    st_files = ["Dummy^r", "Nt_PauseIconL_00^s", "Nt_PauseIconL_01^s", "Nt_PauseIconL_02^s", "Nt_PauseIconL_05^s",
                "Nt_PauseIconL_06^s", "Nt_StampIconTBoxL_00^s", "Nt_StampIconDokuroL_00^s", "Nt_StampIconLeafL_00^s",
                "Nt_StampIconStoneL_00^s", "Nt_StampSh_00^s", "Nt_StampSh_01^s"]
    A["PaMapIconBtn_00_TexPattern"] = (bflan([
        ("P_Stamp_00", [("FLTP", [(34.0, 7), (15.0, 2), (15.0, 1), (16.0, 2), (17.0, 3), (18.0, 4), (19.0, 5),
                                  (20.0, 6), (35.0, 8), (36.0, 9), (0.0, 0)])]),
        ("P_StampSh_00", [("FLTP", [(0.0, 10), (34.0, 11)])]),
        ("P_Icon_09", [("FLMC", [(4, 1, step((0, 1)))])]),
    ], st_files), True)
    return A


def break_inputs(L, A, T):
    """The --theme-broken variant: pieces missing or unusable, so the problem messages are compared
    too (a missing layout, animation, material, pane, texture, texture-pattern frame; materials
    without a texture; a transparent material)."""
    del L["PaMapIconHatago_00"]
    L["PaMapIconWarpDLC_00"] = ([m for m in L["PaMapIconWarpDLC_00"][0] if m[0] != "P_Icon_07"], [])
    mats, panes = L["PaMapIconBtn_00"]
    L["PaMapIconBtn_00"] = (mats, [p for p in panes if len(p) < 2 or p[1] != "P_Icon_26"])
    for layout, name in (("PaHeartTraceGaugeSlim_00", "P_Full_01"), ("PaMapIconCastle_00", "P_Icon_00")):
        L[layout] = ([mat(m[0], [], m[2], m[1]) if m[0] == name else m for m in L[layout][0]], L[layout][1])
    L["PauseMenuInfo_00"] = ([mat("P_Icon_00", ["Nt_RupeeIconNew_00"], (90, 200, 120, 0))], [])
    del A["PaIconBtn_00_Select"]
    data, big = A["PaIconBtnSpIcon_00_TexPattern"]
    sp_files = ["Dummy^r"] + ["Nt_SpIcon_%02d^t" % i for i in range(12)]
    A["PaIconBtnSpIcon_00_TexPattern"] = (bflan([
        ("P_Icon_00", [("FLTP", [(float(f), 1 + (f % 12)) for f in range(19)])])], sp_files), big)
    T[:] = [t for t in T if t[0] != "Nt_ClockIcon_00^s"]


def common_sblarc(formats, broken=False):
    files = {}
    big = {"AppCamera_00", "PaMapIconBtn_00"}
    L, A, T = layouts(), animations(), texture_list()
    if broken:
        break_inputs(L, A, T)
    for name, (mats, panes) in L.items():
        files["blyt/%s.bflyt" % name] = bflyt(name, mats, panes, name in big)
    for name, (data, _big) in A.items():
        files["anim/%s.bflan" % name] = data
    files["timg/__Combined.bntx"] = bntx(T)
    return formats.yaz0_compress_stored(formats.sarc_build(files))


# ---------------------------------------------------------------------------------------------
# Fonts

def glyph_shape(i, cw, ch):
    """A made-up glyph: bars, rings, diagonals, two parts; returns a coverage function."""
    k = i % 7
    w = 3 + (i * 5) % 14
    x0 = 1 + (i % 3)
    top, bot = 3 + i % 4, ch - 2 - (i % 3)
    if k == 0:
        return lambda x, y: (x >= x0) & (x < x0 + w) & (y >= top) & (y < bot)
    if k == 1:
        cx, cy, r = x0 + w / 2, (top + bot) / 2, max(2.5, w / 2)
        return ring(cx, cy, r * 0.45, r)
    if k == 2:
        return lambda x, y: (np.abs((x - x0) - (y - top) * w / (bot - top)) < 1.6) & (y >= top) & (y < bot)
    if k == 3:
        return lambda x, y: ((x >= x0) & (x < x0 + w) & (((y >= top) & (y < top + 3)) | ((y >= bot - 3) & (y < bot))))
    if k == 4:
        return union(disc(x0 + 2.5, top + 3, 2.4), disc(x0 + w - 2.5, bot - 3, 2.4))
    if k == 5:
        return diamond(x0 + w / 2, (top + bot) / 2, max(2, w / 2), (bot - top) / 2)
    return lambda x, y: ((x >= x0) & (x < x0 + 2.2) & (y >= top) & (y < bot)) | ((y >= bot - 2) & (y < bot) & (x >= x0) & (x < x0 + w))


def bffnt(formats, bcn, bffnt_mod):
    cw, ch, cpr, sw, sh = 20, 24, 6, 128, 512
    y0, nsheets, height, baseline = 1, 2, 26, 19
    pitch_x, pitch_y = sw // cpr, ch + 1
    cpc = (sh - y0) // pitch_y
    per = cpr * cpc
    nglyphs = per + 30
    covs = [np.zeros((sh, sw)) for _ in range(nsheets)]
    for g in range(nglyphs):
        s, r = divmod(g, per)
        row, col = divmod(r, cpr)
        cov = coverage(cw, ch, glyph_shape(g, cw, ch))
        yy, xx = y0 + row * pitch_y, col * pitch_x
        covs[s][yy:yy + ch, xx:xx + cw] = cov
    sheets, decoded = [], []
    for c in covs:
        v = np.clip(np.round(c * 255), 0, 255).astype(np.uint8)[::-1]  # stored upside down
        lin = bc4(np.stack([v] * 4, -1), 0)
        sheets.append(swizzle(lin, sw // 4, sh // 4, 8, 16))
        img = np.frombuffer(bcn.bc4(lin, sw // 4, sh // 4), np.uint8).reshape(sh, sw, 4)[::-1, :, 0]
        decoded.append(bytes(img.tobytes()))
    widths = []
    for g in range(nglyphs):
        s, r = divmod(g, per)
        row, col = divmod(r, cpr)
        ink = bffnt_mod._ink_width(decoded[s], sw, sh, col * pitch_x, y0 + row * pitch_y, cw, ch)
        widths.append(((g % 4) - 1, ink, ink + 2 + g % 3))
    blocks = []
    finf = b"FINF" + struct.pack("<I", 0x20) + struct.pack("<BBBBHHbBBB", 1, height, cw, 20, 28, 0, 0, 10, 12, 1)
    blocks.append(finf + bytes(0x20 - len(finf)))
    sheet_off = 0x100
    tglp = b"TGLP" + struct.pack("<I", 0x20) + struct.pack("<BBBBIHHHHHHI", cw, ch, nsheets, 0, len(sheets[0]),
                                                           baseline, 0x400C, cpr, cpc, sw, sh, sheet_off)
    blocks.append(tglp)
    cwdh = b"CWDH" + struct.pack("<I", 0) + struct.pack("<HHI", 0, nglyphs - 1, 0)
    cwdh += b"".join(struct.pack("<bBB", *w) for w in widths)
    cwdh += bytes(-len(cwdh) % 4)
    blocks.append(cwdh[:4] + struct.pack("<I", len(cwdh)) + cwdh[8:])

    def cmap(lo, hi, method, data):
        b = b"CMAP" + struct.pack("<I", 0) + struct.pack("<IIHHI", lo, hi, method, 0, 0) + data
        b += bytes(-len(b) % 4)
        return b[:4] + struct.pack("<I", len(b)) + b[8:]
    blocks.append(cmap(0x20, 0x7E, 0, struct.pack("<H", 0)))
    table = []
    for c in range(0xA0, 0x100):
        g = 95 + (c - 0xA0)
        table.append(0xFFFF if c % 17 == 0 else 0 if c == 0xA0 else 3 if c == 0xB7 else g)
    blocks.append(cmap(0xA0, 0xFF, 1, struct.pack("<%dH" % len(table), *table)))
    scan = [(0x2026, nglyphs - 2), (0x1F600, nglyphs - 1), (0x3000, nglyphs + 300), (0x2122, 0xFFFF),
            (0x41, per + 5)]
    blocks.append(cmap(0, 0xFFFF, 2, struct.pack("<HH", len(scan), 0) + b"".join(struct.pack("<IHH", c, g, 0) for c, g in scan)))
    head_len = 0x14 + sum(len(b) for b in blocks)
    data_at = sheet_off + 3 * 512  # the sheets sit 3 GOBs after the offset in the header
    assert head_len <= data_at, head_len
    body = b"".join(blocks)
    pad = bytes(data_at - head_len)
    data = body + pad + b"".join(sheets)
    head = b"FFNT" + b"\xff\xfe" + struct.pack("<HIIH", 0x14, 0x04010000, 0x14 + len(data), len(blocks)) + b"\0\0"
    return head + data


def write_fonts(root, formats, write, broken=False):
    import importlib
    bcn = importlib.import_module("jinx_companion_assets.bcn")
    bffnt_mod = importlib.import_module("jinx_companion_assets.bffnt")
    fonts = importlib.import_module("jinx_companion_assets.fonts")
    arc = formats.sarc_build({"Other_00.bffnt" if broken else "Normal_00.bffnt": bffnt(formats, bcn, bffnt_mod)})
    write(root + "/Font/Font_US.sbfarc", formats.yaz0_compress_stored(arc))
    rng = np.random.default_rng(7)
    payload = rng.integers(0, 256, 977, dtype=np.uint8).tobytes()  # made-up table data
    otf = (b"OTTO" + struct.pack(">HHHH", 1, 16, 0, 0) +  # a font with one table holding it
           struct.pack(">4sIII", b"CFF ", 0, 28, len(payload)) + payload)
    glyphs = fonts.obfuscate(otf, 0x5EED1234)
    if broken:
        glyphs = glyphs[:8] + bytes(b ^ 0x55 for b in glyphs[8:])
    write(root + "/Font/ZeldaGlyphs-v2-Deco.sbfotf", formats.yaz0_compress_stored(glyphs))
