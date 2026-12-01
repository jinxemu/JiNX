#!/bin/bash
# SPDX-FileCopyrightText: Copyright 2026 JiNX Project
# SPDX-License-Identifier: GPL-2.0-or-later

# Builds the companion game modules: exlaunch code modules (subsdk1) that the game loads next to its
# own code, which push the game state to JiNX's companion service. Called by scripts/build.sh.
# Usage: build.sh <out dir>
# Output: <out dir>/<title id>/subsdk1 for each module and <out dir>/index.txt (see below).
#
# Needs docker (the pinned devkitA64 image), git, python3 and clang++ on the host; no game files.
# The modules carry no game data (the BotW points table comes from JiNX at run time). Optional
# checks against the player's own game code, skipped when unset or missing:
#   JINX_TOTK_MAIN_NSO   the TotK 1.4.3 main: entry-word check
#   JINX_MK8DX_MAIN_NSO  the MK8DX 4.0.1 main: build ID and entry-word check
# JINX_COMPANION_WORK: work folder (default ~/.cache/jinx-companion-modules; it must be a folder
# docker can mount, e.g. under the home folder for colima).
#
# Gates, each fails the build: host tests of the modules' pure logic, the entry-word checks, and
# the undefined-symbol check (the modules link with --shared and without -z defs, so a declared but
# never defined function would link and resolve to address 0 at run time).
set -euo pipefail
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"

OUT="${1:?usage: build.sh <out dir>}"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${JINX_COMPANION_WORK:-$HOME/.cache/jinx-companion-modules}"
IMAGE=devkitpro/devkita64@sha256:1fc388c3a0d34bd2045a6dadcb1020e069d5f876a187fd705de14b4440c00282
ALLOWED_UNDEFINED="_ZN2nn2ro6detail15g_pAutoLoadListE _ZN2nn2ro6detail35g_LookupGlobalManualFunctionPointerE"
SLOT=subsdk1
# shellcheck source=exlaunch/pin
. "$HERE/exlaunch/pin"

