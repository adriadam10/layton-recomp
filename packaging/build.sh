#!/usr/bin/env bash
# Build the program and its release files inside an ubuntu:22.04 container: for Linux with glibc 2.35, so they run on any
# since 2022, and for Windows with llvm-mingw, as a cross build. The release workflow runs it, and so does a developer:
#   docker run --rm -v "$PWD:/src" -w /src ubuntu:22.04 packaging/build.sh VERSION [linux|windows] [deps]
# With "deps" it stops once the libraries are built, for the CI to keep them. Output: build-release/dist. The libraries
# are built from their sources and go inside the program: Ubuntu 22.04 has no SDL 3 and its shaderc knows no Vulkan 1.3,
# and a Windows program finds none on the player's PC. build-release/SYSTEM/deps keeps them; ccache, the program's objects.
set -euo pipefail
cd "$(dirname "$0")/.."
version=${1:?usage: packaging/build.sh VERSION [linux|windows] [deps]} system=${2:-linux}
version=${version#v}  # (a tag)
sdl=3.4.18 shaderc=v2026.4 vulkan=vulkan-sdk-1.4.370.0 freetype=VER-2-14-3 harfbuzz=15.2.0 mingw=20261020
mingw_sha=55064b60b991a1e1e8090b8c2f84e82b22cfe5903d12c159d65064cf5e8ae335
release=$PWD/build-release out=$PWD/build-release/$system
deps=$out/deps downloads=$release/downloads
mkdir -p "$out" "$downloads"
# packages NAME...: install those that are missing, on Ubuntu
packages() {
    [ -e /etc/debian_version ] || return 0
    dpkg -s "$@" > /dev/null 2>&1 && return
    export DEBIAN_FRONTEND=noninteractive
    [ -n "${updated:-}" ] || apt-get update -qq
    updated=1
    apt-get install -qq -y --no-install-recommends "$@" > /dev/null
}
packages ca-certificates curl git python3 xz-utils zip file binutils ninja-build cmake pkg-config ccache
[ "$system" = windows ] || packages clang-15 lld-15 g++-12 libvulkan-dev libfreetype-dev libharfbuzz-dev libfontconfig-dev
export CCACHE_DIR=${CCACHE_DIR:-$release/ccache} CCACHE_MAXSIZE=500M CCACHE_BASEDIR=$PWD
launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
if [ "$system" = windows ]; then
    export LLVM_MINGW=$out/llvm-mingw
    if [ ! -d "$LLVM_MINGW" ]; then
        name=llvm-mingw-$mingw-ucrt-ubuntu-22.04-x86_64
        [ -e "$downloads/$name.tar.xz" ] || curl -fsSL -o "$downloads/$name.tar.xz" \
            "https://github.com/mstorsjo/llvm-mingw/releases/download/$mingw/$name.tar.xz"
        echo "$mingw_sha  $downloads/$name.tar.xz" | sha256sum -c --quiet
        tar xJf "$downloads/$name.tar.xz" -C "$out"
        mv "$out/$name" "$LLVM_MINGW"
    fi
    target=(-DCMAKE_TOOLCHAIN_FILE="$PWD/packaging/windows.cmake")
    export PKG_CONFIG_LIBDIR=$deps/lib/pkgconfig PKG_CONFIG_SYSROOT_DIR=
else
    export CC=clang-15 CXX=clang++-15
    target=()
    export PKG_CONFIG_PATH=$deps/lib/pkgconfig:$deps/lib/x86_64-linux-gnu/pkgconfig
fi

# library SOURCE [OPTIONS]: build it and leave it in deps
library() {
    cmake -S "$1" -B "$1/build-$system" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$deps" -DCMAKE_PREFIX_PATH="$deps" \
        -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF "${launcher[@]}" "${target[@]}" "${@:2}"
    ninja -C "$1/build-$system" install
}
fetch() { git clone -q --depth 1 -b "$2" "https://github.com/$1" "$deps/src/${1#*/}"; }

stamp=$deps/.sdl-$sdl-shaderc-$shaderc
[ "$system" = linux ] || stamp+=-$vulkan-$freetype-harfbuzz-$harfbuzz-mingw-$mingw
if [ ! -e "$stamp" ]; then
    [ "$system" = windows ] || packages libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev \
        libxtst-dev libxkbcommon-dev libwayland-dev libdecor-0-dev libegl-dev libgl-dev libgbm-dev libdrm-dev libasound2-dev \
        libpulse-dev libpipewire-0.3-dev libdbus-1-dev libudev-dev  # (SDL loads these libraries as it runs)
    rm -rf "$deps"; mkdir -p "$deps/src"
    curl -fsSL "https://github.com/libsdl-org/SDL/releases/download/release-$sdl/SDL3-$sdl.tar.gz" | tar xz -C "$deps/src"
    library "$deps/src/SDL3-$sdl" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF
    fetch google/shaderc "$shaderc"
    (cd "$deps/src/shaderc" && python3 utils/git-sync-deps)
    library "$deps/src/shaderc" -DSHADERC_SKIP_TESTS=ON -DSHADERC_SKIP_EXAMPLES=ON -DSHADERC_SKIP_COPYRIGHT_CHECK=ON \
        -DSPIRV_SKIP_EXECUTABLES=ON -DENABLE_GLSLANG_BINARIES=OFF
    if [ "$system" = windows ]; then
        fetch freetype/freetype "$freetype"
        library "$deps/src/freetype" -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON \
            -DFT_DISABLE_BROTLI=ON
        fetch harfbuzz/harfbuzz "$harfbuzz"
        library "$deps/src/harfbuzz" -DHB_HAVE_FREETYPE=ON -DHB_BUILD_SUBSET=OFF
        fetch KhronosGroup/Vulkan-Headers "$vulkan"
        library "$deps/src/Vulkan-Headers"
        # vulkan-1.dll comes with the graphics driver: only its import library is needed
        fetch KhronosGroup/Vulkan-Loader "$vulkan"
        "$LLVM_MINGW/bin/x86_64-w64-mingw32-dlltool" -d "$deps/src/Vulkan-Loader/loader/vulkan-1.def" -D vulkan-1.dll \
            -l "$deps/lib/libvulkan-1.a"
    fi
    rm -rf "$deps/src"
    touch "$stamp"
fi
[ "${3:-}" != deps ] || { chown -R --reference=. "$release"; exit 0; }

options=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$deps" -DSHADERC_PC=shaderc_combined
    -DCMAKE_DISABLE_FIND_PACKAGE_FFMPEG=ON "${launcher[@]}" "${target[@]}")
