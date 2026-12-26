$ErrorActionPreference = "Stop"
Set-Location -Path $PSScriptRoot
if (-not (Test-Path "vendor\imgui\imgui.cpp")) {
        if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
                Write-Host "The vendor libraries are missing and git was not found. Clone with --recurse-submodules, or install git and run this again."
                exit 1
        }
        Write-Host "Fetching the vendor libraries (imgui)."
        git submodule update --init --recursive
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
$msys = if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { "C:\msys64" }
$fresh = $false
if (-not (Test-Path "$msys\usr\bin\pacman.exe")) {
        if ($env:MSYS2_ROOT -or -not (Get-Command winget -ErrorAction SilentlyContinue)) {
                Write-Host "MSYS2 was not found at $msys. Install it from https://www.msys2.org, or set MSYS2_ROOT to where it is."
                exit 1
        }
        Write-Host "Installing MSYS2"
        winget install --id MSYS2.MSYS2 -e --accept-source-agreements --accept-package-agreements --disable-interactivity
        if (-not (Test-Path "$msys\usr\bin\pacman.exe")) {
                Write-Host "MSYS2 could not be installed. Install it from https://www.msys2.org and run this again."
                exit 1
        }
        $fresh = $true
}
$env:MSYSTEM = "CLANG64"
$env:PATH = "$msys\clang64\bin;$msys\usr\bin;$env:PATH"
$missing = @("clang++", "ld.lld", "premake5", "make") | Where-Object { -not (Get-Command $_ -ErrorAction SilentlyContinue) }
if ($missing) {
        Write-Host "Installing clang, lld, premake and make into MSYS2."
        & "$msys\usr\bin\pacman.exe" $(if ($fresh) { "-Sy" } else { "-S" }) --needed --noconfirm mingw-w64-clang-x86_64-clang mingw-w64-clang-x86_64-lld mingw-w64-clang-x86_64-premake make
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
premake5 gmake
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
make -C build config=Release
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$PSScriptRoot\tools\natives.ps1"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host "Built build\winmm.dll"
exit 0
