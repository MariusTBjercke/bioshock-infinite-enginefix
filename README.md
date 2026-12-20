# BioShock Infinite Engine Fix

Runtime fixes for **BioShock Infinite: Legacy Edition** on PC: a small plugin that corrects engine
problems in memory while the game runs. The game's files are never modified, and your
saves only if you turn on quick save.

**Status: in development, no release yet.**

## What it fixes

| | What you notice | Status | Switch |
|---|---|---|---|
| **Running out of memory** | "Ran out of virtual memory", a crash or a hang, mostly on a level load at high resolution or with texture mods. The game reserves 5 MB for every thread, and the graphics driver starts over a hundred. The fix freed about 700 MB of the 4 GB a 32-bit game can use. | a save that crashed now loads; 16 minutes of play | `[fixes] thread_stacks` |
| **Crash on a load with a texture pack** | The game allocates memory for every texture it wants at once, 1.5 GB with an HD pack. It now takes them in smaller batches. | five loads in a row of a save that crashed | `[fixes] texture_load_mb` |
| **Less free memory the longer you play** | NVIDIA's driver can lose a little memory for every frame, over 100 MB an hour. The part that does it is kept out of the game. | tested with driver 621.40, short session | `[fixes] driver_leak` |
| **HD loading screens are drawn too large** | With a texture pack, the loading picture covers its frame and the hint. It now keeps its size. The mod loader must keep the original size too, see the fix page. | confirmed in game | `[fixes] ui_image_size` |
| **Voxophones have no subtitles** | Dialogue has text, recordings only in the menu. The text now shows while the recording plays, when subtitles are on. | confirmed in play | `[subtitles] voxophones` |
| **Windows on distant buildings flicker** (off by default) | Two surfaces close together get the same depth far away. The camera can start to draw further out, which keeps them apart. | stops on the one building tested | `[fixes] distant_flicker` |
| **No quick save** (extra, off by default) | F10 saves where you stand, F11 held for half a second loads. Meant for quiet moments: a save in a fight or a scripted scene can come back wrong. | tested in one quiet place | `[quicksave] enabled` |

Details: [docs/fixes/](docs/fixes/).

## Requirements

- BioShock Infinite: Legacy Edition. Tested on Steam build 26635214.
- An ASI loader (32-bit) in `Binaries\Win32`, for example the one in BioShock Infinite Mod Loader,
  or Ultimate ASI Loader.

## Install

Put `bioshock_infinite_enginefix.asi` and `bioshock_infinite_enginefix.ini` in
`Binaries\Win32\scripts`. The log next to them says what was applied. Delete both to uninstall.

## Building from source

Needs Visual Studio with the x86 C++ tools. Run `build.bat`, or `build.bat test` to run the
stand-in test as well.

## License

MIT, see [LICENSE](LICENSE).