if [ "$system" = windows ]; then
    cmake -S . -B "$out/program" -G Ninja "${options[@]}" -DVulkan_LIBRARY="$deps/lib/libvulkan-1.a" -DVulkan_INCLUDE_DIR="$deps/include"
    ninja -C "$out/program" layton-recomp
    program=$out/program/layton-recomp.exe
    needed=$("$LLVM_MINGW/bin/llvm-readobj" --coff-imports "$program" | sed -n 's/^ *Name: //p' | sort -u)
    echo "$needed"
    if grep -iE '^(SDL|libc\+\+|libunwind|libwinpthread|libfreetype|libharfbuzz|libshaderc)' <<< "$needed"; then
        echo "should be inside the program" >&2; exit 1
    fi
else
    # libstdc++ goes inside the program, libgcc does not: glibc ends a thread (pthread_exit) with the system's libgcc_s, and
    # a second copy inside the program aborts when that one unwinds through it
    cmake -S . -B "$out/program" -G Ninja "${options[@]}" -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++"
    ninja -C "$out/program" layton-recomp
    program=$out/program/layton-recomp
    ldd "$program"
    if ldd "$program" | grep -E 'not found|SDL|shaderc|stdc'; then echo "should be inside the program" >&2; exit 1; fi
    readelf -d "$program" | grep 'NEEDED.*libgcc_s' || { echo "libgcc_s has to be the system's" >&2; exit 1; }
fi
ccache -s | head -5
rm -rf "$release"/dist/layton-recomp-*-"$system"-*
python3 tools/package.py "$program" "$version" "$release/dist" --system "$system" --downloads "$downloads"
chown -R --reference=. "$release"  # root made it, in the container
