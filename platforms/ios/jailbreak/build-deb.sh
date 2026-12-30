#!/usr/bin/env bash
# YaMusic C++ - jailbroken iPhone .deb builder.
#
# Compiles the SwiftUI client for arm64 iOS with the Linux Swift toolchain and
# an iPhoneOS SDK, ad-hoc signs it with ldid, and packages it as a Debian
# package for rootless or rootful jailbreaks.
#
#   platforms/ios/jailbreak/build-deb.sh --deps     # one-time SDK + ldid
#   platforms/ios/jailbreak/build-deb.sh            # both .deb flavours
#   platforms/ios/jailbreak/build-deb.sh --rootless # only rootless
#
# Environment:
#   IOS_SDK        path to an iPhoneOS*.sdk (overrides .deps discovery)
#   LDID           path to a host ldid binary
#   SDK_VERSION    SDK to fetch with --deps (default 17.5)
#   MIN_IOS        deployment target (default 16.0)
#   VERSION        package version (default 1.0.0)

set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ios=$(cd -- "$here/.." && pwd)
root=$(cd -- "$ios/../.." && pwd)
deps="$ios/.deps"
build="$here/.build"
dist="$here/dist"

APP_NAME=YaMusic
BUNDLE_ID=com.yamusic.cpp
DISPLAY_NAME="YaMusic C++"
VERSION=${VERSION:-1.0.0}
SDK_VERSION=${SDK_VERSION:-17.5}
MIN_IOS=${MIN_IOS:-16.0}
SWIFT_LANGUAGE=${SWIFT_LANGUAGE:-6}

fetch=0
clean=0
sdk=${IOS_SDK:-}
ldid=${LDID:-}
schemes=()

usage() {
    sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --deps) fetch=1 ;;
        --clean) clean=1 ;;
        --rootless) schemes+=(rootless) ;;
        --rootful) schemes+=(rootful) ;;
        --sdk) sdk=${2:?--sdk needs a path}; shift ;;
        --ldid) ldid=${2:?--ldid needs a path}; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done
