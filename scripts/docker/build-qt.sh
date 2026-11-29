#!/bin/bash
# Builds Qt 6.8.3 from the official sources into /work/qt (each module once; skipped when its
# /work/qt/.done-<module> marker exists). qtshadertools + qtdeclarative are for the Qt Quick front end.
# Built here because the prebuilt Qt binaries (Eden-CI, aqt) need glibc 2.38 and we target 2.35.
set -euo pipefail
MODULES="qtbase qtshadertools qtdeclarative qttools qtcharts qtwayland"
# A Qt that was built before the per-module markers existed already has these four
if [ -e /work/qt/.done ]; then for m in qtbase qttools qtcharts qtwayland; do touch /work/qt/.done-$m; done; fi
V=6.8.3
URL=https://download.qt.io/archive/qt/6.8/$V/submodules
declare -A SHA=(
  [qtbase]=56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80
  [qtshadertools]=f6ec88bf42deba84d8f6b5d0914636ceed4749ccb51d1945b2f79b322b7ecf47
  [qtdeclarative]=1f03a2b8f5588b4face7da87926e9b2c1372b3a32157c52df07a75067a9db1af
  [qttools]=02a4e219248b94f1333df843d25763f35251c1074cdc4fb5bda67d340f8c8b3a
  [qtcharts]=34aa5f5a48bb7481c9bd62172696831c73c2cef327aa6b871b1861693b3e0914
  [qtwayland]=20fe385887d21190165a3180c17dcfc8b9a0e1da4ec76865b6334bdc709994b0
)
mkdir -p /work/qtsrc && cd /work/qtsrc
for m in $MODULES; do
  [ -e /work/qt/.done-$m ] && continue
  f=$m-everywhere-src-$V.tar.xz
  [ -e "$f" ] || curl -fsSL -o "$f" "$URL/$f"
  echo "${SHA[$m]}  $f" | sha256sum -c -
  [ -d "${f%.tar.xz}" ] || tar -xf "$f"
done
# Each module is built with the previous ones installed in /work/qt
for m in $MODULES; do
  [ -e /work/qt/.done-$m ] && continue
  d=/work/qtsrc/$m-everywhere-src-$V; b=/work/qtsrc/build-$m
  if [ "$m" = qtbase ]; then
    cmake -S "$d" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/work/qt \
      -DBUILD_SHARED_LIBS=ON -DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DFEATURE_xcb=ON \
      -DFEATURE_sql=OFF -DFEATURE_icu=OFF -DFEATURE_xcb_xinput=ON
  else
    /work/qt/bin/qt-configure-module "$d" -- -B "$b" -G Ninja || \
    cmake -S "$d" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/work/qt \
      -DCMAKE_INSTALL_PREFIX=/work/qt -DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF \
      -DFEATURE_assistant=OFF -DFEATURE_designer=OFF -DFEATURE_pixeltool=OFF -DFEATURE_qdoc=OFF \
      -DFEATURE_clang=OFF -DFEATURE_qtdiag=OFF -DFEATURE_kmap2qmap=OFF -DFEATURE_qtplugininfo=OFF
  fi
  cmake --build "$b" && cmake --install "$b"
  touch /work/qt/.done-$m
done
