param(
  # Also build and run the stand-in test, on Windows' software renderer.
  [switch]$Test,
  # Run the test on the graphics card instead. Not while a game is running.
  [switch]$Hardware,
  # Run DLAA itself in the stand-in, on an RTX card. Needs dlaa\external\ngx\nvngx_dlss.dll.
  [switch]$Dlaa,
  # Only compare the game's materials from dlaa\tools\game_shaders.py, in software (tests\material_compare.c).
  [string]$Materials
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
  $all = @("/nologo", "/O2", "/W4", "/WX", "/wd4201", "/MT", "/DCOBJMACROS", "/I`"$source`"", "/I`"$objects`"", "/Fo`"$objects\\`"") + $compile + ($files | ForEach-Object { "`"$_`"" })
  Set-Content -LiteralPath $rsp -Value ($all -join "`r`n") -Encoding ascii
  cmd /d /c "call `"$vcvarsall`" x86 >nul && cl @`"$rsp`" /link /MACHINE:X86 $link"
  if ($LASTEXITCODE -ne 0) { throw "Building $name failed with exit code $LASTEXITCODE" }
}

if ($Materials) {
  $compare = Join-Path $out "material_compare.exe"
  Invoke-Cl "material_compare" @((Join-Path $root "tests\material_compare.c"), (Join-Path $source "corner_shader.c")) @() "d3d11.lib dxguid.lib d3dcompiler.lib /OUT:`"$compare`""
  & $compare $Materials
  exit $LASTEXITCODE
}

# The shaders become headers, so the game needs no compiler.
foreach ($shader in @(@("motion", "corner", "vs_5_0"), @("motion", "motion", "ps_5_0"), @("motion", "picture", "ps_5_0"),
                      @("characters", "body", "vs_5_0"), @("characters", "motion", "ps_5_0"), @("characters", "picture", "ps_5_0"),
                      @("things", "depth", "ps_5_0"), @("things", "motion", "ps_5_0"), @("things", "picture", "ps_5_0"),
                      @("small_scene", "blend", "ps_5_0"), @("small_scene", "closest", "ps_5_0"), @("small_scene", "sharpen", "ps_5_0"), @("small_scene", "distort", "ps_5_0"), @("small_scene", "rays", "vs_5_0"),
                      @("tear_static", "corner", "vs_5_0"), @("tear_static", "same", "ps_5_0"), @("tear_static", "larger", "ps_5_0"), @("tear_static", "black", "ps_5_0"),
                      @("shaft_dust", "corner", "vs_5_0"), @("shaft_dust", "dust", "ps_5_0"),
                      @("screen_text", "corner", "vs_5_0"), @("screen_text", "text", "ps_5_0"))) {
  $name = "$($shader[0])_$($shader[1])"
  cmd /d /c "call `"$vcvarsall`" x86 >nul && fxc /nologo /WX /O3 /T $($shader[2]) /E $($shader[1]) /Vn k_$name /Fh `"$objects\$name.h`" `"$source\$($shader[0]).hlsl`" >nul"
  if ($LASTEXITCODE -ne 0) { throw "Compiling $name failed with exit code $LASTEXITCODE" }
}

$asi = Join-Path $out "bioshock_infinite_dlaa.asi"
$files = Get-ChildItem -LiteralPath $source -Filter *.c | ForEach-Object { $_.FullName }
$version = Join-Path $objects "version.res"
cmd /d /c "call `"$vcvarsall`" x86 >nul && rc /nologo /fo `"$version`" `"$source\version.rc`""
if ($LASTEXITCODE -ne 0) { throw "Compiling version.rc failed with exit code $LASTEXITCODE" }
Invoke-Cl "bioshock_infinite_dlaa" $files @("/LD") "`"$version`" d3d11.lib dxguid.lib user32.lib gdi32.lib /OUT:`"$asi`" /IMPLIB:`"$objects\dlaa.lib`""
Copy-Item -LiteralPath (Join-Path $source "bioshock_infinite_dlaa.ini") -Destination $out -Force
Write-Host "Built $asi"
if (-not ($Test -or $Dlaa)) { exit 0 }

# The plugin only works in a process with the game's name, so the stand-in has it too.
$testDir = Join-Path $root "build\game-test"
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$exe = Join-Path $testDir "BioShockInfinite.exe"
cmd /d /c "call `"$vcvarsall`" x86 >nul && cl /nologo /c /O2 /W3 /MT /EHsc /std:c++17 /DNOMINMAX `"/Fo$objects\\`" `"$root\tests\synthetic_scene.cpp`" `"$root\tests\synthetic_c.cpp`""
if ($LASTEXITCODE -ne 0) { throw "Building the synthetic scene failed with exit code $LASTEXITCODE" }
Invoke-Cl "game_standin" @((Join-Path $root "tests\game_standin.c")) @() "`"$objects\synthetic_scene.obj`" `"$objects\synthetic_c.obj`" /LARGEADDRESSAWARE d3d11.lib dxgi.lib dxguid.lib d3dcompiler.lib user32.lib /OUT:`"$exe`""
Copy-Item -LiteralPath $asi -Destination $testDir -Force
# The round trip is tested with the real helper, which copies without any NVIDIA file.
$helper = Join-Path $root "build\x64\dsf-dlss5-helper.exe"
if (-not (Test-Path -LiteralPath $helper)) { throw "The helper is missing; run dlaa\build.ps1 first." }
New-Item -ItemType Directory -Force -Path (Join-Path $testDir "dlaa") | Out-Null
Copy-Item -LiteralPath $helper -Destination (Join-Path $testDir "dlaa") -Force
if ($Dlaa) {
  Copy-Item -LiteralPath (Join-Path $root "external\ngx\nvngx_dlss.dll") -Destination (Join-Path $testDir "dlaa") -Force
  & $exe real hardware
} elseif ($Hardware) { & $exe hardware } else { & $exe }
if ($LASTEXITCODE -ne 0) { throw "The stand-in test failed." }
