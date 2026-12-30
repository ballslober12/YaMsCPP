# YaMusicC++

An unofficial Yandex Music client for Linux, Windows, PlayStation 5 and iPhone.
The desktop and PS5 players are written from scratch in C++20; the iPhone client
is SwiftUI and speaks the same API contract.

The project contains three clients:

- **`libyamusic`** — a pure C++ port of the public API surface of the
  [`yandex-music-api`](https://github.com/MarshalX/yandex-music-api) Python
  library (HTTP layer, OAuth, request signing, typed models, downloads,
  radio/rotor, likes, playlists, albums, artists, search, and the extended
  endpoint set).
- **`yamusic-gui`** — an SDL2 + Dear ImGui music player for Linux, Windows and
  PS5 with phone / device-code login, search, liked tracks, playlists, albums,
  artists, My Wave radio, cover art, queue, time-synced lyrics, Non-Plus ad-free
  playback and audio playback.
- **`YaMusicIOS`** — a native SwiftUI iPhone app with Keychain token storage,
  streaming playback, offline downloads, lock-screen controls, background
  audio and synced lyrics.

There is also **`yamusic-cli`**, a small headless client used to exercise the
library and to script downloads, plus **`yamusic-tests`** with unit tests.

Only the standard library, OpenSSL, SDL2, SDL2_mixer and SDL2_image are
required. No Qt, no libcurl: HTTP is implemented with the vendored header-only
`cpp-httplib`, and JSON with vendored `nlohmann/json`.

## Features

- Login with the OAuth **device flow** (open a URL on any device, enter a code),
  **phone/email + password**, or by pasting an existing token.
- Token and session are persisted to `~/.config/yamusic-cpp/config.json`
  (`%APPDATA%\YaMusicCpp\config.json` on Windows, `/data/yamusic-cpp/config.json`
  on PS5).
- Search across tracks, albums, artists and playlists with tabs.
- Liked tracks: browse, play, like/unlike.
- User playlists and playlist-by-UUID, album pages with track lists,
  artist pages with popular tracks and albums.
- "My Wave" personal radio using the rotor session API, with automatic
  track-start feedback and "more tracks" loading.
- Streaming playback: the resolved track is downloaded to a local cache and
  played with SDL2_mixer (nq / hq / lossless quality selection).
- **Non-Plus / ad-free mode** on every edition: requests streams using the web
  player's anti-ad parameters, prefers full non-preview streams and never calls
  Yandex's ad-insertion endpoints. Always active when the account has no Yandex
  Plus, and toggleable in Settings.
- Cover thumbnails in every track row, plus a clickable cover in the player
  that opens a full **Now Playing** panel with transport, like, lyrics,
  download and repeat controls.
- Vector-drawn UI icons (no icon font required) for navigation, playback,
  likes, downloads, lyrics, queue, search and volume.
- Lyrics viewer backed by the `/tracks/{id}/lyrics` endpoint, with a
  **time-synced** mode: LRC timestamps are parsed locally, the active line is
  highlighted and centred, the list auto-scrolls during playback, and clicking
  a line seeks to it. Plain lyrics remain available as a fallback.
- Offline downloads: save individual tracks or an entire album/playlist,
  persisted in `offline.json` and playable without a network connection.
- Seek bar, play/pause, next/previous, volume and queue panel.
- Shuffle playback and repeat modes: off, repeat track once, repeat track
  twice, or repeat the whole queue.
- Cover art loaded asynchronously and cached as SDL textures.
- Toast notifications for errors; request retries on transient network errors.
- API responses are normalised for both `camelCase` (what Yandex Music
  actually returns for most endpoints) and `snake_case` keys, matching the
  reference Python library's key handling.

## Dependencies

Debian/Ubuntu package names:

```
build-essential cmake pkg-config libssl-dev \
libsdl2-dev libsdl2-mixer-dev libsdl2-image-dev
```

The following are vendored under `third_party/` and need no installation:

- `nlohmann/json` v3.11.3
- `cpp-httplib` v0.18.3 (OpenSSL support enabled)
- Dear ImGui (SDL2 + SDL_Renderer2 backends)

## Build

```sh
cmake -S . -B build
cmake --build build -j8
```

Binaries:

| Path | Description |
| --- | --- |
| `build/yamusic-gui` | desktop player |
| `build/yamusic-cli` | headless API client |
| `build/yamusic-tests` | unit tests |

Run the tests with:

```sh
./build/yamusic-tests
# or
ctest --test-dir build --output-on-failure
```

## Running the GUI

```sh
./build/yamusic-gui
```

On the login screen choose one of:

1. **Sign in with a code** — the app requests a device code, shows
   `https://ya.ru/device` and a short user code. Confirm it in a browser on any
   device and the client receives a token automatically.
2. **Phone / email + password** — the token is obtained through the OAuth
   password grant.
3. **Paste a token** — useful if you already have a Yandex Music OAuth token.

Environment variables:

| Variable | Purpose |
| --- | --- |
| `YAMUSIC_TOKEN` | pre-set a token, skipping the login screen |
| `YAMUSIC_DEMO=1` | run with built-in demo data (no network) |
| `YAMUSIC_DEMO_VIEW=search\|liked\|playlists\|downloads\|album\|artist\|wave\|settings` | initial demo view |
| `YAMUSIC_DEMO_OPEN=nowplaying\|lyrics\|queue` | open a demo panel on startup |
| `YAMUSIC_SELF_TEST=1` | headless self-test: exits after a number of frames |
| `YAMUSIC_SCREENSHOT=/path/out.bmp` | save a screenshot during a self-test run |
| `YAMUSIC_SCREENSHOT_FRAME=45` | frame number to capture (default 45) |
| `YAMUSIC_DEMO_LYRICS_AT=42.5` | pin the demo lyrics clock to this second (testing the highlight) |

Headless smoke test (no X server needed):

```sh
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy YAMUSIC_SELF_TEST=1 ./build/yamusic-gui
```

Demo screenshot:

```sh
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy YAMUSIC_DEMO=1 \
YAMUSIC_DEMO_VIEW=wave YAMUSIC_SELF_TEST=1 \
YAMUSIC_SCREENSHOT=/tmp/yamusic.bmp ./build/yamusic-gui
```

Synced lyrics demo (the highlighted line follows the `YAMUSIC_DEMO_LYRICS_AT`
clock and scrolls with it):

```sh
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy YAMUSIC_DEMO=1 \
YAMUSIC_DEMO_VIEW=search YAMUSIC_DEMO_OPEN=lyrics \
YAMUSIC_DEMO_LYRICS_AT=24 YAMUSIC_SELF_TEST=1 \
YAMUSIC_SCREENSHOT=/tmp/lyrics.bmp ./build/yamusic-gui
```

## Platforms

### Windows

The same C++ GUI builds natively with MSVC + vcpkg (SDL2, SDL2_mixer,
SDL2_image, OpenSSL) and includes Discord Rich Presence over Discord's Windows
named pipe. From a PowerShell prompt:

```powershell
$env:VCPKG_ROOT = 'C:\vcpkg'   # after installing the packages below
powershell -ExecutionPolicy Bypass -File platforms\windows\build.ps1
```

See [`platforms/windows/README.md`](platforms/windows/README.md) for the
one-time vcpkg dependency install, manual CMake options and the staged portable
folder (`platforms/windows/dist/YaMusicCpp-Windows/`, with bundled
`assets/cacert.pem` and font).

Windows binaries can also be cross-built from Linux with MinGW-w64:

```sh
platforms/windows/build-mingw.sh   # static + dynamic portable zips
```

This produces `YaMusicCpp-Windows-static.zip` (single self-contained `.exe`)
and `YaMusicCpp-Windows-dynamic.zip` (`.exe` + bundled SDL2/OpenSSL/MinGW DLLs).

### PlayStation 5

The PS5 build cross-compiles the same C++ GUI with Clang 18 for
`x86_64-sie-ps5`, links the ps5-payload SDK and PacBrew ports, signs an FSELF
and produces a loadable homebrew title folder.

```sh
./platforms/ps5/build.sh --deps   # one-time SDK + PacBrew bootstrap
./platforms/ps5/build.sh          # rebuild
```

Output is written to `platforms/ps5/dist/PPSA24021/`, plus a
`PPSA24021.zip` and an optional `PPSA24021.exfat` image. Stage the whole folder
with ShadowMountPlus; do not copy `eboot.bin` alone, and keep every file and
folder at `0777` (the console answers **CE-107750-0** otherwise — the
`platforms/ps5/deploy.sh --chmod-only` helper fixes an existing install over
FTP). The title is declared as a Games title (`applicationCategoryType 0`) so it
gets the full memory budget and no media-app socket sandbox. The DualSense
drives a virtual pointer (left stick/D-pad, Cross to click, Circle to close,
Square for lyrics, Triangle for the queue, L1/R1 to skip, Options to pause). See
[`platforms/ps5/README.md`](platforms/ps5/README.md) for toolchain details,
controls, install troubleshooting and the background-audio limitation.

**Background audio on PS5:** public homebrew has no background-media mode or
comparable entitlement. The title keeps playing while it is the active title,
but the console suspends homebrew payloads when another title takes the
foreground. This is a platform restriction, not a missing app flag.

### iPhone

The iOS app is a native SwiftUI client built and packaged with
[xtool](https://github.com/xtool-org/xtool), which runs on Linux but still
requires Apple's Xcode SDK:

```sh
platforms/ios/test.sh                   # model + LRC tests, no Apple SDK
platforms/ios/build.sh --deps --check   # download xtool, list missing tools
platforms/ios/.deps/xtool.AppImage setup  # Apple ID + path to Xcode.xip
platforms/ios/build.sh                  # unsigned .ipa
```

The Xcode `.xip` must be downloaded from Apple with an Apple ID and accepted
license; it cannot be fetched anonymously, so this repository cannot ship a
prebuilt IPA. Swift 6.4.3 and xtool 1.24.0 are installed here and the Swift
sources typecheck under `-swift-version 6`, but `xtool sdk status` reports
`Not installed` until that Apple step is completed.

The app enables background audio through `UIBackgroundModes: audio` and an
`AVAudioSession` in `.playback` mode, with lock-screen transport, quality
selection, offline downloads (tap the download icon on any track) and synced
lyrics. Search can return tracks, albums and artists; album pages load their
track list, artist pages show music and discography, and Liked, playlists and
albums have a **Download all** action. The Downloads tab groups saved tracks
by album. The player bar is inset inside each tab so it sits
above the tab bar and never hides Search/Liked/Playlists/Downloads/Settings.
Stream URLs are resolved once and the next queue item is prefetched, so
playback starts without a buffering pause. See
[`platforms/ios/README.md`](platforms/ios/README.md) for signing and install
steps.

#### Jailbroken iPhone (.deb)

A jailbroken device skips the Apple SDK requirement. The same SwiftUI client
is cross-compiled on Linux with a public iPhoneOS SDK, ad-hoc signed with
`ldid` and packaged as a Debian package:

```sh
platforms/ios/jailbreak/build-deb.sh --deps   # SDK + host ldid, one time
platforms/ios/jailbreak/build-deb.sh          # rootless + rootful .deb
```

Output: `platforms/ios/jailbreak/dist/com.yamusic.cpp_1.0.0_iphoneos-arm64.deb`
(rootless, `/var/jb/Applications`) and `..._iphoneos-arm.deb` (rootful,
`/Applications`). Install with `dpkg -i` or Sileo/Zebra/Filza. To get an IPA
instead, run `platforms/ios/jailbreak/deb2ipa.sh`; it produces
`YaMusic-1.0.0-adhoc.ipa` from the packaged app. The app targets
iOS 16+ and needs no provisioning profile. See
[`platforms/ios/jailbreak/README.md`](platforms/ios/jailbreak/README.md).

## CLI

```sh
# Device-flow login; prints a token after confirmation.
./build/yamusic-cli login

# Password grant login.
./build/yamusic-cli password-login user@example.com 'password'

# Use an existing token.
export YAMUSIC_TOKEN='...'

./build/yamusic-cli status
./build/yamusic-cli search "daft punk" all
./build/yamusic-cli liked
./build/yamusic-cli playlists
./build/yamusic-cli download 'trackId:albumId' /tmp/out.mp3 hq
./build/yamusic-cli radio "user:onyourwave"
```

`search`, `radio` and `download` also work anonymously for content that the
API exposes without an account (previews, public search results).

## Configuration and cache

- Config: `$XDG_CONFIG_HOME/yamusic-cpp/config.json`, falling back to
  `~/.config/yamusic-cpp/config.json`.
- Track cache: `~/.cache/yamusic-cpp/tracks/<track>.mp3`.
- Offline download index: `~/.cache/yamusic-cpp/offline.json`.
- Covers: `~/.cache/yamusic-cpp/covers/`.

Deleting the cache is safe; it is repopulated on demand. Deleting the config
logs you out.

On PS5 the same files live under `/data/yamusic-cpp` because homebrew titles
have no desktop home directory. Set `YAMUSIC_DATA_DIR` to override the
location, `YAMUSIC_ASSET_DIR` to override the bundled font/CA directory, and
`YAMUSIC_CA_BUNDLE` to use a different certificate bundle.

## Discord Rich Presence (desktop Linux / macOS / Windows)

The GUI can publish the currently playing track to the running Discord desktop
client over its local IPC socket (no bot token or external `discord-rpc` library
required). Discord requires a **Discord Application ID** to accept presence:

1. Open https://discord.com/developers/applications → **New Application** (any
   name, e.g. "YaMusic C++") → copy the **Application ID**.
2. In YaMusic C++ open **Settings → Discord**, tick *Show what I'm listening to
   in Discord*, and paste the ID into *Discord application ID*. Alternatively
   run the app with `YAMUSIC_DISCORD_CLIENT_ID=<id>`.
3. Settings shows `Status: connected to Discord` once the handshake succeeds.
   Without a valid Application ID Discord replies
   `Invalid Client ID` and no presence appears.

Use `build/yamusic-discord-test <application-id>` to verify the IPC connection:

```
build/yamusic-discord-test 123456789012345678
connected=1 last_error=
```

### Icons / cover art

*Use track cover URL* (`discord_use_cover_url: true`, enabled by default) sends
the current track's Yandex Music cover as a plain `https://` URL in
`large_image`; Discord proxies it into `mp:external/...` and shows the album
cover as the Rich Presence icon. Do **not** prefix the URL with `mp:` yourself —
Discord strips that.

If a track has no cover, Discord falls back to an uploaded application asset:
upload an image under **Developer Portal → Rich Presence → Art Assets** and set
its name in **Settings → Discord → Large icon asset key** (`discord_large_image`
in `config.json`). `discord_small_image` sets an optional small badge.

Rich Presence is disabled automatically on PS5 (no Discord IPC there). This is
local Rich Presence ("listening to" activity), not Discord voice/RTC.

## Project layout

```
include/yam/      public headers (client, http, models)
src/              library implementation
app/              GUI: window, views, audio, image cache, config, async runner
cli/              headless client
tests/            unit tests
third_party/      vendored json, httplib, imgui
platforms/ps5/    PS5 build script, assets, signed title output
platforms/ios/    SwiftUI iPhone client and xtool build helper
yandex-music-api/ untouched upstream Python reference (not built)
```

## API coverage

The C++ client mirrors the reference library's public endpoints, including:

- `init`, account status, settings
- search, track/album/artist lookup, `tracks`, `albumsWithTracks`
- likes: liked tracks, like/unlike, disliked artists
- playlists: user playlists, playlist by UUID/kinds, similar entities,
  description, trailer, collective join
- artists: brief info, tracks, albums, direct/safe-direct albums, also-albums,
  discography, track ids, links, skeleton, clips, donation, trailer, concerts,
  about, disclaimer
- albums: with-tracks, similar entities, trailer, disclaimer
- rotor: account status, stations list, station info/stream/settings/tracks,
  session new/clone/feedback(s), combined sessions, wave last/settings/reset
  (used by My Wave)
- clips, concerts, metatags, labels, credits, disclaimers
- pins, queues, presaves, music history
- search suggestions, liked clips and clip likes
- OAuth device flow, password grant, download-info parsing and signed
  `get-mp3` URL construction

Most convenience methods return typed models (`Track`, `Album`, `Artist`,
`Playlist`, `DownloadInfo`, `Lyrics`, `Status`, `SearchResults`,
`RotorSession`, ...). The extended endpoints return raw `nlohmann::json` so
every server field remains accessible without waiting for a typed wrapper.

## Notes and limitations

- Yandex Music requires an account with an active subscription for full-length
  licensed tracks. Without one, only 30-second previews and freely available
  content can be played. This is a server-side restriction.
- Device-code login uses the public OAuth client identifiers of the official
  mobile app. Yandex may change or revoke them at any time; the password and
  token-paste paths remain available.
- The player is intended for personal use on Linux desktops, PS5 homebrew and
  jailbroken/sideloaded iPhones. PS5 homebrew is suspended when another title
  takes the foreground, so system-level background playback is not available
  there. The iOS build does support background and lock-screen playback.

## Legal

This is an unofficial, educational project. It is not affiliated with or
endorsed by Yandex. "Yandex Music" and related marks belong to Yandex. You are
responsible for complying with Yandex's terms of service and with copyright law
in your jurisdiction. Do not use this project to redistribute or to circumvent
access restrictions for content you have not paid for.
