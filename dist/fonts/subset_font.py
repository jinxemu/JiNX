#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Makes NotoSansCJKjp-Bold-Subset.otf, the font of the Steam shortcut art (src/steam_shortcuts/art.cpp),
# from Noto Sans CJK JP Bold 2.004 (https://github.com/notofonts/noto-cjk, Sans/OTF/Japanese/,
# SIL OFL 1.1). Kept: Latin, Greek, Cyrillic, common symbols, kana, and every character of
# JIS X 0208, GB 2312, Big5 and KS X 1001 (kanji/hanzi/hanja and 2350 Hangul syllables).
#   python3 -m pip install fonttools
#   python3 subset_font.py NotoSansCJKjp-Bold.otf NotoSansCJKjp-Bold-Subset.otf

import sys

from fontTools import subset

RANGES = [(0x20, 0x7E), (0xA0, 0x24F), (0x370, 0x3FF), (0x400, 0x4FF), (0x1E00, 0x1EFF),
          (0x2000, 0x206F), (0x2070, 0x209F), (0x20A0, 0x20BF), (0x2100, 0x215F),
          (0x2160, 0x218F), (0x2190, 0x21FF), (0x2200, 0x22FF), (0x2460, 0x24FF),
          (0x2500, 0x257F), (0x25A0, 0x25FF), (0x2600, 0x26FF), (0x2700, 0x27BF),
          (0x3000, 0x30FF), (0x3130, 0x318F), (0x31F0, 0x31FF), (0x3200, 0x32FF),
          (0xFF00, 0xFFEF)]


def codepoints():
    cps = set()
    for a, b in RANGES:
        cps.update(range(a, b + 1))
    for enc in ("euc_jp", "gb2312", "big5", "euc_kr"):
        for hi in range(0x81, 0xFF):
            for lo in range(0x40, 0xFF):
                try:
                    cps.update(ord(c) for c in bytes([hi, lo]).decode(enc))
                except UnicodeDecodeError:
                    pass
    return sorted(cps)


def main():
    options = subset.Options()
    options.layout_features = ["kern"]
    options.hinting = False
    options.name_IDs = ["*"]
    options.name_languages = ["*"]
    options.drop_tables += ["VORG", "vhea", "vmtx", "BASE"]
    font = subset.load_font(sys.argv[1], options)
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=codepoints())
    subsetter.subset(font)
    subset.save_font(font, sys.argv[2], options)


if __name__ == "__main__":
    main()
