param(
  # Also build and run the stand-in test, on Windows' software renderer.
  [switch]$Test,
  # Run the test on the graphics card instead. Not while a game is running.
  [switch]$Hardware
)

# Builds the 32-bit game plugin dlaa\build\game\bioshock_infinite_dlaa.asi. Needs only Visual
# Studio's C++ tools and the Windows SDK, not the DLSS SDK.

$ErrorActionPreference = "Stop"

$root = $PSScriptRoot
$source = Join-Path $root "game"
$out = Join-Path $root "build\game"
$objects = Join-Path $out "obj"
New-Item -ItemType Directory -Force -Path $objects | Out-Null

$installer = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer"
$vswhere = Join-Path $installer "vswhere.exe"
if (-not (Test-Path -LiteralPath $vswhere)) { throw "vswhere.exe is missing; install the Visual Studio C++ build tools." }
$studio = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $studio) { throw "Could not find a Visual Studio installation with the C++ tools." }
$vcvarsall = Join-Path $studio "VC\Auxiliary\Build\vcvarsall.bat"
if (($env:PATH -split ";") -notcontains $installer) { $env:PATH = "$env:PATH;$installer" }

function Invoke-Cl([string]$name, [string[]]$files, [string[]]$compile, [string]$link) {
  $rsp = Join-Path $objects "$name.rsp"
  # C4201: the Windows headers for C have unions without a name.
  $all = @("/nologo", "/O2", "/W4", "/WX", "/wd4201", "/MT", "/DCOBJMACROS", "/I`"$source`"", "/Fo`"$objects\\`"") + $compile + ($files | ForEach-Object { "`"$_`"" })
  Set-Content -LiteralPath $rsp -Value ($all -join "`r`n") -Encoding ascii
  cmd /d /c "call `"$vcvarsall`" x86 >nul && cl @`"$rsp`" /link /MACHINE:X86 $link"
  if ($LASTEXITCODE -ne 0) { throw "Building $name failed with exit code $LASTEXITCODE" }
}

$asi = Join-Path $out "bioshock_infinite_dlaa.asi"
$files = Get-ChildItem -LiteralPath $source -Filter *.c | ForEach-Object { $_.FullName }
Invoke-Cl "bioshock_infinite_dlaa" $files @("/LD") "d3d11.lib dxguid.lib user32.lib /OUT:`"$asi`" /IMPLIB:`"$objects\dlaa.lib`""
Copy-Item -LiteralPath (Join-Path $source "bioshock_infinite_dlaa.ini") -Destination $out -Force
Write-Host "Built $asi"
if (-not $Test) { exit 0 }

# The plugin only works in a process with the game's name, so the stand-in has it too.
$testDir = Join-Path $root "build\game-test"
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$exe = Join-Path $testDir "BioShockInfinite.exe"
Invoke-Cl "game_standin" @((Join-Path $root "tests\game_standin.c")) @() "/LARGEADDRESSAWARE d3d11.lib dxgi.lib dxguid.lib d3dcompiler.lib user32.lib /OUT:`"$exe`""
Copy-Item -LiteralPath $asi -Destination $testDir -Force
# The round trip is tested with the real helper, which copies without any NVIDIA file.
$helper = Join-Path $root "build\x64\dsf-dlss5-helper.exe"
if (-not (Test-Path -LiteralPath $helper)) { throw "The helper is missing; run dlaa\build.ps1 first." }
New-Item -ItemType Directory -Force -Path (Join-Path $testDir "dlaa") | Out-Null
Copy-Item -LiteralPath $helper -Destination (Join-Path $testDir "dlaa") -Force
if ($Hardware) { & $exe hardware } else { & $exe }
if ($LASTEXITCODE -ne 0) { throw "The stand-in test failed." }
