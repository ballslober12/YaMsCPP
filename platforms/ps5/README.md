# YaMusic C++ for PlayStation 5

A native PS5 homebrew build of the same C++20 player. It is cross-compiled
with Clang 18 for `x86_64-sie-ps5`, linked against the public
[ps5-payload SDK](https://github.com/ps5-payload-dev/sdk) plus the
[PacBrew](https://github.com/ps5-payload-dev/pacbrew) ports sysroot, signed as
an FSELF and packaged as a normal homebrew title folder.

The toolchain/font/CA bootstrap lives in the
[`ps5-native-app-boilerplate`](https://github.com/drakmor/ps5-native-app-boilerplate)
checkout at `platforms/ps5-native-app-boilerplate`. Its clean-room
`runtime/libc.prx` and FSELF signing tools are reused; the app itself links the
full `libc++`, `libc++abi` and `libunwind` runtimes because it uses exceptions,
RTTI, threads and `std::filesystem`.

## What is included

- SDL2 `sceVideoOut` rendering and the PS5 audio driver through PacBrew's
  `SDL2`, `SDL2_image`, `SDL2_mixer`, `SDL2_ttf` and OpenSSL.
- The complete desktop GUI: login, search, liked tracks, playlists, albums,
  artists, My Wave, covers, queue, shuffle/repeat, offline downloads and the
  time-synced lyrics window.
- DualSense controls (see below), including a virtual pointer.
- Bundled `DejaVuSans.ttf` and `cacert.pem`, so Cyrillic text and HTTPS work
  without relying on host files.
- Writable state under `/download0/yamusic-cpp` (override with
  `YAMUSIC_DATA_DIR`).

## Build

Host requirements: x86_64 Linux, `clang-18`, `lld-18`, `make`, `python3`,
`curl`, `git`, about 1 GB of free space.

```sh
# one-time: fetch SDK, PacBrew sysroot, and build the runtime shim
./platforms/ps5/build.sh --deps

# rebuild the app
./platforms/ps5/build.sh

# clean rebuild
./platforms/ps5/build.sh --clean
```

The first run also clones nothing automatically; the boilerplate must already
be at `platforms/ps5-native-app-boilerplate` (or set `PS5_BOILERPLATE`). The
dependency step downloads roughly 35 MB of SDK and 890 MB of PacBrew packages.

Output:

```
platforms/ps5/dist/PPSA24021/
  eboot.bin                  signed, validated FSELF
  sce_module/libc.prx        runtime shim
  sce_sys/                   param.json, icon0.png, pic0/pic1.dds, snd0.at9
  assets/fonts/DejaVuSans.ttf
  assets/cacert.pem
platforms/ps5/dist/PPSA24021.zip    same folder, modes stored as 0777
platforms/ps5/dist/PPSA24021.exfat  optional single-file image
```

## Install and run

Stage the **whole folder**, not just `eboot.bin`:

```text
/data/homebrew/PPSA24021/...
```

or mount it through ShadowMountPlus. Start it from the console's home screen.
A homebrew loader/payload is required, as with any unsigned PS5 homebrew title.

### Permissions (CE-107750-0)

The console only starts a title whose files are **world-readable and
executable: 0777 on every file and folder**. Some FTP servers and clients
upload as 0644/0755, and the home screen then answers **CE-107750-0** ("Can't
start the game or app").

The build now leaves `dist/PPSA24021` at 0777 and writes `dist/PPSA24021.zip`
with those modes. If you copied by hand, fix the bits over FTP:

```sh
platforms/ps5/deploy.sh --host <PS5 IP> --chmod-only
```

or, in FileZilla, right-click the `PPSA24021` folder → **File permissions** →
`0777`, recurse into subdirectories. After unzipping `PPSA24021.zip`, run
`chmod -R 777 PPSA24021` too: `unzip` applies the local umask and leaves the
folders at `755` even though the archive stores `777`.

### Uploading

`deploy.sh` uploads in binary mode and applies 0777 as it goes:

```sh
platforms/ps5/deploy.sh --host <PS5 IP>
platforms/ps5/deploy.sh --host <PS5 IP> --remove   # uninstall first
```

Defaults: port `2121`, user `anonymous`, password `codex` (ftpsrv).

### If the tile exists but the app still will not start (CE-105773-3)

That code means the home screen has a registration with nothing mounted behind
it, or the jailbreak is stale. It is not an app bug. Do a clean pass:

1. Delete the **YaMusic C++** tile with **Options → Delete**, or
   `platforms/ps5/deploy.sh --host <PS5 IP> --remove`.
2. Remove `/data/homebrew/PPSA24021` (and `PPSA24021.exfat`) over FTP.
3. Reboot the console, rerun the exploit, and load the **latest kstuff**
   (D / NG / Light) and **ShadowMountPlus 1.7beta4 or newer** (beta12+).
4. Upload again with `deploy.sh`, wait ~10 s for the tile, then start it.

Note that `PPSA24021` is a **Games** title (`applicationCategoryType 0`), so it
gets the full memory budget and no media-app sandbox. Earlier builds declared
themselves a media app (`65536`), which restricts socket and audio use and can
conflict with other running titles; the switch to Games also changed
`contentVersion` to `01.001.000`, so the console treats it as a new version.
If the old media tile stays around, delete it before installing.

### exFAT image (fallback)

If permissions keep breaking, use the single-file image instead — an exFAT
image has no permission bits, so nothing can strip them:

```sh
platforms/ps5/package-image.sh          # writes dist/PPSA24021.exfat
platforms/ps5/deploy.sh --host <IP> --remove
platforms/ps5/deploy.sh --host <IP> --image
```

ShadowMountPlus scans `/data/homebrew` for `PPSA24021.exfat` and mounts it. The
folder and the image must not both exist for the same title ID.


## Controls

| Input | Action |
| --- | --- |
| Left stick / D-pad | Virtual pointer / menu movement |
| Cross (A) | Click |
| Circle (B) | Close panel, or go back to Search |
| Square (X) | Open/close synced lyrics for the current track |
| Triangle (Y) | Toggle the queue |
| L1 / R1 | Previous / next track |
| Options (Start) | Play / pause |
| Create (Back) | Open Settings |
| Hold pointer still for 5 s | The cursor fades; move a stick to bring it back |

Keyboard and mouse still work when a USB keyboard is attached, which is useful
for entering the OAuth token.

## Data

- Config, cache, downloads and covers: `/download0/yamusic-cpp`.
- Set `YAMUSIC_DATA_DIR` to override it.
- Set `YAMUSIC_CA_BUNDLE` to use a different CA file.
- The bundled `cacert.pem` is the standard Mozilla bundle from the host.

## Background audio — the honest limitation

Homebrew PS5 titles have no documented background-audio mode and receive no
system entitlement comparable to iOS's `UIBackgroundModes: audio` or Android's
foreground service. The payload owns the audio device while the title is in the
foreground; when another title or system app takes the foreground, the console
suspends the homebrew payload, so uninterrupted playback in another app is not
available through the public homebrew APIs.

The app keeps playing while it is the active title and while the system UI
overlays it. It pauses only when the payload is suspended. This is a platform
restriction, not something an app flag can change; the build is structured so
that if Sony ever exposes a background media API, only the lifecycle wiring
needs to change.

## Identity

- Title ID: `PPSA24021`
- Content ID: `UP9000-PPSA24021_00-YAMUSICC00000001`
- Category: `0` (Games), badge `1`, `gameIntent.launchActivity`
- Content version: `01.001.000`
- Module SDK: `0x02000009`, companion SDK: `0x08050001`

Category `0` is the correct kind for a homebrew title that ships its own
module, and it gets the game memory budget. Category `65536` (a media app)
moves the tile to the Media row but adds a media sandbox that restricts sockets
and audio and conflicts with other running titles, so the build stays on the
Games shelf.

Edit `sce_sys/param.json` and `title_id` in `build.sh` together if you need a
different identity. Bump `contentVersion` whenever you replace an installed
build; the console caches the old registration otherwise.
