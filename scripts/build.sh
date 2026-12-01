#!/bin/bash
# Build the Linux AppImage in docker. Usage: scripts/build.sh <arm64|x86_64>
# Output: $JINX_OUT (default: out/ in the repo)/JiNX-<arch>-<git short hash>.AppImage
# A release build: JINX_GIT_TAG=<version tag> (the version JiNX shows; also the AppImage's name).
# The companion game modules are built first (src/companion_modules/build.sh; no game files needed,
# its optional JINX_* checks come from the environment); a failed module build fails the build.
set -euo pipefail

ARCH="${1:-}"
case "$ARCH" in
  arm64)  PLATFORM=linux/arm64; LD_ARCH=aarch64 ;;
  # TODO(x86_64): works as an amd64 container (needs qemu/binfmt in colima, or a native x86 host);
  # remove the next line once that is set up. Nothing else changes.
  x86_64) PLATFORM=linux/amd64; LD_ARCH=x86_64; echo "x86_64 not enabled yet (see TODO)" >&2; exit 2 ;;
  *) echo "usage: $0 <arm64|x86_64>" >&2; exit 1 ;;
esac

# docker may not be on PATH in a non-login ssh shell
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${JINX_OUT:-$ROOT/out}"
HASH="$(git -C "$ROOT" rev-parse --short HEAD)"
TAG="${JINX_GIT_TAG:-}"
COMMIT="$(git -C "$ROOT" rev-parse HEAD)"
# Version stamp: git cannot run inside the container for a worktree (its .git points to a host
# path), so the branch and commit are passed in. A detached checkout uses the remote branch at
# HEAD, else "detached". JINX_BRANCH overrides.
BRANCH="${JINX_BRANCH:-$(git -C "$ROOT" symbolic-ref -q --short HEAD ||
  git -C "$ROOT" branch -r --points-at HEAD --format='%(refname:short)' | grep -v '/HEAD$' |
    head -1 | sed 's|^[^/]*/||' || true)}"
BRANCH="${BRANCH:-detached}"
echo "Version stamp: $BRANCH $COMMIT"
NAME="JiNX-$ARCH-$HASH.AppImage"
[ -n "$TAG" ] && NAME="JiNX-$TAG-$ARCH.AppImage"
IMAGE="jinx-build:$ARCH"
VOLUME="jinx-work-$ARCH"
CONTAINER="jinx-build-$ARCH"

[ "$(df -Pk ~ | awk 'NR==2{print int($4/1048576)}')" -ge 50 ] || { echo "less than 50 GB free, stopping" >&2; exit 1; }
mkdir -p "$OUT"

# Companion modules: built on the host in their own pinned container, then installed into the AppImage
MODULES="${JINX_COMPANION_OUT:-$HOME/.cache/jinx-companion-modules/out}"
bash "$ROOT/src/companion_modules/build.sh" "$MODULES"

docker build --platform "$PLATFORM" --build-arg ARCH="$LD_ARCH" -t "$IMAGE" "$ROOT/scripts/docker"
docker volume create "$VOLUME" >/dev/null
docker rm -f "$CONTAINER" >/dev/null 2>&1 || true   # only our own previous container

# Source read-only; build tree + dependency caches live in the volume
docker run --name "$CONTAINER" --platform "$PLATFORM" \
  -v "$ROOT":/src:ro -v "$ROOT/scripts/docker/build-in-container.sh":/build-in-container.sh:ro -v "$ROOT/scripts/docker/build-qt.sh":/build-qt.sh:ro \
  -v "$VOLUME":/work -v "$MODULES":/companion-modules:ro -e JINX_GIT_REFSPEC="$BRANCH" -e JINX_GIT_COMMIT="$COMMIT" -e JINX_GIT_TAG="$TAG" \
  "$IMAGE" bash /build-in-container.sh "$NAME" 2>&1 | cat
docker cp "$CONTAINER:/out/$NAME" "$OUT/$NAME"
docker cp "$CONTAINER:/out/$NAME.scan.txt" "$OUT/$NAME.scan.txt"
docker rm "$CONTAINER" >/dev/null
echo "Done: $OUT/$NAME"
