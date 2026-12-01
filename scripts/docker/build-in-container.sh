#!/bin/bash
# Runs inside the build container: /src (read-only source), /work (volume), /out (result).
set -euo pipefail
NAME="$1"   # output file name, e.g. JiNX-arm64-1f84f4c3fd.AppImage
B=/work/build
# ccache through its compiler symlinks (a CMake launcher breaks the FFmpeg configure)
export CCACHE_DIR=/work/ccache PATH=/usr/lib/ccache:$PATH

# Qt 6.8 built from source here: the Eden-CI/aqt prebuilt Qt needs glibc 2.38
bash /build-qt.sh

# No libva/libvdpau in the image on purpose: Eden then builds FFmpeg without VA-API/VDPAU, so the
# static FFmpeg does not need libva/libX11 on the link line. Software decode only. Its libdrm
# hwcontext still links: externals/ffmpeg adds libdrm through pkg-config.
# Eden's CMake writes into the source tree (git hook, caches): build from a copy in the volume.
# Compare by content and give rewritten files the current time: keeping the source mtimes lets a
# tree from another branch look older than the objects already built, and Ninja then links stale
# objects into a binary that mixes both branches.
rsync -rlpD --checksum --delete /src/ /work/src/
mkdir -p /work/src/.git/hooks && cp /work/src/hooks/pre-commit /work/src/.git/hooks/
# Version stamp from the host (GetSCMRev reads these files before asking git)
: "${JINX_GIT_REFSPEC:?set by build.sh}" "${JINX_GIT_COMMIT:?set by build.sh}"
printf '%s' "$JINX_GIT_REFSPEC" > /work/src/GIT-REFSPEC
printf '%s' "$JINX_GIT_COMMIT" > /work/src/GIT-COMMIT
# A release: its tag is the version (GetSCMRev: GIT-TAG + GIT-RELEASE); rsync above removed
# the files of an earlier release build
if [ -n "${JINX_GIT_TAG:-}" ]; then
    printf '%s' "$JINX_GIT_TAG" > /work/src/GIT-TAG
    printf '%s' "$JINX_GIT_TAG" > /work/src/GIT-RELEASE
fi

# drop a cache that was generated from another source path
grep -qs "CMAKE_HOME_DIRECTORY:INTERNAL=/work/src" "$B/CMakeCache.txt" || rm -rf "$B"
cmake -S /work/src -B "$B" -DCPM_SOURCE_CACHE=/work/cpm -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr -DYUZU_TESTS=OFF \
  -DCPMUTIL_FORCE_BUNDLED=ON -DYUZU_USE_BUNDLED_FFMPEG=OFF -DYUZU_USE_EXTERNAL_FFMPEG=ON -DENABLE_QT_TRANSLATION=ON \
  -DYUZU_USE_BUNDLED_QT=OFF -DQt6_DIR=/work/qt/lib/cmake/Qt6 -DJINX_COMPANION_MODULES_DIR=/companion-modules
cmake --build "$B"

# Stage into an AppDir and pack it
rm -rf /work/AppDir && DESTDIR=/work/AppDir cmake --install "$B"
cd /work
DESKTOP=$(find AppDir -name 'dev.jinx.JiNX.desktop' | head -1)
export QMAKE=/work/qt/bin/qmake6 DEPLOY_PLATFORM_THEMES=1
# The touch front end embeds its QML; the Qt plugin scans these sources to bundle the QtQuick modules
export QML_SOURCES_PATHS=/work/src/src/jinx_ui/qml
QTLIB=/work/qt/lib
# linuxdeploy-plugin-qt only bundles the xcb platform plugin on its own. Add the Wayland client
# plugin (built by build-qt.sh from qtwayland); the shell/graphics/decoration integrations it
# loads at run time are copied by hand below. Without them QT_QPA_PLATFORM=wayland (KDE Desktop
# Mode) aborts silently.
export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so"
WLIBS=()
for d in wayland-shell-integration wayland-graphics-integration-client wayland-decoration-client; do
  mkdir -p "AppDir/usr/plugins/$d"
  for f in "$QTLIB/../plugins/$d"/*.so; do
    cp "$f" "AppDir/usr/plugins/$d/"
    patchelf --set-rpath '$ORIGIN/../../lib' "AppDir/usr/plugins/$d/$(basename "$f")"
    WLIBS+=(--library "$f")   # also pulls in their Qt dependencies
  done
done
export LD_LIBRARY_PATH="$QTLIB:${LD_LIBRARY_PATH:-}"

# Bundle the newer libstdc++/libgcc from GCC 13 (old distros have an older libstdc++)
mkdir -p AppDir/usr/lib
cp -L "$(g++ -print-file-name=libstdc++.so.6)" "$(g++ -print-file-name=libgcc_s.so.1)" AppDir/usr/lib/

rm -f /work/*.AppImage
# Own runtime build, see appimage-runtime/build.sh
export LDAI_RUNTIME_FILE=/usr/local/lib/appimage-runtime
OUTPUT=/work/tmp.AppImage linuxdeploy --appdir AppDir --plugin qt --output appimage \
  --desktop-file "$DESKTOP" "${WLIBS[@]}" --executable AppDir/usr/bin/JiNX --executable AppDir/usr/bin/JiNX-ui
mv /work/*.AppImage "/work/$NAME"

# The AppImage must use that runtime: its mount has to outlive the exit signal
RUNTIME_VERSION="$("/work/$NAME" --appimage-version 2>&1)"
echo "$RUNTIME_VERSION"
[[ "$RUNTIME_VERSION" == *-JiNX-keep-mount ]] ||
  { echo "AppImage was not built with the runtime from appimage-runtime/build.sh" >&2; exit 1; }

# The AppImage must carry the Wayland platform plugin; fail the build instead of shipping without
rm -rf /work/scan && mkdir /work/scan && cd /work/scan
"/work/$NAME" --appimage-extract >/dev/null
ls squashfs-root/usr/plugins/platforms/ squashfs-root/usr/plugins | head -40
ls squashfs-root/usr/plugins/platforms/libqwayland*.so squashfs-root/usr/plugins/wayland-shell-integration/libxdg-shell.so >/dev/null ||
  { echo "Qt Wayland plugins missing from the AppImage" >&2; exit 1; }
# ... and the Qt Quick modules + the touch front end
[ -d squashfs-root/usr/qml/QtQuick ] && [ -x squashfs-root/usr/bin/JiNX-ui ] ||
  { echo "Qt Quick modules or JiNX-ui missing from the AppImage" >&2; exit 1; }

# ... and the companion game modules with their index
[ -s squashfs-root/usr/share/JiNX/companion-modules/index.txt ] &&
  ls squashfs-root/usr/share/JiNX/companion-modules/*/subsdk1 ||
  { echo "companion modules missing from the AppImage" >&2; exit 1; }

# Highest glibc / libstdc++ symbol versions required by every ELF inside (same extraction as above)
{
  echo "glibc/glibcxx scan of $NAME (top 3 files per symbol family)"
  for v in GLIBC GLIBCXX; do
    find squashfs-root -type f | while read -r f; do
      file "$f" | grep -q ELF || continue
      m=$(objdump -T "$f" 2>/dev/null | grep -o "${v}_[0-9.]*" | sort -uV | tail -1 || true)
      if [ -n "$m" ]; then echo "$m $f"; fi
    done | sort -V -k1,1 | tail -3 | sed "s/^/highest: /"
  done
} | tee "/work/$NAME.scan.txt"
mkdir -p /out && cp "/work/$NAME" "/work/$NAME.scan.txt" /out/
