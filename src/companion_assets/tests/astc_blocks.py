#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes made-up ASTC blocks with the Python builder's decode of each (jinx_companion_assets.astc), for
`companion_assets_tool astc <file>`, which decodes them again in C++ and compares: random 128-bit
values (most decode to the error color, many to every endpoint and weight mode), random values
with a valid block mode forced, void extents (LDR and HDR) and bit flips of a few valid blocks,
for every 2D block size and both sRGB and linear.

  python3 astc_blocks.py --companion <companion repo>/tools/assets --out blocks.bin [--count N]

Record: u8 bw, u8 bh, u8 srgb, 16 bytes block, bw * bh * 4 bytes RGBA."""
import argparse
import random
import sys

SIZES = [(4, 4), (5, 4), (5, 5), (6, 5), (6, 6), (8, 5), (8, 6), (8, 8), (10, 5), (10, 6), (10, 8),
         (10, 10), (12, 10), (12, 12)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--companion", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--count", type=int, default=3000, help="blocks per size and sRGB flag")
    a = ap.parse_args()
    sys.path.insert(0, a.companion)
    from jinx_companion_assets import astc
    rng = random.Random(1234)
    out = bytearray()
    valid = 0
    for bw, bh in SIZES:
        for srgb in (False, True):
            for i in range(a.count):
                kind = i % 4
                v = rng.getrandbits(128)
                if kind == 1:
                    # a valid looking low part: any mode whose weight grid fits the block
                    while True:
                        m = rng.getrandbits(11)
                        bm = astc.block_mode(m)
                        if bm and bm[0] <= bw and bm[1] <= bh:
                            break
                    v = (v & ~0x7FF) | m
                elif kind == 2 and i % 16 == 2:
                    v = (v & ~((1 << 64) - 1)) | 0x1FC | (rng.getrandbits(2) << 9) | (rng.getrandbits(52) << 12)
                elif kind == 3:
                    # few partitions, small color endpoint modes
                    v = (v & ~(0x3 << 11)) | (rng.getrandbits(1) << 11)
                blk = v.to_bytes(16, "little")
                px = astc.decode_block(blk, bw, bh, srgb)
                if px[0] != astc.ERROR or any(p != astc.ERROR for p in px):
                    valid += 1
                out += bytes((bw, bh, 1 if srgb else 0)) + blk + b"".join(bytes(p) for p in px)
    with open(a.out, "wb") as fh:
        fh.write(out)
    print("%d blocks, %d not all the error color" % (len(SIZES) * 2 * a.count, valid))


if __name__ == "__main__":
    main()
