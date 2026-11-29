#!/bin/bash
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-3.0-or-later
# Compaction killed (-9) several times and resumed, on a copy of a built output:
#   compact_kill_test.sh <tool> <romfs> <built out> <work dir> <seconds between kills> <kills>
# then: companion_assets_tool compare <built out> <work dir>   (every PNG: the same pixels)
# Checks the cursor only moves forward, no temp file survives (one is planted before the last run),
# and a second run has nothing to do.
TOOL=$1; ROMFS=$2; REF=$3; W=$4; GAP=$5; KILLS=$6
rm -rf "$W"; cp -R "$REF" "$W"
prev=-1
for k in $(seq 1 $KILLS); do
  "$TOOL" build --romfs "$ROMFS" --out "$W" --compact-only > /dev/null 2>&1 & P=$!
  perl -e "select(undef,undef,undef,$GAP)"; kill -9 $P 2>/dev/null; wait $P 2>/dev/null
  read done cursor < <(python3 -c "import json;d=json.load(open('$W/assets-progress.json')).get('compact',{});print(d.get('done',0), d.get('cursor',''))")
  temps=$(find "$W" -name "*.cpt" | wc -l | tr -d ' ')
  echo "kill $k: done $done (cursor $cursor), temp files $temps"
  [ "$done" -ge "$prev" ] || echo "CURSOR WENT BACK"
  prev=$done
done
: > "$W/tiles/0/0/0.png.cpt"; echo "planted a leftover temp file"
"$TOOL" build --romfs "$ROMFS" --out "$W" --compact-only 2>&1 | grep -E "ERROR|runtime error|^compact"
echo "temp files after: $(find "$W" -name '*.cpt' -o -name '*.tmp' | wc -l | tr -d ' ')"
"$TOOL" build --romfs "$ROMFS" --out "$W" --compact-only 2>&1 | grep -E "^compact"
