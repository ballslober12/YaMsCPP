<#
.SYNOPSIS
    Builds YaMusic C++ for Windows x64 with MSVC and vcpkg, then stages a
    portable folder with the executable and bundled assets.

.EXAMPLE
    $env:VCPKG_ROOT = 'C:\vcpkg'
    powershell -ExecutionPolicy Bypass -File platforms\windows\build.ps1

.EXAMPLE
    .\platforms\windows\build.ps1 -VcpkgRoot C:\vcpkg -Clean
#>
param(
    [string] $VcpkgRoot = $env:VCPKG_ROOT,
    [ValidateSet('x64', 'x86')] [string] $Arch = 'x64',
    [switch] $Clean,
    [switch] $SkipTests
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$buildDir = Join-Path $root 'build\windows'
$distDir = Join-Path $root 'platforms\windows\dist\YaMusicCpp-Windows'
$triplet = "$Arch-windows"

if (-not $VcpkgRoot) {
    Write-Error 'VCPKG_ROOT is not set. Install vcpkg and the SDL2/OpenSSL packages first (see platforms/windows/README.md), or pass -VcpkgRoot <path>.'
}
$toolchain = Join-Path $VcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
if (-not (Test-Path $toolchain)) {
    Write-Error "vcpkg toolchain not found: $toolchain"
}

if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}

Write-Host "==> configuring ($Arch, $triplet)" -ForegroundColor Cyan
cmake -S $root -B $buildDir -G 'Visual Studio 17 2022' -A $Arch `
    "-DCMAKE_TOOLCHAIN_FILE=$toolchain" `
    "-DVCPKG_TARGET_TRIPLET=$triplet"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host '==> building Release' -ForegroundColor Cyan
cmake --build $buildDir --config Release --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if (-not $SkipTests) {
    Write-Host '==> running tests' -ForegroundColor Cyan
    & (Join-Path $buildDir 'Release\yamusic-tests.exe')
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & (Join-Path $buildDir 'Release\yamusic-id3-test.exe')
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host '==> staging portable folder' -ForegroundColor Cyan
if (Test-Path $distDir) { Remove-Item -Recurse -Force $distDir }
New-Item -ItemType Directory -Force -Path $distDir | Out-Null
foreach ($file in @('yamusic-gui.exe', 'yamusic-cli.exe', 'assets')) {
    $src = Join-Path $buildDir "Release\$file"
    if (Test-Path $src) { Copy-Item -Recurse -Force $src $distDir }
}
Copy-Item -Force (Join-Path $root 'README.md') $distDir
Copy-Item -Force (Join-Path $PSScriptRoot 'README.md') (Join-Path $distDir 'WINDOWS.md')

Write-Host ''
Write-Host "Built: $distDir" -ForegroundColor Green
Write-Host 'Run yamusic-gui.exe from that folder (assets\cacert.pem and the bundled font stay next to it).'
