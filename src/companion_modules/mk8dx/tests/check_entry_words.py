# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify the build ID and the fingerprints of both hook sites (logic.hpp: kFrameHookHash, kKartCalcHash, the
FNV-1a 64 of the site's first two words as little-endian bytes) against the player's own 4.0.1 main NSO (NSO header
module id, nso_words.py). Skips (exit 0) when the NSO is absent.
usage: python3 -I check_entry_words.py <logic.hpp> <nso_words.py> <main NSO>"""
import os, re, struct, subprocess, sys
header, tool, nso = sys.argv[1:4]
logic = header.replace("logic.hpp", "logic.cpp")
if not os.path.exists(nso):
    print("entry-word check skipped: no main NSO at", nso)
    sys.exit(0)


def code_hash(words):
    h = 0xcbf29ce484222325
    for b in struct.pack("<%dI" % len(words), *words):
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


hpp = open(header).read()
cpp = open(logic).read()
bad = 0
ids = re.search(r"kBuildId\[kBuildIdSize\] = \{([^}]*)\}", cpp)
mine = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", ids.group(1)))
data = open(nso, "rb").read()
if mine != data[0x40:0x40 + 16]:
    bad += 1
    print("BUILD ID MISMATCH")
sites = {
    "frame": (re.search(r"kFrameHookOffset = (0x[0-9a-f]+)", hpp)[1], re.search(r"kFrameHookHash = (0x[0-9a-f]+)ull", hpp)[1]),
    "kart": (re.search(r"kKartCalcOffset = (0x[0-9a-f]+)", hpp)[1], re.search(r"kKartCalcHash = (0x[0-9a-f]+)ull", hpp)[1]),
}
for name, (off, want) in sites.items():
    out = subprocess.run([sys.executable, "-I", tool, nso, off], capture_output=True, text=True, check=True).stdout.split()
    if code_hash([int(w, 16) for w in out[1:3]]) != int(want, 16):
        bad += 1
        print("HOOK SITE MISMATCH", name, off)
print("build id and 2 hook sites checked against the NSO,", bad, "mismatches")
sys.exit(1 if bad else 0)
