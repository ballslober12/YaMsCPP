#!/usr/bin/env bash
# Cross-build YaMusicC++ for Windows x64 with MinGW-w64 on Linux.
#
# Produces two portable builds:
#   platforms/windows/dist/YaMusicCpp-Windows-static.zip   (single .exe, no DLLs)
#   platforms/windows/dist/YaMusicCpp-Windows-dynamic.zip  (.exe + SDL2/OpenSSL DLLs)
#
# Downloads the official SDL2 mingw dev packages and cross-compiles OpenSSL 3
# into YAM_MINGW_DEPS (default: $HOME/.cache/yamusic-mingw) on first run.
#
# Usage:
#   platforms/windows/build-mingw.sh
#   platforms/windows/build-mingw.sh --static        # only the static build
#   YAM_MINGW_DEPS=/tmp/mingw platforms/windows/build-mingw.sh

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
deps=${YAM_MINGW_DEPS:-"$HOME/.cache/yamusic-mingw"}
build="$root/build/windows-mingw"
dist="$here/dist"

SDL2_VER=2.32.4
MIXER_VER=2.8.1
IMAGE_VER=2.8.4
OPENSSL_VER=3.5.10

want_static=1
want_dynamic=1
if [[ $# -gt 0 ]]; then
    want_static=0
    want_dynamic=0
    for arg in "$@"; do
        case "$arg" in
            --static)  want_static=1 ;;
            --dynamic) want_dynamic=1 ;;
            *) echo "usage: $0 [--static] [--dynamic]" >&2; exit 2 ;;
        esac
    done
fi

fetch_extract() {
    local url=$1 archive=$2 dir=$3
    if [[ ! -d $dir ]]; then
        echo "==> downloading $archive"
        curl -fsSL --retry 2 -o "$deps/$archive" "$url"
        tar -xzf "$deps/$archive" -C "$deps"
    fi
}

mkdir -p -- "$deps"

fetch_extract \
    "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VER/SDL2-devel-$SDL2_VER-mingw.tar.gz" \
    "SDL2-devel-$SDL2_VER-mingw.tar.gz" "SDL2-$SDL2_VER/x86_64-w64-mingw32"
fetch_extract \
    "https://github.com/libsdl-org/SDL_mixer/releases/download/release-$MIXER_VER/SDL2_mixer-devel-$MIXER_VER-mingw.tar.gz" \
    "SDL2_mixer-devel-$MIXER_VER-mingw.tar.gz" "SDL2_mixer-$MIXER_VER/x86_64-w64-mingw32"
fetch_extract \
    "https://github.com/libsdl-org/SDL_image/releases/download/release-$IMAGE_VER/SDL2_image-devel-$IMAGE_VER-mingw.tar.gz" \
    "SDL2_image-devel-$IMAGE_VER-mingw.tar.gz" "SDL2_image-$IMAGE_VER/x86_64-w64-mingw32"

openssl_root="$deps/openssl-install"
if [[ ! -f $openssl_root/lib64/libssl.a || ! -f $openssl_root/bin/libcrypto-3-x64.dll ]]; then
    echo "==> cross-building OpenSSL $OPENSSL_VER for mingw64"
    curl -fsSL --retry 2 -o "$deps/openssl-$OPENSSL_VER.tar.gz" \
        "https://www.openssl.org/source/openssl-$OPENSSL_VER.tar.gz"
    tar -xzf "$deps/openssl-$OPENSSL_VER.tar.gz" -C "$deps"
    (
        cd "$deps/openssl-$OPENSSL_VER"
        ./Configure mingw64 --cross-compile-prefix=x86_64-w64-mingw32- shared \
            --prefix="$openssl_root" >/dev/null
        make -j"$(nproc)" build_sw >/dev/null
        make install_sw >/dev/null
    )
fi

build_variant() {
    local mode=$1 static_flag
    [[ $mode == static ]] && static_flag=ON || static_flag=OFF
    local name="YaMusicCpp-Windows-$mode"
    local out="$dist/$name"

    echo "==> configuring $mode build"
    cmake -S "$root" -B "$build/$mode" \
        -DCMAKE_TOOLCHAIN_FILE="$here/mingw-toolchain.cmake" \
        -DCMAKE_BUILD_TYPE=Release \
        -DYAM_MINGW=ON -DYAM_STATIC="$static_flag" \
        -DYAM_SDL2_ROOT="$deps" -DYAM_OPENSSL_ROOT="$openssl_root"
    echo "==> building $mode"
    cmake --build "$build/$mode" --parallel "$(nproc)"

    rm -rf -- "$out"
    mkdir -p -- "$out"
    cp -f "$build/$mode/yamusic-gui.exe" "$build/$mode/yamusic-cli.exe" "$out/"
    if [[ $mode == dynamic ]]; then
        cp -f "$build/$mode/"*.dll "$out/"
    fi
    cp -a "$build/$mode/assets" "$out/"
    cp -f "$root/README.md" "$out/"
    cat > "$out/WINDOWS-MINGW.txt" <<EOF
YaMusicC++ for Windows x64 - $mode MinGW-w64 build

Run yamusic-gui.exe from this folder so it finds assets\\ (CA bundle and font).
$( [[ $mode == static ]] && echo 'Static build: all libraries are linked into the .exe; no DLLs required.' || echo 'Dynamic build: keep the bundled SDL2 and OpenSSL DLLs next to the .exe.' )

Includes Non-Plus / ad-free playback and Discord Rich Presence over Windows
named pipes. Config: %APPDATA%\\YaMusicCpp\\config.json
EOF
    python3 - "$out" "$dist/$name.zip" <<'PY'
import sys, zipfile
from pathlib import Path
src, dst = Path(sys.argv[1]), Path(sys.argv[2])
with zipfile.ZipFile(dst, 'w', zipfile.ZIP_DEFLATED) as z:
    for p in sorted(src.rglob('*')):
        if p.is_file():
            z.write(p, p.relative_to(src.parent).as_posix())
PY
    echo "==> wrote $dist/$name.zip"
}

[[ $want_static == 1 ]] && build_variant static
[[ $want_dynamic == 1 ]] && build_variant dynamic
