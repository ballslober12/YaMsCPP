# YaMusic C++ for iPhone

A native SwiftUI Yandex Music client for iOS 16+. It mirrors the API surface
used by the desktop C++ player (device-code OAuth, search, liked tracks,
playlists, signed stream download, LRC lyrics) while using Apple's own
framework stack: `URLSession`, `CryptoKit`, `AVPlayer` and `AVAudioSession`.

## Features

- **Device-code login**: request a code, open `ya.ru/device`, and the token
  arrives automatically. An existing OAuth token can also be pasted.
- **Token in the Keychain**, not in `UserDefaults` or the app bundle.
- **Search** the catalogue with an All / Tracks / Albums / Artists switcher.
  The All view lists artists, albums and tracks together; an album page loads
  its track list from the API's volume arrays and can play or download the
  whole release; an artist page shows their popular tracks and discography.
- **Liked tracks** and **user playlists**, with playlist detail pages.
- **Streaming playback** through `AVPlayer`, resolving the signed
  `download-info` → XML → `get-mp3` URL exactly like the C++ client. Stream
  URLs are cached per track and the next queue item is prefetched, and
  `playImmediately` starts audio without AVPlayer's full stall buffer.
- **Offline downloads**: the download icon on every track saves it to
  `Documents/Downloads`; an album page, a playlist and the Liked screen have a
  **Download all** action; the Downloads tab groups tracks by album and plays
  them without a connection. The index survives relaunches.
- **Synced lyrics**: the sheet highlights the line matching the player clock,
  auto-scrolls to it, and seeks when a line is tapped. Plain (unsynced) LRC
  text is shown as a fallback.
- **Background audio** enabled through `UIBackgroundModes: audio` plus an
  `AVAudioSession` in `.playback` mode. Audio continues when the app is
  backgrounded or the phone is locked.
- **Lock-screen controls**: play/pause, next/previous, elapsed time and
  scrubbing via `MPRemoteCommandCenter`, with cover art in the Now Playing
  card.
- **Persistent tab bar**: the now-playing bar is inset inside each tab, so it
  sits above the tab bar and Search, Liked, Playlists, Downloads and Settings
  stay tappable while a track is playing. Starting a track shows the bar and a
  buffering spinner immediately.
- **Non-Plus / ad-free mode**: enabled automatically for accounts without
  Yandex Plus (and optionally toggleable in Settings). Streams are requested
  with the web player's anti-ad parameters so `/download-info` does not
  substitute an ad preroll for the track, full non-preview variants are
  preferred, and Yandex's ad-insertion endpoints are never called. Full-length
  availability for Plus-only tracks is still decided server-side.
- **Settings**: account details, stream quality (economy / high / lossless),
  Non-Plus toggle and sign-out.
  Interruptions (calls, other audio apps) pause playback and resume when iOS
  permits.

## Project layout

```
platforms/ios/
  Package.swift              SwiftPM library target (xtool packs it as an app)
  xtool.yml                  bundle id, product, Info.plist and icon
  Info.plist                 background audio + display name
  icon.png                   1024x1024 launcher icon
  Sources/YaMusicIOS/
    YaMusicApp.swift         app entry point
    ContentView.swift        login, tabs, search/artists/albums, player bar, rows
    LyricsView.swift         synced lyrics sheet
    SettingsView.swift       account, quality, Non-Plus, sign-out
    Models.swift             tolerant API models and the LRC parser
    API.swift                async Yandex Music / OAuth client, anti-ad streams
    Downloads.swift          download storage, batches, album grouping
    Player.swift             AVPlayer, buffering state, audio session, Now Playing
    AppModel.swift           observable screen state, stream cache, downloads
    TokenStore.swift         Keychain storage
  tests/main.swift           platform-independent model and LRC tests
  build.sh                   xtool build helper
  test.sh                    runs the model tests with the Linux toolchain
```

The iOS app does not embed the desktop C++ core: that core depends on OpenSSL,
SDL2 and cpp-httplib binaries that would each need a separate iOS cross-build.
The Swift client uses the same endpoints and parsing rules, so behaviour stays
in sync without shipping a second copy of those libraries.

## Testing without an Apple SDK

The model layer and LRC parser are pure Foundation and run on Linux:

```sh
platforms/ios/test.sh
```

