#!/usr/bin/env bash
# Runs the platform-independent iOS model tests with the Linux Swift
# toolchain. No Apple SDK, Xcode or device is required.

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build="$here/.build"

if ! command -v swiftc >/dev/null 2>&1; then
    echo "swiftc not found; install Swift 6.4+ from https://swift.org/install/linux" >&2
    exit 2
fi

mkdir -p "$build"
swiftc -swift-version 6 -Onone \
    "$here/Sources/YaMusicIOS/Models.swift" \
    "$here/Sources/YaMusicIOS/Crypto.swift" \
    "$here/tests/main.swift" \
    -o "$build/model-tests"
"$build/model-tests"
