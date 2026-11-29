#!/bin/bash
# Builds the AppImage type 2 runtime (the ELF stub in front of the squashfs image) with
# keep-mount-until-exit.diff applied: a termination signal that a launcher sends to all processes
# of a game only detaches the FUSE mount (lazy unmount), the application keeps its open and mapped
# files until it has exited, and a later SIGKILL of the runtime leaves no stale mount behind.
# Runs in the alpine stage of ../Dockerfile, result in /out/runtime.
set -euo pipefail

# type2-runtime commit of the runtime linuxdeploy 1-alpha-20250213-2 embeds (--appimage-version)
COMMIT=fedfad51acc2860b2916a1eef32ba4a500ff31ef
HERE="$(cd "$(dirname "$0")" && pwd)"

git clone --quiet https://github.com/AppImage/type2-runtime.git /tmp/type2-runtime
cd /tmp/type2-runtime
git checkout --quiet "$COMMIT"
git apply "$HERE/keep-mount-until-exit.diff"
echo "${COMMIT:0:7}-JiNX-keep-mount" > src/runtime/version

# libfuse and squashfuse, sha256-checked by the script
bash scripts/common/install-dependencies.sh
bash scripts/build-runtime.sh

mkdir -p /out
cp out/runtime-"$(uname -m)" /out/runtime
