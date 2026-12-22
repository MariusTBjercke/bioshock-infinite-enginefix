# Builds the two downloads in dist\, both laid out to extract straight into the game folder:
#   BioshockInfiniteEngineFix-<version>.zip   the fixes
#   BioshockInfiniteDLSS-<version>.zip        the optional DLSS plugin, without NVIDIA's DLL
# -NoBuild packs what is built already. The DLSS helper needs dlaa\fetch-sdk.ps1 once.
param([switch]$NoBuild)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$version = (Select-String -Path (Join-Path $root "CHANGELOG.md") -Pattern '^## (\d+\.\d+\.\d+)' |
    Select-Object -First 1).Matches[0].Groups[1].Value
if ((Get-Content (Join-Path $root "src\version.h") -Raw) -notmatch "#define ENGINEFIX_VERSION\s+`"$([regex]::Escape($version))`"") {
    throw "ENGINEFIX_VERSION in src\version.h does not match $version from CHANGELOG.md"
}
if (-not $NoBuild) {
    & cmd /c "`"$root\build.bat`""
    if ($LASTEXITCODE -ne 0) { throw "build.bat failed" }
    foreach ($script in "build.ps1", "build-game.ps1") {
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root "dlaa\$script")
        if ($LASTEXITCODE -ne 0) { throw "$script failed" }
    }
}

$scripts = "Binaries/Win32/scripts"
# Path in the zip -> file in the repo
$zips = [ordered]@{
    "BioshockInfiniteEngineFix" = [ordered]@{
        "README_BioshockInfiniteEngineFix.txt"     = "docs\README.txt"
        "LICENSE_BioshockInfiniteEngineFix.txt"    = "LICENSE"
        "$scripts/bioshock_infinite_enginefix.asi" = "build\bioshock_infinite_enginefix.asi"
        "$scripts/bioshock_infinite_enginefix.ini" = "dist-files\bioshock_infinite_enginefix.ini"
    }
    "BioshockInfiniteDLSS" = [ordered]@{
        "README_BioshockInfiniteDLSS.txt"      = "dlaa\dist-files\README.txt"
        "LICENSE_BioshockInfiniteDLSS.txt"     = "LICENSE"
        "THIRD-PARTY_BioshockInfiniteDLSS.txt" = "dlaa\dist-files\THIRD-PARTY.txt"
        "$scripts/bioshock_infinite_dlaa.asi"  = "dlaa\build\game\bioshock_infinite_dlaa.asi"
        "$scripts/bioshock_infinite_dlaa.ini"  = "dlaa\game\bioshock_infinite_dlaa.ini"
        "$scripts/dlaa/dsf-dlss5-helper.exe"   = "dlaa\build\x64\dsf-dlss5-helper.exe"
        "$scripts/dlaa/install-dlss.cmd"       = "dlaa\dist-files\install-dlss.cmd"
        "$scripts/dlaa/install-dlss.ps1"       = "dlaa\dist-files\install-dlss.ps1"
    }
}

$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force -Path $dist | Out-Null
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
foreach ($name in $zips.Keys) {
    $path = Join-Path $dist "$name-$version.zip"
    if (Test-Path $path) { Remove-Item $path }
    $zip = [System.IO.Compression.ZipFile]::Open($path, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($entry in $zips[$name].GetEnumerator()) {
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $root $entry.Value), $entry.Key)
        }
    }
    finally { $zip.Dispose() }
    Write-Output "Built $path ($((Get-Item $path).Length) bytes, SHA-256 $((Get-FileHash $path -Algorithm SHA256).Hash))"
}
