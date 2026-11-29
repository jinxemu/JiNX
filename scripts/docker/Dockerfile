# AppImage runtime with the mount lifetime fix (appimage-runtime/build.sh); upstream builds it on
# alpine with the same packages
FROM alpine:3.21 AS appimage-runtime
RUN apk add --no-cache \
    bash alpine-sdk util-linux strace file autoconf automake libtool xz \
    eudev-dev gettext-dev linux-headers meson \
    zstd-dev zstd-static zlib-dev zlib-static clang musl-dev mimalloc-dev git
COPY appimage-runtime/ /runtime/
RUN bash /runtime/build.sh

# Build environment for the Linux AppImage. Ubuntu 22.04 (glibc 2.35) so the result runs on old
# distros; GCC 13 from the toolchain PPA (Eden needs GCC 11+); newer CMake from Kitware;
# Qt comes from Eden-CI's prebuilt Qt (YUZU_USE_BUNDLED_QT), not from apt.
# Built per arch: docker build --platform linux/<arm64|amd64> --build-arg ARCH=<aarch64|x86_64>
FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates curl gnupg software-properties-common \
 && add-apt-repository -y ppa:ubuntu-toolchain-r/test \
 && apt-get update && apt-get install -y --no-install-recommends \
    autoconf automake binutils ccache desktop-file-utils file g++-13 gcc-13 git glslang-tools \
    libasound2-dev libboost-context-dev libboost-dev libboost-fiber-dev libfmt-dev libgl-dev libopengl-dev libglx-dev \
    libglu1-mesa-dev libhidapi-dev libopus-dev libpulse-dev libssl-dev libtool libudev-dev \
    libusb-1.0-0-dev libvulkan-dev liblz4-dev libxcb-icccm4 \
    libxcb-image0 libxcb-keysyms1 libxcb-render-util0 libxcb-xinerama0 libxcb-xkb1 libxcb-cursor0 \
    libxkbcommon-x11-0 libxkbcommon-dev libxext-dev libfontconfig1-dev libdbus-1-dev libegl-dev \
    libwayland-dev wayland-protocols libx11-dev libxcursor-dev libxi-dev libxrandr-dev libxss-dev libxfixes-dev libxtst-dev libdecor-0-dev libdrm-dev libgbm-dev libgles-dev libpipewire-0.3-dev mesa-common-dev make nasm ninja-build nlohmann-json3-dev patch patchelf pkg-config \
    libxcb1-dev libxcb-glx0-dev libxcb-icccm4-dev libxcb-image0-dev libxcb-keysyms1-dev libxcb-randr0-dev \
    libxcb-render-util0-dev libxcb-shape0-dev libxcb-shm0-dev libxcb-sync-dev libxcb-xfixes0-dev libxcb-xinerama0-dev \
    libxcb-xkb-dev libxcb-cursor-dev libxcb-xinput-dev libx11-xcb-dev libxkbcommon-x11-dev libxrender-dev libsm-dev libice-dev \
    libfreetype-dev libwayland-bin libwayland-egl-backend-dev libglib2.0-dev python3 rsync spirv-headers spirv-tools squashfs-tools xz-utils zip unzip zlib1g-dev \
 && update-alternatives --install /usr/bin/gcc gcc /usr/bin/gcc-13 100 \
 && update-alternatives --install /usr/bin/g++ g++ /usr/bin/g++-13 100 \
 && update-alternatives --install /usr/bin/cc cc /usr/bin/gcc-13 100 \
 && update-alternatives --install /usr/bin/c++ c++ /usr/bin/g++-13 100 \
 && rm -rf /var/lib/apt/lists/*

# Pinned tools (sha256 checked)
ARG ARCH=aarch64
RUN set -e; \
    case "$ARCH" in \
      aarch64) CM=b4cc788d63112b2749b40627e719eb5d3b8ed8f00c36d77189f4019cfe64bc9e; \
               LD=06706ac8189797dccd36bd384105892cb5e6e71f784f4df526cc958adc223cd6; \
               QP=bf1c24aff6d749b5cf423afad6f15abd4440f81dec1aab95706b25f6667cdcf1 ;; \
      x86_64)  CM=5a1133ff103c71eb5120e2cc3de922733e7d8a26a98ae716397e8676adb367bf; \
               LD=4648f278ab3ef31f819e67c30d50f462640e5365a77637d7e6f2ad9fd0b4522a; \
               QP=15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724 ;; \
    esac; \
    get() { curl -fsSL -o "$1" "$2"; echo "$3  $1" | sha256sum -c -; }; \
    get /tmp/cmake.tgz https://github.com/Kitware/CMake/releases/download/v3.31.6/cmake-3.31.6-linux-$ARCH.tar.gz $CM; \
    tar -xzf /tmp/cmake.tgz -C /opt && ln -s /opt/cmake-3.31.6-linux-$ARCH/bin/* /usr/local/bin/ && rm /tmp/cmake.tgz; \
    get /usr/local/bin/linuxdeploy https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20250213-2/linuxdeploy-$ARCH.AppImage $LD; \
    get /usr/local/bin/linuxdeploy-plugin-qt https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-$ARCH.AppImage $QP; \
    chmod +x /usr/local/bin/linuxdeploy /usr/local/bin/linuxdeploy-plugin-qt

COPY --from=appimage-runtime /out/runtime /usr/local/lib/appimage-runtime

# AppImages cannot use FUSE inside docker
ENV APPIMAGE_EXTRACT_AND_RUN=1
ENV GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0=*
WORKDIR /work
