#!/usr/bin/env bash
# YaMusic C++ - iPhone (iOS) build helper.
#
# xtool turns the SwiftPM package in this directory into an unsigned .ipa.
# Building requires the following on the host:
#
#   1. Swift 6.4 (or newer) from https://swift.org/install/linux
#   2. Xcode 27.x, supplied as an .xip downloaded from Apple with an Apple ID
#   3. An Apple ID configured through `xtool setup`
#
# The Xcode SDK cannot be fetched anonymously, so this script downloads only
# xtool itself and then explains what is still missing instead of failing with
# an opaque SwiftPM error.

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
deps="$here/.deps"
xtool_version=${XTOOL_VERSION:-1.24.0}
mode=ipa
fetch=0
check_only=0

usage() {
    cat <<'EOF'
usage: platforms/ios/build.sh [--ipa|--app] [--deps] [--check]

  --ipa    produce an unsigned .ipa (default)
  --app    leave an .app bundle in .build/
  --deps   download the xtool AppImage if it is not present
  --check  report missing prerequisites and exit

Environment:
  XTOOL          path to an existing xtool executable
  XTOOL_VERSION  xtool release to download (default: 1.24.0)
EOF
}

for argument in "$@"; do
    case "$argument" in
    --ipa) mode=ipa ;;
    --app) mode=app ;;
    --deps) fetch=1 ;;
    --check) check_only=1 ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
    esac
done

xtool=${XTOOL:-}
if [[ -z $xtool ]]; then
    if command -v xtool >/dev/null 2>&1; then
        xtool=$(command -v xtool)
    elif [[ -x $deps/xtool.AppImage ]]; then
        xtool="$deps/xtool.AppImage"
    fi
fi

download_xtool() {
    local arch url
    arch=$(uname -m)
    case "$arch" in
    x86_64|amd64) arch=x86_64 ;;
    aarch64|arm64) arch=aarch64 ;;
    *) echo "unsupported architecture: $arch" >&2; return 1 ;;
    esac
    mkdir -p "$deps"
    url="https://github.com/xtool-org/xtool/releases/download/${xtool_version}/xtool-${arch}.AppImage"
    echo "==> downloading xtool ${xtool_version} (${arch})"
    curl -fL "$url" -o "$deps/xtool.AppImage"
    chmod +x "$deps/xtool.AppImage"
    xtool="$deps/xtool.AppImage"
}

if [[ -z $xtool || ! -x $xtool ]]; then
    if ((fetch)); then
        download_xtool
    else
        cat >&2 <<'EOF'
xtool was not found.
Run this script with --deps to download it, or install it manually:

  curl -fL "https://github.com/xtool-org/xtool/releases/latest/download/xtool-$(uname -m).AppImage" \
    -o /usr/local/bin/xtool && chmod +x /usr/local/bin/xtool
EOF
        exit 2
    fi
fi

run_xtool() {
    if "$xtool" --help >/dev/null 2>&1; then
        "$xtool" "$@"
    else
        # AppImage needs FUSE on most distributions; this fallback extracts
        # the image into a temp directory and runs it from there.
        "$xtool" --appimage-extract-and-run "$@"
    fi
}

missing=0
if command -v swift >/dev/null 2>&1; then
    printf 'Swift: %s\n' "$(swift --version 2>/dev/null | head -1)"
else
    echo "Swift: NOT FOUND (install Swift 6.4+ from https://swift.org/install/linux)"
    missing=1
fi

if command -v usbmuxd >/dev/null 2>&1; then
    :
else
    echo "usbmuxd: not found (only needed to install straight to a device)"
fi

if ((check_only)); then
    ((missing)) && exit 1
    echo "xtool: $xtool"
    echo "Darwin SDK: $(run_xtool sdk status 2>/dev/null | head -1)"
    exit 0
fi

sdk_state=$(run_xtool sdk status 2>/dev/null || true)
if [[ -z ${XTOOL_ALLOW_NO_SDK:-} && $sdk_state == *"Not installed"* ]]; then
    cat >&2 <<EOF
The Darwin Swift SDK is not installed, so an .ipa cannot be produced yet.

Complete the one-time setup (it asks for your Apple ID and the path to
Xcode.xip downloaded from https://developer.apple.com/download/all/?q=Xcode,
which requires an Apple ID):

  $xtool setup

Then run this script again. Set XTOOL_ALLOW_NO_SDK=1 to try anyway.
EOF
    exit 2
fi

cd "$here"
if [[ $mode == app ]]; then
    echo "==> building .app for iOS"
    run_xtool dev build
else
    echo "==> building unsigned .ipa for iOS"
    run_xtool dev build --ipa
fi
