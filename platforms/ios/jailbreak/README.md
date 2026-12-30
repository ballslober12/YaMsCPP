# YaMusic C++ for jailbroken iPhones (.deb)

This folder builds the same SwiftUI client as
[`platforms/ios`](../), but packages it as a Debian package for jailbroken
devices instead of an IPA. It does **not** need an Apple developer account or
`Xcode.xip`: the app is compiled with the Linux Swift toolchain, linked against
a public iPhoneOS SDK and ad-hoc signed with `ldid`.

## Output

```
platforms/ios/jailbreak/dist/
  com.yamusic.cpp_1.0.0_iphoneos-arm64.deb   # rootless (Dopamine, palera1n rootless, ...)
  com.yamusic.cpp_1.0.0_iphoneos-arm.deb     # rootful  (palera1n rootful, checkra1n, ...)
  YaMusic-1.0.0-adhoc.ipa                    # same app, IPA layout, ad-hoc signed
```

Both packages install the app to `Applications/YaMusic.app` (the rootless
package prefixes it with `/var/jb`) and run `uicache` from `postinst`, so the
icon appears without a respring.

## Build

One-time dependencies (downloads the SDK and builds a host `ldid`):

```sh
platforms/ios/jailbreak/build-deb.sh --deps
```

Then:

```sh
platforms/ios/jailbreak/build-deb.sh              # rootless + rootful
platforms/ios/jailbreak/build-deb.sh --rootless   # only one flavour
platforms/ios/jailbreak/build-deb.sh --rootful
```

The script needs:

- **Swift 6+** (`swiftc` in `PATH`, tested with 6.4.3)
- **LLVM lld** (`ld64.lld`; on Debian: `apt install lld`)
- **dpkg-deb** (`apt install dpkg`)
- For `--deps` only: `build-essential`, `git`, `libplist-dev`, `libssl-dev`,
  `libxml2-dev`, `zlib1g-dev` (Debian/Ubuntu names).
- ImageMagick is optional; without it the 1024×1024 icon is copied for every
  icon slot instead of being resized.

The SDK is taken from `platforms/ios/.deps/sdk/iPhoneOS*.sdk` (or `IOS_SDK`).
`--deps` sparse-clones `xybp888/iOS-SDKs` and keeps a single SDK to save disk
space. The default is **iPhoneOS 17.5**, and the app targets **iOS 16.0** so it
works on the common jailbreak range.

> **Why not the 18.x SDK?** iOS 18 split SwiftUI into a separate `SwiftUICore`
> framework. A binary linked against the 18.x SDK records a hard dependency on
> `/System/Library/Frameworks/SwiftUICore.framework/SwiftUICore`, so dyld kills
> it at launch on iOS 16/17 with
> `Library not loaded: .../SwiftUICore.framework/SwiftUICore`. The script refuses
> to link against such an SDK when `MIN_IOS < 18` and verifies the finished
> binary has no `SwiftUICore`/`libswiftSpatial` references.
>
> The public 17.x SDK dumps have two packaging gaps (incomplete `xpc` headers and
> a missing `os.apinotes`) that make a modern Swift compiler fail to import
> Foundation. `build-deb.sh` transparently copies those few header files from
> the 18.6 dump when needed; the app still compiles and links against the 17.5
> frameworks.

## Install

Copy the `.deb` to the device and install with Sileo, Zebra, Filza, or:

```sh
dpkg -i com.yamusic.cpp_1.0.0_iphoneos-arm64.deb
```

Remove it with:

```sh
dpkg -r com.yamusic.cpp
```

Then open **YaMusic C++** from the home screen. Sign in with the device code,
paste a token, or use a phone/email password — exactly like the desktop app.

## IPA instead of a deb

`deb2ipa.sh` extracts the `.app` from a built `.deb` and repacks it as
`Payload/YaMusic.app`, which is what Sideloadly, AltStore, TrollStore and Filza
expect:

```sh
platforms/ios/jailbreak/deb2ipa.sh        # newest .deb -> dist/YaMusic-1.0.0-adhoc.ipa
platforms/ios/jailbreak/deb2ipa.sh path/to/file.deb
platforms/ios/jailbreak/deb2ipa.sh --sign # re-sign with ldid first
```

The default IPA keeps the ad-hoc `ldid` signature, so it works on a jailbroken
device via TrollStore/AppSync/Filza. For a non-jailbroken device, let
Sideloadly or AltStore re-sign it with your Apple ID (the free-account
signature expires after seven days).

## Signing and entitlements

The executable is signed with `ldid -S entitlements.plist`. The entitlements
give the app an `application-identifier` and a `keychain-access-groups` entry
so `TokenStore` can store the OAuth token in the Keychain. No provisioning
profile is involved; the jailbreak's `amfid` patch accepts the ad-hoc
signature.

## How the Linux build works

- `swiftc -target arm64-apple-ios16.0 -sdk <iPhoneOS.sdk>` compiles the Swift
  sources against the SDK's SwiftUI/Foundation/AVFoundation/MediaPlayer modules.
- A minimal resource directory exposes the toolchain's clang headers without
  the Linux `Dispatch`/`Block` module maps that clash with the SDK.
- `ld64.lld` from LLVM links the Mach-O image; `-platform_version ios 16.0
  <sdk>` sets the minimum OS and SDK version in `LC_BUILD_VERSION`.
- `compat_runtime.c` supplies the two runtime entry points that Apple's
  `libswiftCompatibility*` static libraries normally provide. Those libraries
  ship inside Xcode, not inside the SDK. `swift_coroFrameAlloc` is the plain
  `malloc`-based coroutine-frame allocator used by Swift 6.4, and
  `__isPlatformVersionAtLeast` reads `kern.osproductversion` so that
  `#available(iOS 17, *)` correctly returns false on iOS 16.
- `ldid` writes the ad-hoc signature and the Keychain entitlements.

## Limitations

- Built and linked successfully on Linux, but **not run on a physical device**
  in this environment. Test on your own jailbroken iPhone before relying on it.
- The package is arm64 only (no arm64e slice / no 32-bit devices).
- iOS 16.0 or newer is required. The UI uses no iOS 17-only API. The build uses
  an iOS 17.5 SDK on purpose: an iOS 18 SDK would hard-link `SwiftUICore` and
  crash on launch before iOS 18.
- Background playback uses `UIBackgroundModes: audio` and an
  `AVAudioSession` in `.playback`; lock-screen controls come from
  `MPRemoteCommandCenter`.
