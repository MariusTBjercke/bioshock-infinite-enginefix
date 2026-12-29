# BioShock Infinite Engine Fix

Runtime fixes for **BioShock Infinite: Legacy Edition** on PC: a small plugin that corrects engine
problems in memory while the game runs. The game's files are never modified, and your
saves only if you turn on quick save.

**Status: 0.1.4 is the newest release.** Two downloads on
[Releases](https://github.com/MariusTBjercke/bioshock-infinite-enginefix/releases): the **Engine Fix**, and
**DLSS**, an optional plugin of its own that is off until you switch it on. Each works without the other.

## What it fixes

| | What you notice | Status | Switch |
|---|---|---|---|
| **Running out of memory** | "Ran out of virtual memory", a crash or a hang, mostly on a level load at high resolution or with texture mods. The game reserves 5 MB for every thread, and the graphics driver starts over a hundred. The fix freed about 700 MB of the 4 GB a 32-bit game can use. | a save that crashed now loads; 16 minutes of play | `[fixes] thread_stacks` |
| **Crash on a load with a texture pack** | The game allocates memory for every texture it wants at once, 1.5 GB with an HD pack. It now takes them in smaller batches. | five loads in a row of a save that crashed | `[fixes] texture_load_mb` |
| **Less free memory the longer you play** | NVIDIA's driver can lose a little memory for every frame, over 100 MB an hour. The part that does it is kept out of the game. | tested with driver 621.40, short session | `[fixes] driver_leak` |
| **HD loading screens are drawn too large** | With a texture pack, the loading picture covers its frame and the hint. It now keeps its size. The mod loader must keep the original size too, see the fix page. | confirmed in game | `[fixes] ui_image_size` |
| **Elizabeth's coin stays on screen** | Press the use key just as she offers money, ammo or health, and the picture can stay after you got it. The game now hides it at a moment when that works. | runs well in the game; the rare fault itself was not provoked | `[fixes] prompt_icon` |
| **Voxophones have no subtitles** | Dialogue has text, recordings only in the menu. The text now shows while the recording plays, when subtitles are on. | confirmed in play | `[subtitles] voxophones` |
| **Windows on distant buildings flicker** (off by default) | Two surfaces close together get the same depth far away. The camera can start to draw further out, which keeps them apart. | stops on the one building tested | `[fixes] distant_flicker` |
| **No quick save** (extra, off by default) | F10 saves where you stand, F11 held for half a second loads. Meant for quiet moments: a save in a fight or a scripted scene can come back wrong. | tested in one quiet place | `[quicksave] enabled` |

Details: [docs/fixes/](docs/fixes/).

## DLSS and DLAA (optional)

`BioshockInfiniteDLSS` adds NVIDIA DLSS to a game that never had it: DLAA at full resolution, or Quality, Balanced and
Performance, with a sharp HUD. The game is 32-bit and DLSS is 64-bit only, so a small helper program runs DLSS
and shares the picture with the game on the graphics card.

- Press **+** on the number pad for the menu: mode, sharpness, small lamps, DLSS model, frame rate. **\*** switches DLSS on and off.
- Needs a GeForce RTX card. Tested on one PC only (RTX 5070 Ti, driver 621.40, 3840x2160).
- NVIDIA's `nvngx_dlss.dll` is not included. `install-dlss.cmd` in the `dlaa` folder asks first, then downloads it from
  NVIDIA's GitHub page and checks it.
- Turn off other anti-aliasing (the game's own, SMAA). Works with Infinite Advanced Configurator and without it.
  For version 0.1.38 of that mod there is a small compatibility patch, in memory only, for its ambient occlusion (VBAO).
- Leaves and water may smear a little when they move.

How it works, and all the settings: [dlaa/README.md](dlaa/README.md).

## Requirements

- BioShock Infinite: Legacy Edition. Tested on Steam build 26635214.
- An ASI loader (32-bit) in `Binaries\Win32`, for example the one in BioShock Infinite Mod Loader,
  or Ultimate ASI Loader.

## Install

Extract the zip into the game folder (the one that holds `Binaries`). The files end up in
`Binaries\Win32\scripts`, and the log next to them says what was applied. Delete them to uninstall. For DLSS, also run
`Binaries\Win32\scripts\dlaa\install-dlss.cmd`.

## Building from source

Needs Visual Studio with the x86 C++ tools. Run `build.bat`, or `build.bat test` to run the
stand-in test as well. DLSS: [dlaa/README.md](dlaa/README.md). `tools\package-release.ps1` makes the zips.

## License

MIT, see [LICENSE](LICENSE), except NVIDIA's parts of the DLSS download.

The DLSS plugin uses NVIDIA DLSS, (c) NVIDIA Corporation, under the
[NVIDIA RTX SDKs License](https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt). NVIDIA, NVIDIA DLSS and GeForce RTX are
trademarks of NVIDIA Corporation, which has not made or endorsed this mod. The helper is based on
[dsf-enhanced](https://github.com/xob0t/dsf-enhanced) by xob0t (MIT). See
[THIRD-PARTY.txt](dlaa/dist-files/THIRD-PARTY.txt).