(( ${#schemes[@]} )) || schemes=(rootless rootful)

if ((fetch)); then
    echo "==> fetching iPhoneOS $SDK_VERSION SDK"
    mkdir -p "$deps/sdk"
    if [[ -L "$deps/sdk-repo" || ! -d "$deps/sdk-repo/.git" ]]; then
        rm -rf -- "$deps/sdk-repo"
        git clone --depth 1 --filter=blob:none --sparse -b master \
            https://github.com/xybp888/iOS-SDKs.git "$deps/sdk-repo"
    fi
    # The 17.x SDK dumps ship incomplete XPC headers and omit os.apinotes,
    # which newer Swift compilers need to import Foundation. Take those few
    # files from the 18.6 dump; the app still links against 17.5 frameworks.
    sparse=("/iPhoneOS$SDK_VERSION.sdk/")
    if [[ $SDK_VERSION != 18.6 ]]; then
        sparse+=(
            "/iPhoneOS18.6.sdk/usr/include/xpc/"
            "/iPhoneOS18.6.sdk/usr/include/xpc.modulemap"
            "/iPhoneOS18.6.sdk/usr/include/os.apinotes"
            "/iPhoneOS18.6.sdk/usr/include/_time.apinotes"
        )
    fi
    git -C "$deps/sdk-repo" sparse-checkout set --no-cone "${sparse[@]}"
    git -C "$deps/sdk-repo" checkout -- "iPhoneOS$SDK_VERSION.sdk" 2>/dev/null || true
    ln -sfn "$deps/sdk-repo/iPhoneOS$SDK_VERSION.sdk" \
        "$deps/sdk/iPhoneOS$SDK_VERSION.sdk"

    echo "==> building host ldid"
    if [[ ! -x "$deps/ldid" ]]; then
        if [[ ! -d "$deps/ldid-src/.git" ]]; then
            git clone --depth 1 https://github.com/ProcursusTeam/ldid.git "$deps/ldid-src"
        fi
        make -C "$deps/ldid-src" -j"$(nproc)"
        cp "$deps/ldid-src/ldid" "$deps/ldid"
    fi
fi

if [[ -z $sdk ]]; then
    # Prefer the SDK matching SDK_VERSION; picking the newest installed SDK can
    # silently select an iOS 18 SDK, whose SwiftUI is split into SwiftUICore
    # and therefore crashes at launch on iOS 16/17.
    if [[ -d "$deps/sdk/iPhoneOS$SDK_VERSION.sdk" ]]; then
        sdk="$deps/sdk/iPhoneOS$SDK_VERSION.sdk"
    elif compgen -G "$deps/sdk/iPhoneOS*.sdk" >/dev/null; then
        sdk=$(ls -d "$deps"/sdk/iPhoneOS*.sdk | sort -V | tail -1)
    fi
fi
if [[ -z $sdk || ! -d $sdk ]]; then
    cat >&2 <<EOF
No iPhoneOS SDK found.

Run the one-time setup (downloads the SDK and builds ldid):

  $here/build-deb.sh --deps

Or point IOS_SDK at an extracted iPhoneOS*.sdk.
EOF
    exit 2
fi

if [[ -z $ldid ]]; then
    for candidate in "$deps/ldid" "$(command -v ldid 2>/dev/null || true)"; do
        if [[ -n $candidate && -x $candidate ]]; then ldid=$candidate; break; fi
    done
fi
if [[ -z $ldid || ! -x $ldid ]]; then
    echo "ldid not found. Run '$here/build-deb.sh --deps' or set LDID." >&2
    exit 2
fi

swiftc=${SWIFTC:-$(command -v swiftc || true)}
if [[ -z $swiftc ]]; then
    echo "swiftc not found. Install Swift 6+ (https://swift.org/install/linux)." >&2
    exit 2
fi
# Resolve the toolchain root, but invoke the `swiftc` symlink: swift-driver
# changes behaviour based on argv[0].
swift_real=$(readlink -f "$swiftc")
swift_bin=$(dirname "$swift_real")
swift_root=$(cd -- "$swift_bin/.." && pwd)
swiftc="$swift_bin/swiftc"
if [[ ! -x $swiftc ]]; then swiftc=$swift_real; fi
clang_dir=$(ls -d "$swift_root"/lib/clang/* 2>/dev/null | sort -V | tail -1)
if [[ -z $clang_dir ]]; then
    echo "Cannot find clang builtin headers under $swift_root/lib/clang." >&2
    exit 2
fi

# LLVM's Mach-O linker supports -platform_version ios; Swift's bundled lld
# does not, so prefer the system lld (lld-18 and newer work).
ld64=${LD64:-}
if [[ -z $ld64 ]]; then
    for candidate in /usr/lib/llvm-*/bin/ld64.lld "$(command -v ld64.lld 2>/dev/null || true)"; do
        if [[ -x $candidate ]]; then ld64=$candidate; break; fi
    done
fi
if [[ -z $ld64 || ! -x $ld64 ]]; then
    echo "ld64.lld not found. Install lld (apt install lld) or set LD64." >&2
    exit 2
fi
sdk_version=$(basename "$sdk" | sed -E 's/^iPhoneOS(.*)\.sdk$/\1/')

# iOS 18 split SwiftUI into a new SwiftUICore framework. An app linked against
# that SDK hard-links /System/Library/Frameworks/SwiftUICore.framework, which
# does not exist before iOS 18, so dyld kills it at launch on iOS 16/17. Keep
# building against an iOS 17 SDK (SwiftUI is still monolithic there).
if [[ -f "$sdk/System/Library/Frameworks/SwiftUICore.framework/SwiftUICore.tbd" ]]; then
    case "$MIN_IOS" in
        18.*|19.*) ;;
        *)
            cat >&2 <<EOF
SDK $sdk_version splits SwiftUI into SwiftUICore (iOS 18+).
An app built with it crashes on launch on iOS < 18 with:
  Library not loaded: /System/Library/Frameworks/SwiftUICore.framework/SwiftUICore

Use an iOS 17.x SDK instead, for example:

  SDK_VERSION=17.5 $here/build-deb.sh --deps
  $here/build-deb.sh
EOF
            exit 2
            ;;
    esac
fi

# The public 17.x SDK dumps have two packaging gaps that break a modern Swift
# compiler: xpc.modulemap omits session/listener/rich_error and os.apinotes is
# missing, so importing Foundation fails with "no type named OSLog". Copy the
# corresponding files from the 18.6 dump. They only add declarations; the app
# still links against the 17.5 frameworks, so it stays iOS 16/17 compatible.
prepare_sdk() {
    local inc="$sdk/usr/include" patch=""
    if [[ -f "$inc/os.apinotes" ]] && \
       grep -q 'xpc/session.h' "$inc/xpc.modulemap" 2>/dev/null && \
       grep -q 'XPC_ASSUME_NONNULL_BEGIN' "$inc/xpc/base.h" 2>/dev/null; then
        return 0
    fi
    for candidate in \
        "$deps/sdk-repo/iPhoneOS18.6.sdk/usr/include" \
        "$deps/sdk/iPhoneOS18.6.sdk/usr/include"; do
        if [[ -d "$candidate/xpc" && -f "$candidate/os.apinotes" && \
              -f "$candidate/_time.apinotes" && -f "$candidate/xpc.modulemap" ]]; then
            patch=$candidate
            break
        fi
    done
    if [[ -z $patch ]]; then
        cat >&2 <<EOF
warning: this SDK is missing XPC/apinotes headers needed by a modern Swift compiler.
         If the build fails with "no type named OSLog" or "OS_xpc_listener",
         run:  SDK_VERSION=$SDK_VERSION $here/build-deb.sh --deps
EOF
        return 0
    fi
    case "$sdk" in
        "$deps"/*) ;;
        *)
            echo "warning: $sdk is outside $deps; not patching it." >&2
            return 0
            ;;
    esac
    echo "==> patching SDK headers (XPC + apinotes) for this compiler"
    rm -rf "$inc/xpc"
    cp -a "$patch/xpc" "$inc/xpc"
    cp -a "$patch/xpc.modulemap" "$inc/xpc.modulemap"
    cp -a "$patch/os.apinotes" "$inc/os.apinotes"
    cp -a "$patch/_time.apinotes" "$inc/_time.apinotes"
}
prepare_sdk

# Swift's ClangImporter looks for <resource-dir>/clang; point it at the
# toolchain's clang headers and leave the rest of the resource dir empty so
# the Linux-specific Dispatch/Block modulemaps do not clash with the SDK.
resource="$build/resource"
mkdir -p "$resource/iphoneos"
ln -sfn "$clang_dir" "$resource/clang"

if ((clean)); then
    rm -rf "$build/app"
fi

appdir="$build/app/$APP_NAME.app"
rm -rf "$appdir"
mkdir -p "$appdir"

echo "==> compiling $APP_NAME for arm64 iOS $MIN_IOS"
echo "    SDK:   $sdk"
echo "    Swift: $($swiftc --version | head -1)"

compat_obj="$build/compat.o"
"$swift_root/bin/clang" \
    -target "arm64-apple-ios$MIN_IOS" \
    -isysroot "$sdk" \
    -O2 -c "$here/compat_runtime.c" -o "$compat_obj"

# Keep Clang's module cache inside the build directory and start it clean.
# Reusing the global cache across SDK/header changes makes Clang load a stale
# PCM next to a freshly built one ("module 'Darwin' is defined in both ...").
modules="$build/modulecache"
rm -rf "$modules"
mkdir -p "$modules"

sources=("$ios"/Sources/YaMusicIOS/*.swift)
"$swiftc" \
    -Xfrontend -disable-autolinking-runtime-compatibility \
    -swift-version "$SWIFT_LANGUAGE" \
    -target "arm64-apple-ios$MIN_IOS" \
    -sdk "$sdk" \
    -resource-dir "$resource" \
    -parse-as-library \
    -O \
    -module-name "$APP_NAME" \
    -Xcc -fmodules-cache-path="$modules" \
    -use-ld="$ld64" \
    -Xlinker -platform_version -Xlinker ios \
    -Xlinker "$MIN_IOS" -Xlinker "$sdk_version" \
    -framework SwiftUI \
    -framework UIKit \
    -framework Foundation \
    -framework AVFoundation \
    -framework AVFAudio \
    -framework MediaPlayer \
    -framework Security \
    -framework Combine \
    -framework CoreGraphics \
    -o "$appdir/$APP_NAME" \
    "${sources[@]}" "$compat_obj"

# Guard against accidentally re-introducing a framework that only exists on a
# newer iOS than the deployment target. These are hard links, so dyld would
# abort the process before main() on an older device.
for bad in "SwiftUICore.framework" "libswiftSpatial"; do
    if grep -aq "$bad" "$appdir/$APP_NAME"; then
        echo "error: $APP_NAME links $bad, which is unavailable on iOS $MIN_IOS" >&2
        echo "       rebuild with an older SDK (SDK_VERSION=17.5)." >&2
        exit 1
    fi
done

# MARK: Bundle metadata

sanitized_version=${VERSION//[^0-9.]/}
cat >"$appdir/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key>
    <string>en</string>
    <key>CFBundleDisplayName</key>
    <string>$DISPLAY_NAME</string>
    <key>CFBundleExecutable</key>
    <string>$APP_NAME</string>
    <key>CFBundleIdentifier</key>
    <string>$BUNDLE_ID</string>
    <key>CFBundleInfoDictionaryVersion</key>
    <string>6.0</string>
    <key>CFBundleName</key>
    <string>$APP_NAME</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>CFBundleShortVersionString</key>
    <string>$sanitized_version</string>
    <key>CFBundleVersion</key>
    <string>$sanitized_version</string>
    <key>CFBundleSupportedPlatforms</key>
    <array><string>iPhoneOS</string></array>
    <key>LSRequiresIPhoneOS</key>
    <true/>
    <key>MinimumOSVersion</key>
    <string>$MIN_IOS</string>
    <key>UIDeviceFamily</key>
    <array><integer>1</integer><integer>2</integer></array>
    <key>UIBackgroundModes</key>
    <array><string>audio</string></array>
    <key>UILaunchScreen</key>
    <dict/>
    <key>UIRequiresFullScreen</key>
    <false/>
    <key>UIApplicationSceneManifest</key>
    <dict>
        <key>UIApplicationSupportsMultipleScenes</key>
        <false/>
    </dict>
    <key>UISupportedInterfaceOrientations</key>
    <array><string>UIInterfaceOrientationPortrait</string></array>
    <key>CFBundleIcons</key>
    <dict>
        <key>CFBundlePrimaryIcon</key>
        <dict>
            <key>CFBundleIconFiles</key>
            <array><string>AppIcon60x60</string></array>
        </dict>
    </dict>
    <key>CFBundleIcons~ipad</key>
    <dict>
        <key>CFBundlePrimaryIcon</key>
        <dict>
            <key>CFBundleIconFiles</key>
            <array>
                <string>AppIcon60x60</string>
                <string>AppIcon76x76</string>
                <string>AppIcon83.5x83.5</string>
            </array>
        </dict>
    </dict>
</dict>
</plist>
EOF

printf 'APPL????' >"$appdir/PkgInfo"

icon_source="$ios/icon.png"
if [[ -f $icon_source ]]; then
    scaler=""
    if command -v magick >/dev/null 2>&1; then scaler="magick"; 
    elif command -v convert >/dev/null 2>&1; then scaler="convert"; fi
    resize() {
        local size=$1 name=$2
        if [[ -n $scaler ]]; then
            "$scaler" "$icon_source" -resize "${size}x${size}" "$appdir/$name"
        else
            cp "$icon_source" "$appdir/$name"
        fi
    }
    resize 120 AppIcon60x60@2x.png
    resize 180 AppIcon60x60@3x.png
    resize 76  AppIcon76x76.png
    resize 152 AppIcon76x76@2x~ipad.png
    resize 167 "AppIcon83.5x83.5@2x~ipad.png"
fi

cat >"$here/entitlements.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>application-identifier</key>
    <string>$BUNDLE_ID</string>
    <key>com.apple.developer.team-identifier</key>
    <string>$BUNDLE_ID</string>
    <key>keychain-access-groups</key>
    <array><string>$BUNDLE_ID</string></array>
    <key>get-task-allow</key>
    <true/>
</dict>
</plist>
EOF

echo "==> ad-hoc signing"
"$ldid" -S"$here/entitlements.plist" "$appdir/$APP_NAME"
"$ldid" -e "$appdir/$APP_NAME" >/dev/null

# MARK: Debian packages

make_deb() {
    local scheme=$1 arch prefix app_rel stage out
    case "$scheme" in
        rootless) arch=iphoneos-arm64; prefix=/var/jb ;;
        rootful)  arch=iphoneos-arm;   prefix= ;;
    esac
    app_rel="${prefix#/}/Applications/$APP_NAME.app"
    stage="$build/stage-$scheme"
    out="$dist/${BUNDLE_ID}_${VERSION}_${arch}.deb"

    rm -rf "$stage"
    mkdir -p "$stage/DEBIAN" "$stage/$app_rel"
    cp -a "$appdir/." "$stage/$app_rel/"

    local installed_size
    installed_size=$(du -sk "$stage" | cut -f1)

    cat >"$stage/DEBIAN/control" <<EOF
Package: $BUNDLE_ID
Name: $DISPLAY_NAME
Version: $VERSION
Architecture: $arch
Description: Native Yandex Music client with synced lyrics and background audio
 A pure SwiftUI Yandex Music player for jailbroken iPhones. It supports
 device-code or token login, search, liked tracks, playlists, streaming
 playback, background audio, lock-screen controls and time-synced LRC
 lyrics.
Maintainer: YaMusic C++ <noreply@example.com>
Author: YaMusic C++
Section: Applications
Priority: optional
Depends: firmware (>= $MIN_IOS), uikittools
Installed-Size: $installed_size
EOF

    cat >"$stage/DEBIAN/postinst" <<EOF
#!/bin/sh
set -e
APP="$prefix/Applications/$APP_NAME.app"
UICACHE="$prefix/usr/bin/uicache"
if [ -x "\$UICACHE" ]; then
    "\$UICACHE" -p "\$APP" >/dev/null 2>&1 || "\$UICACHE" -a >/dev/null 2>&1 || true
elif command -v uicache >/dev/null 2>&1; then
    uicache -p "\$APP" >/dev/null 2>&1 || uicache -a >/dev/null 2>&1 || true
fi
exit 0
EOF

    cat >"$stage/DEBIAN/postrm" <<EOF
#!/bin/sh
set -e
UICACHE="$prefix/usr/bin/uicache"
if [ -x "\$UICACHE" ]; then
    "\$UICACHE" -a >/dev/null 2>&1 || true
elif command -v uicache >/dev/null 2>&1; then
    uicache -a >/dev/null 2>&1 || true
fi
exit 0
EOF
    chmod 0755 "$stage/DEBIAN/postinst" "$stage/DEBIAN/postrm"

    mkdir -p "$dist"
    rm -f "$out"
    dpkg-deb --build --root-owner-group -Zxz "$stage" "$out" >/dev/null
    echo "    $(basename "$out")  ($(du -h "$out" | cut -f1), $arch)"
}

echo "==> packaging"
for scheme in "${schemes[@]}"; do make_deb "$scheme"; done

echo
echo "Built in $dist"
echo "Install with: dpkg -i <file>.deb   (or open it in Sileo/Zebra/Filza)"
echo "Then launch '$DISPLAY_NAME' from the home screen."