mkdir -p "$WORK" "$OUT"
rm -rf "${OUT:?}"/*

# ---- host tests (pure logic, no game files)
CXXFLAGS_TEST=(-std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all)
CXX="${CXX_HOST:-clang++}"
C="$HERE/common"
mkdir -p "$WORK/tests"
"$CXX" "${CXXFLAGS_TEST[@]}" "$HERE/botw/tests/test_logic.cpp" "$HERE/botw/logic.cpp" -o "$WORK/tests/botw"
"$CXX" "${CXXFLAGS_TEST[@]}" -I"$C" -I"$HERE/totk" "$HERE/totk/tests/test_logic.cpp" "$HERE/totk/logic.cpp" \
    "$C/util.cpp" "$C/json_writer.cpp" "$C/command.cpp" "$C/trackers.cpp" -o "$WORK/tests/totk"
"$CXX" "${CXXFLAGS_TEST[@]}" -I"$C" -I"$HERE/mk8dx" "$HERE/mk8dx/tests/test_logic.cpp" "$HERE/mk8dx/logic.cpp" \
    "$C/util.cpp" "$C/json_writer.cpp" "$C/command.cpp" -o "$WORK/tests/mk8dx"
for t in botw totk mk8dx; do
    "$WORK/tests/$t" | tail -1
done

# ---- entry-word checks against the player's own game code (skipped without it)
python3 -I "$HERE/totk/tests/check_entry_words.py" "$HERE/totk/logic.cpp" "$HERE/tools/nso_words.py" \
    "${JINX_TOTK_MAIN_NSO:-/nonexistent}"
python3 -I "$HERE/mk8dx/tests/check_entry_words.py" "$HERE/mk8dx/logic.hpp" "$HERE/tools/nso_words.py" \
    "${JINX_MK8DX_MAIN_NSO:-/nonexistent}"

# ---- exlaunch at the pin (one cached clone, fetched only when the pin is missing)
CACHE="$WORK/exlaunch.git"
[ -d "$CACHE" ] || git clone -q --bare "$EXLAUNCH_REPO" "$CACHE"
git -C "$CACHE" cat-file -e "$EXLAUNCH_COMMIT^{commit}" 2>/dev/null || git -C "$CACHE" fetch -q origin

# build <dir name> <title id> <module source dirs...>: the sources go into exlaunch's source/program
# as one flat folder, the client as source/program/companion-client/
build() {
    local name=$1 tid=$2; shift 2
    local exl="$WORK/$name/exl"   # exlaunch names the module after this folder
    rm -rf "$WORK/$name"; mkdir -p "$WORK/$name"
    git clone -q "$CACHE" "$exl"
    git -C "$exl" checkout -q "$EXLAUNCH_COMMIT"
    git -C "$exl" apply "$HERE/exlaunch/0001-minimal-init-and-subsdk-slot.patch"
    for d in "$@"; do
        cp "$d"/*.cpp "$d"/*.hpp "$exl/source/program/"
    done
    mkdir -p "$exl/source/program/companion-client"
    cp "$HERE/companion-client"/*.cpp "$HERE/companion-client"/*.hpp "$exl/source/program/companion-client/"
    sed -i.bak "s/^PROGRAM_ID := .*/PROGRAM_ID := $tid/" "$exl/config.mk"
    docker run --rm -v "$exl":/src -w /src "$IMAGE" bash -c "make SUBSDK_NAME=$SLOT C_FLAGS= -j4 2>&1 | tail -5"
    [ -f "$exl/deploy/$SLOT" ] || { echo "companion modules: $name did not build" >&2; exit 1; }

    local syms bad=""
    syms=$(docker run --rm -v "$exl":/src -w /src "$IMAGE" /opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm -u src.elf | awk '{print $NF}')
    for s in $syms; do
        case " $ALLOWED_UNDEFINED " in *" $s "*) ;; *) bad="$bad $s" ;; esac
    done
    [ -z "$bad" ] || { echo "companion modules: $name has undefined symbols:$bad" >&2; exit 1; }

    local id
    id=$(echo "$tid" | tr '[:lower:]' '[:upper:]')
    mkdir -p "$OUT/$id"
    cp "$exl/deploy/$SLOT" "$OUT/$id/$SLOT"
    shasum -a 256 "$OUT/$id/$SLOT" 2>/dev/null || sha256sum "$OUT/$id/$SLOT"
}

build botw 01007ef00011e000 "$HERE/botw"
build totk 0100f2c0115b6000 "$HERE/totk" "$C"
build mk8dx 0100152000022000 "$HERE/mk8dx" "$C"

# ---- index.txt: one line per module, from the sources (the hello's name/version and kBuildId)
python3 -I - "$HERE" "$OUT/index.txt" <<'EOF'
import re, sys
here, out = sys.argv[1:3]
mods = [("01007EF00011E000", "botw", "game.cpp"), ("0100F2C0115B6000", "totk", "logic.cpp"),
        ("0100152000022000", "mk8dx", "logic.cpp")]
lines = ["# JiNX companion modules: title id, module, version, game version, accepted main build IDs"]
for tid, d, idfile in mods:
    main = open(f"{here}/{d}/main.cpp").read()
    hello = re.search(r'"module":\{"name":"([^"]+)","version":"([^"]+)","gameVersion":"([^"]+)"\}', main)
    ids = re.search(r"kBuildId\[[^\]]*\] = \{([^}]*)\}", open(f"{here}/{d}/{idfile}").read())
    build_id = "".join(re.findall(r"0x([0-9A-Fa-f]{2})", ids.group(1))).upper()
    lines.append(f"{tid} {hello[1]} {hello[2]} {hello[3]} {build_id}")
open(out, "w").write("\n".join(lines) + "\n")
print("\n".join(lines))
EOF
