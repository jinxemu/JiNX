# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-2.0-or-later
"""Print the first instruction words at given offsets of an NSO's text segment.
usage: python3 -I nso_words.py <nso> <hexoff> [<hexoff> ...]"""
import struct, sys


def lz4_block(src, size):
    dst = bytearray()
    i = 0
    while i < len(src):
        tok = src[i]; i += 1
        lit = tok >> 4
        if lit == 15:
            while True:
                b = src[i]; i += 1; lit += b
                if b != 255: break
        dst += src[i:i + lit]; i += lit
        if i >= len(src) or len(dst) >= size: break
        off = src[i] | (src[i + 1] << 8); i += 2
        ml = tok & 15
        if ml == 15:
            while True:
                b = src[i]; i += 1; ml += b
                if b != 255: break
        ml += 4
        s = len(dst) - off
        for k in range(ml):
            dst.append(dst[s + k])
    return bytes(dst)


data = open(sys.argv[1], "rb").read()
assert data[:4] == b"NSO0"
flags = struct.unpack_from("<I", data, 0xC)[0]
foff, moff, dsize = struct.unpack_from("<III", data, 0x10)
csize = struct.unpack_from("<I", data, 0x60)[0]
raw = data[foff:foff + csize]
text = lz4_block(raw, dsize) if flags & 1 else raw
for a in sys.argv[2:]:
    o = int(a, 16) - moff
    w = struct.unpack_from("<4I", text, o)
    print(a, " ".join("0x%08x" % x for x in w))
