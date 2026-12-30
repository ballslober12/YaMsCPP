#!/usr/bin/env bash
# YaMusic C++ - PlayStation 5 homebrew build.
#
# Uses the public ps5-payload SDK plus the PacBrew ports sysroot from the
# ps5-native-app-boilerplate checkout. Produces a signed title folder that can
# be staged with ShadowMountPlus or copied to /data/homebrew on the console.

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
bp=${PS5_BOILERPLATE:-"$root/platforms/ps5-native-app-boilerplate"}
sdk_root=${PS5_PAYLOAD_SDK:-"$bp/.deps/native/ps5-payload-sdk"}
pacbrew_version=${PACBREW_VERSION:-v0.40.2}
pacbrew="$bp/.deps/pacbrew/$pacbrew_version/sysroot/user/homebrew"
host_tool="$bp/build/host/ps5-native-tool"
title_id=PPSA24021
dist="$here/dist/$title_id"
build="$here/build"

usage() {
    cat <<'EOF'
usage: platforms/ps5/build.sh [--deps] [--clean]

  --deps   fetch the PS5 payload SDK, PacBrew sysroot, and runtime shim first
  --clean  remove intermediate objects before building

Environment:
  PS5_BOILERPLATE   path to ps5-native-app-boilerplate (default: platforms/...)
  PS5_PAYLOAD_SDK   override the payload SDK location
  PS5_CLANG         override the clang-18 executable
EOF
}

fetch_deps=0
clean=0
for argument in "$@"; do
    case "$argument" in
    --deps) fetch_deps=1 ;;
    --clean) clean=1 ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
    esac
done

[[ -d $bp ]] || {
    echo "PS5 boilerplate not found: $bp" >&2
    echo "Clone https://github.com/drakmor/ps5-native-app-boilerplate there first." >&2
    exit 2
}

if ((fetch_deps)) || [[ ! -d $sdk_root || ! -d $pacbrew ]]; then
    echo "==> fetching PS5 SDK and PacBrew ports (this can take a while)"
    make -C "$bp" deps pacbrew
fi

if [[ ! -x $host_tool || ! -f $bp/runtime/libc.prx ]]; then
    echo "==> building the boilerplate host converter and runtime shim"
    make -C "$bp" app
fi

# Resolve the static library set used by SDL2, SDL2_image, SDL2_mixer, and
# OpenSSL from the pinned PacBrew sysroot.
resolution=$(bash "$bp/tools/setup-pacbrew-dependencies.sh" \
    --resolve sdl2 SDL2_image SDL2_mixer openssl)
mapfile -d '' -t pacbrew_cflags < <(python3 -c \
    'import json,sys; [print(v, end="\0") for v in json.loads(sys.argv[1])["cflags"]]' \
    "$resolution")
mapfile -d '' -t pacbrew_libs < <(python3 -c \
    'import json,sys; [print(v, end="\0") for v in json.loads(sys.argv[1])["libs"] if v.startswith(("-l","-L")) or v.endswith(".a")]' \
    "$resolution")

cxx="$bp/tooling/prospero-clang18"
lld="$sdk_root/bin/prospero-lld"
tool="$host_tool"

if ((clean)); then
    rm -rf -- "$build"
fi
mkdir -p -- "$build/obj" "$dist/sce_sys" "$dist/sce_module"

definitions=(-D__PROSPERO__=1 -DCPPHTTPLIB_OPENSSL_SUPPORT)
includes=(
    -I"$root/include"
    -I"$root/app"
    -I"$root/third_party"
    -I"$root/third_party/imgui"
    -I"$root/third_party/imgui/backends"
)
common=(-std=c++20 -O2 -fexceptions -frtti -ffunction-sections -fdata-sections
        -Wall -Wextra -Wno-unused-parameter "${definitions[@]}" "${includes[@]}"
        "${pacbrew_cflags[@]}")

echo "==> compiling YaMusic core, GUI, and ImGui"
sources=("$root"/src/*.cpp "$root"/app/*.cpp \
         "$root"/third_party/imgui/imgui.cpp \
         "$root"/third_party/imgui/imgui_draw.cpp \
         "$root"/third_party/imgui/imgui_tables.cpp \
         "$root"/third_party/imgui/imgui_widgets.cpp \
         "$root"/third_party/imgui/backends/imgui_impl_sdl2.cpp \
         "$root"/third_party/imgui/backends/imgui_impl_sdlrenderer2.cpp)

objects=()
for source in "${sources[@]}"; do
    object="$build/obj/$(printf '%s' "${source#"$root/"}" | tr '/' '_').o"
    if [[ ! -f $object || $source -nt $object || -n $(find "$root/include" "$root/app" -newer "$object" -name '*.hpp' -print -quit) ]]; then
        PS5_PAYLOAD_SDK="$sdk_root" sh "$cxx" "${common[@]}" -c "$source" -o "$object"
    fi
    objects+=("$object")
done

PS5_PAYLOAD_SDK="$sdk_root" sh "$cxx" -std=c++20 -O2 -fexceptions -frtti \
    -c "$bp/tooling/native/app_crt.cpp" -o "$build/obj/app_crt.o"
PS5_PAYLOAD_SDK="$sdk_root" sh "$cxx" -std=c++20 -O2 -fno-exceptions -fno-rtti \
    -c "$here/ps5_compat.cpp" -o "$build/obj/ps5_compat.o"

echo "==> linking eboot"
"$lld" -T "$here/ps5-pie.ld" --eh-frame-hdr \
    --version-script "$here/exports.map" \
    -e _start -o "$build/yamusic-pie.elf" \
    "$build/obj/app_crt.o" "$build/obj/ps5_compat.o" "${objects[@]}" \
    -L"$sdk_root/target/lib" \
    --start-group \
    "$sdk_root/target/lib/libc++.a" \
    "$sdk_root/target/lib/libc++abi.a" \
    "$sdk_root/target/lib/libunwind.a" \
    "$sdk_root/target/lib/libc.a" \
    "$pacbrew/lib/libz.a" \
    "${pacbrew_libs[@]}" \
    --end-group \
    --as-needed "$sdk_root"/target/lib/*.so

"$tool" link --in "$build/yamusic-pie.elf" --out "$build/eboot.elf" \
    --stub-dir "$sdk_root/target/lib" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf

echo "==> signing and packaging"
"$tool" self --sign --in "$build/eboot.elf" --out "$dist/eboot.bin" --magic 0x1D3D154F
cp "$bp/runtime/libc.prx" "$dist/sce_module/libc.prx"
cp -a "$here/sce_sys/." "$dist/sce_sys/"
rm -rf -- "$dist/assets"
cp -a "$here/assets" "$dist/assets"

"$tool" self --inspect --file "$dist/eboot.bin"
"$tool" self --inspect --file "$dist/sce_module/libc.prx"

# The console refuses to start a title whose files are not world-readable and
# world-executable (CE-107750-0). FTP clients usually drop these bits, so the
# staged folder is left at 0777 and packaged into a ZIP that keeps them.
echo "==> setting 0777 permissions"
chmod -R a=rwx "$dist"

"$here/package-zip.py" "$dist" "$here/dist/$title_id.zip"

bash "$here/package-image.sh" || echo "==> skipped exFAT image (see message above)"

echo
echo "Built: $dist"
echo "Stage the whole folder with ShadowMountPlus (do not copy eboot.bin alone)."
echo "Fix permissions after any copy: platforms/ps5/deploy.sh --chmod-only"
echo "PS5 background audio: the title keeps playing while it owns the audio"
echo "device; the console suspends homebrew payloads when another title takes"
echo "the foreground, so uninterrupted background playback is not available."
