# YaMusic C++ for Windows

Native Windows x64 build of the same SDL2 + Dear ImGui C++20 player used on
Linux and PS5. It includes **Non-Plus / ad-free playback**, Discord Rich
Presence over Windows named pipes, synced LRC lyrics, offline downloads and all
the usual Yandex Music features.

## Requirements

- Windows 10/11 x64
- Visual Studio 2022 with the *Desktop development with C++* workload
- CMake 3.16+ (bundled with Visual Studio or installed separately)
- [vcpkg](https://github.com/microsoft/vcpkg) for SDL2, SDL2_mixer,
  SDL2_image and OpenSSL

## One-time dependency setup

From a PowerShell prompt (e.g. in `C:\`):

```powershell
git clone https://github.com/microsoft/vcpkg
.\vcpkg\bootstrap-vcpkg.bat
.\vcpkg\vcpkg install sdl2:x64-windows sdl2-mixer:x64-windows sdl2-image:x64-windows openssl:x64-windows
```

## Build

```powershell
$env:VCPKG_ROOT = 'C:\vcpkg'
powershell -ExecutionPolicy Bypass -File platforms\windows\build.ps1
```

Or from Command Prompt:

```bat
set VCPKG_ROOT=C:\vcpkg
platforms\windows\build.bat
```

The script configures CMake with the vcpkg toolchain, builds `Release`,
runs `yamusic-tests.exe` and `yamusic-id3-test.exe`, and stages a portable
folder at `platforms\windows\dist\YaMusicCpp-Windows\`:

```
YaMusicCpp-Windows\
  yamusic-gui.exe
  yamusic-cli.exe
  assets\
    cacert.pem
    fonts\DejaVuSans.ttf
  README.md
  WINDOWS.md
```

You can also build manually:

```powershell
cmake -S . -B build\windows -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build\windows --config Release
```

## Cross-building on Linux with MinGW-w64 (static or dynamic)

You can build Windows x64 binaries from Linux without Visual Studio. The script
downloads the official SDL2 mingw dev packages, cross-compiles OpenSSL 3, and
produces two portable zips:

- `YaMusicCpp-Windows-static.zip` — one self-contained `yamusic-gui.exe`
  (SDL2, SDL2_mixer, SDL2_image, OpenSSL and the C++ runtime linked statically;
  only standard Windows system DLLs are needed).
- `YaMusicCpp-Windows-dynamic.zip` — smaller `.exe` plus the 8 bundled SDL2,
  OpenSSL and MinGW runtime DLLs.

```sh
sudo apt install g++-mingw-w64-x86-64-posix cmake perl make curl python3
platforms/windows/build-mingw.sh           # both variants
platforms/windows/build-mingw.sh --static  # or just one
platforms/windows/build-mingw.sh --dynamic
```

Downloaded dependencies are cached in `YAM_MINGW_DEPS` (default
`~/.cache/yamusic-mingw`), so subsequent builds are fast. The CMake toolchain
is `platforms/windows/mingw-toolchain.cmake` (`-DYAM_MINGW=ON`,
`-DYAM_STATIC=ON|OFF`).

## Running

Double-click `yamusic-gui.exe` from the staged folder so it finds `assets\`
(bundled CA certificates and a Cyrillic-capable font). The app stores its
config at `%APPDATA%\YaMusicCpp\config.json`, its track cache at
`%LOCALAPPDATA%\YaMusicCpp\cache`, and its startup log at
`%TEMP%\yamusic-cpp\startup.log`.

### Non-Plus / ad-free

**Settings → Non-Plus / ad-free playback** is on by default and is always
active on accounts without Yandex Plus. It requests `/download-info` with the
web player's anti-ad parameters, prefers full non-preview streams, and never
calls Yandex's ad-insertion endpoints. Tracks Yandex licenses only to Plus
subscribers still require an active subscription and show a clear error.

### Discord Rich Presence

Works on Windows through Discord's local named pipe (`\\?\pipe\discord-ipc-0`),
with dynamic track cover art. Set your Application ID in **Settings → Discord**
(or `YAMUSIC_DISCORD_CLIENT_ID`). No bot token or external `discord-rpc`
library is needed.
