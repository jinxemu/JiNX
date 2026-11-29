#!/bin/bash
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
# Pruning: build BotW's tiles and reveal at one set of zoom levels, plant stale files, build the
# same folder again at other levels (killed with -9 part way, then resumed) and compare it with a
# fresh build at those levels: the same files and pixels, no stale or empty folders, and files of
# other parts untouched. Then compaction over the pruned output.
#   prune_test.sh <companion_assets_tool> <synthetic romfs> <work dir> [kill after seconds] [layer/]
# (layer/: a game with layers, e.g. "surface/" for totk/1)
set -u
TOOL=$1; ROMFS=$2; W=$3; KILL=${4:-3}; L=${5:-}
A="--max-zoom 7 --hidden-zoom 7 --cells-zoom 1"
B="--max-zoom 6 --hidden-zoom 5 --cells-zoom 0"
fail=0
rm -rf "$W"; mkdir -p "$W"
"$TOOL" build --romfs "$ROMFS" --out "$W/re" --only tiles,reveal --no-compact $A > "$W/a.log" 2>&1
grep -E "ERROR|runtime error" "$W/a.log" && fail=1
# Stale files an earlier build (or a crash) could leave, and files of other parts
mkdir -p "$W/re/${L}tiles/9/0" "$W/re/${L}tiles_cells/Z-0_99/0/0" "$W/re/icons" \
  "$W/re/${L}tiles/3/0" "$W/re/${L}tiles_hidden/2/0"
: > "$W/re/${L}tiles/9/0/0.png"; : > "$W/re/${L}tiles_cells/Z-0_99/0/0/0.png"
: > "$W/re/${L}tiles/3/0/0.png.tmp"; : > "$W/re/${L}tiles_hidden/2/0/0.png.cpt"
: > "$W/re/icons/Other_Part.png"; : > "$W/re/keep.txt"
# The rebuild with other options, stopped part way, then resumed
"$TOOL" build --romfs "$ROMFS" --out "$W/re" --only tiles,reveal --no-compact $B > "$W/b1.log" 2>&1 & P=$!
perl -e "select(undef,undef,undef,$KILL)"; kill -9 $P 2>/dev/null; wait $P 2>/dev/null
"$TOOL" build --romfs "$ROMFS" --out "$W/re" --only tiles,reveal --no-compact $B > "$W/b2.log" 2>&1
grep -h "removed\|not pruned" "$W/b2.log"
"$TOOL" build --romfs "$ROMFS" --out "$W/fresh" --only tiles,reveal --no-compact $B > "$W/c.log" 2>&1
grep -E "ERROR|runtime error" "$W/b1.log" "$W/b2.log" "$W/c.log" && fail=1
# A part failing its own check on the made-up data fails the fresh build the same way
if [ "$(grep FAILED "$W/b2.log")" != "$(grep FAILED "$W/c.log")" ]; then
  echo "FAIL: the rebuild failed where a fresh build does not"; fail=1
fi
for f in icons/Other_Part.png keep.txt; do
  [ -f "$W/re/$f" ] || { echo "FAIL: $f of another part was removed"; fail=1; }
  rm -f "$W/re/$f"
done
rmdir "$W/re/icons" 2>/dev/null
"$TOOL" compare "$W/fresh" "$W/re" | tail -3 | tee "$W/cmp.txt"
grep -q " 0 problem(s)" "$W/cmp.txt" || fail=1
empty=$(find "$W/re" -type d -empty | wc -l | tr -d ' ')
echo "empty folders: $empty"; [ "$empty" = 0 ] || fail=1
# Compaction after pruning
"$TOOL" build --romfs "$ROMFS" --out "$W/re" --compact-only 2>&1 | grep -E "ERROR|runtime error|^compact"
"$TOOL" compare "$W/fresh" "$W/re" | tail -1
echo "prune test: $([ $fail = 0 ] && echo ok || echo FAILED)"
exit $fail
