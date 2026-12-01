# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify every kEntryWords row (and every kExtraWords row) of logic.cpp against the player's own 1.4.3 main NSO:
each row's fingerprint is the FNV-1a 64 of its `words` 32-bit words at its offset, as little-endian bytes
(cmpcommon::CodeHash), read with nso_words.py. Skips (exit 0) when the NSO is absent.
  python3 -I check_entry_words.py <logic.cpp> <nso_words.py> <main NSO>            verify
  python3 -I check_entry_words.py <logic.cpp> <nso_words.py> <main NSO> --print    also print each row's hash from the NSO"""
import os, re, struct, subprocess, sys
logic, tool, nso = sys.argv[1:4]
show = "--print" in sys.argv[4:]
if not os.path.exists(nso):
    print("entry-word check skipped: no main NSO at", nso)
    sys.exit(0)


def code_hash(words):
    h = 0xcbf29ce484222325
    for b in struct.pack("<%dI" % len(words), *words):
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


src = open(logic).read()
table = src[src.index("kEntryWords[] = {"):src.index("kExtraWords[] = {")]
rows = [(n, int(o, 16), int(c), int(h, 16))
        for n, o, c, h in re.findall(r'\{"(\w+)", (0x[0-9a-f]+), ([24]), (0x[0-9a-f]+)ull\}', table)]
extra_src = src[src.index("kExtraWords[] = {"):src.index("kExtraWordCount")]
extra = [(n, int(o, 16), 1, int(h, 16)) for n, o, h in re.findall(r'\{"([\w+]+)", (0x[0-9a-f]+), (0x[0-9a-f]+)ull\}', extra_src)]
if len(rows) != table.count('{"') or len(extra) != extra_src.count('{"'):
    print("ENTRY TABLE NOT PARSED: %d of %d rows, %d of %d extra" % (len(rows), table.count('{"'), len(extra), extra_src.count('{"')))
    sys.exit(1)
offs = sorted({"0x%x" % off for _, off, _, _ in rows + extra})
out = subprocess.run([sys.executable, "-I", tool, nso] + offs, capture_output=True, text=True, check=True).stdout
game = {int(l.split()[0], 16): [int(w, 16) for w in l.split()[1:5]] for l in out.splitlines()}
bad = 0
for name, off, count, want in rows + extra:
    got = code_hash(game[off][:count])
    if show:
        print('{"%s", 0x%x, %d, 0x%016xull}' % (name, off, count, got))
    if got != want:
        bad += 1
        print("ENTRY MISMATCH", name, hex(off))
print("entry words:", len(rows), "rows and", len(extra), "extra words checked against the NSO,", bad, "mismatches")
sys.exit(1 if bad else 0)
