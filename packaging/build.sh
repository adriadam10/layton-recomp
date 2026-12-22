#!/usr/bin/env bash
# Build the program and its release files inside an ubuntu:22.04 container (glibc 2.35), so they run on any Linux since
# 2022. The release workflow runs it, and so does a developer: docker run --rm -v "$PWD:/src" -w /src ubuntu:22.04
# packaging/build.sh VERSION. Output: build-release/dist. SDL 3 and shaderc are built from their sources, inside the
# program, because Ubuntu 22.04 has no SDL 3 and its shaderc knows no Vulkan 1.3; build-release/deps keeps them.
set -euo pipefail
cd "$(dirname "$0")/.."
version=${1:?usage: packaging/build.sh VERSION}
sdl=3.4.18 shaderc=v2026.4
out=$PWD/build-release deps=$PWD/build-release/deps
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -qq -y --no-install-recommends ca-certificates curl git python3 xz-utils file binutils ninja-build cmake \
    pkg-config clang-15 lld-15 g++-12 libvulkan-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev libxkbcommon-dev \
    libwayland-dev libdecor-0-dev libegl-dev libgl-dev libgbm-dev libdrm-dev libasound2-dev libpulse-dev \
    libpipewire-0.3-dev libdbus-1-dev libudev-dev > /dev/null
export CC=clang-15 CXX=clang++-15
stamp=$deps/.sdl-$sdl-shaderc-$shaderc
if [ ! -e "$stamp" ]; then
    rm -rf "$deps"; mkdir -p "$deps/src"
    curl -fsSL "https://github.com/libsdl-org/SDL/releases/download/release-$sdl/SDL3-$sdl.tar.gz" | tar xz -C "$deps/src"
    cmake -S "$deps/src/SDL3-$sdl" -B "$deps/sdl" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$deps" \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF
    ninja -C "$deps/sdl" install
    git clone -q --depth 1 -b "$shaderc" https://github.com/google/shaderc "$deps/src/shaderc"
    (cd "$deps/src/shaderc" && python3 utils/git-sync-deps)
    cmake -S "$deps/src/shaderc" -B "$deps/shaderc" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$deps" \
        -DSHADERC_SKIP_TESTS=ON -DSHADERC_SKIP_EXAMPLES=ON -DSHADERC_SKIP_COPYRIGHT_CHECK=ON \
        -DSPIRV_SKIP_EXECUTABLES=ON -DENABLE_GLSLANG_BINARIES=OFF
    ninja -C "$deps/shaderc" install
    rm -rf "$deps/src" "$deps/sdl" "$deps/shaderc"
    touch "$stamp"
fi
export PKG_CONFIG_PATH=$deps/lib/pkgconfig:$deps/lib/x86_64-linux-gnu/pkgconfig
# libstdc++ goes inside the program, libgcc does not: glibc ends a thread (pthread_exit) with the system's libgcc_s, and a
# second copy inside the program aborts when that one unwinds through it
cmake -S . -B "$out/program" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$deps" -DSHADERC_PC=shaderc_combined \
    -DCMAKE_DISABLE_FIND_PACKAGE_FFMPEG=ON -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++"
ninja -C "$out/program" layton-recomp
ldd "$out/program/layton-recomp"
if ldd "$out/program/layton-recomp" | grep -E 'not found|SDL|shaderc|stdc'; then echo "should be inside the program" >&2; exit 1; fi
readelf -d "$out/program/layton-recomp" | grep 'NEEDED.*libgcc_s' || { echo "libgcc_s has to be the system's" >&2; exit 1; }
rm -rf "$out/dist"
python3 tools/package.py "$out/program/layton-recomp" "$version" "$out/dist" --downloads "$out/downloads"
chown -R --reference=. "$out"  # root made it, in the container