That checks cover-URL building, camelCase/snake_case parsing, playlist ids,
mosaic covers, album/artist response shapes and the timestamp parser. It is
also how the Swift 6 strict concurrency warnings for `API.swift` and
`Models.swift` were verified.

The HTTP client was additionally exercised against the live API (account,
search, liked tracks, playlists, playlist detail, track lookup, the signed
LRC lyrics fetch and the signed `download-info` → XML → `get-mp3` stream URL),
so only Apple-framework code remains untested until it is built on a Mac or
with xtool.

## Build requirements

xtool can build and sign iOS apps on Linux, but it is not a full replacement
for Apple's SDK:

1. **Swift 6.4+** — install from <https://swift.org/install/linux>. The current
   build was verified with Swift 6.4.3 (Debian 13 tarball).
2. **Xcode.xip** — download from
   <https://developer.apple.com/download/all/?q=Xcode>. This page requires an
   Apple ID, and the `.xip` is under Apple's license; it cannot be fetched
   anonymously from this repository or CI.
3. **An Apple ID for `xtool setup`** — password mode works with a free Apple
   ID; API-key mode needs a paid developer membership.
4. **usbmuxd** — only needed to install directly to a device
   (`apt install usbmuxd`).

The xtool AppImage can be downloaded without an Apple ID:

```sh
platforms/ios/build.sh --deps --check
```

That stores `platforms/ios/.deps/xtool.AppImage` and reports whether Swift and
the Darwin SDK are present. On this machine Swift 6.4.3 and xtool 1.24.0 are
installed, but `xtool sdk status` reports `Not installed`: generating the
Darwin SDK requires the Apple ID + Xcode.xip step below.

## Building the IPA

One-time setup (interactive, needs the Apple ID and the `Xcode.xip` path):

```sh
platforms/ios/build.sh --deps --check   # download xtool + report missing tools
platforms/ios/.deps/xtool.AppImage setup
```

Then build:

```sh
platforms/ios/build.sh          # unsigned .ipa in .build/
platforms/ios/build.sh --app    # .app bundle instead
```

`build.sh` refuses to start when the Darwin SDK is missing and prints the exact
setup command. Set `XTOOL_ALLOW_NO_SDK=1` to bypass that check.

The output is unsigned. Sign and install it with a tool that can use your
development certificate (Sideloadly, AltStore, or `xtool dev build --sign`
after `xtool auth`). A free Apple ID signature expires after seven days;
re-sign and reinstall when it does.

## Jailbroken iPhone (.deb)

A jailbroken device does not need the Apple SDK step above. The client can be
cross-compiled on Linux against a public iPhoneOS SDK and packaged as a
rootless or rootful Debian package:

```sh
platforms/ios/jailbreak/build-deb.sh --deps     # SDK + host ldid, one time
platforms/ios/jailbreak/build-deb.sh            # both .deb flavours
```

Output lands in `platforms/ios/jailbreak/dist/`:

- `com.yamusic.cpp_1.0.0_iphoneos-arm64.deb` — rootless (`/var/jb/Applications`)
- `com.yamusic.cpp_1.0.0_iphoneos-arm.deb` — rootful (`/Applications`)
- `YaMusic-1.0.0-adhoc.ipa` — the same app as an IPA, from `jailbreak/deb2ipa.sh`

Install with `dpkg -i`, Sileo, Zebra or Filza. The package is ad-hoc signed
with `ldid` and includes Keychain entitlements, so no provisioning profile is
involved. See [`jailbreak/README.md`](jailbreak/README.md) for the toolchain
details, the availability shim and the device-testing caveat.

## Behaviour and limitations

- Non-Plus mode removes ad prerolls/insertions on the client side, but cannot
  unlock tracks that Yandex only licenses to Plus subscribers; those return a
  clear "requires Yandex Plus" error (or a 30-second preview when that is all
  the API offers). This is a server-side restriction, not an app bug.
- Background audio keeps playing while iOS keeps the app alive. iOS may still
  reclaim the app under memory pressure; the audio session category is the
  supported mechanism, and it is what Apple Music-style apps use.
- Device-code OAuth uses the public client identifiers of the official mobile
  app. Yandex can revoke them; pasting a token remains available.
- The app is portrait-only and targets iOS 16+.
- This is an unofficial educational client, not affiliated with Yandex. Do not
  use it to redistribute content you have not paid for.
