BIOSHOCK INFINITE ENGINE FIX
Fixes for BioShock Infinite: Legacy Edition
https://github.com/MariusTBjercke/bioshock-infinite-enginefix
=========================================================================

A small plugin that corrects engine problems in memory while the game runs. The game's
files are never modified, and your saves only if you turn on quick save.

What it fixes:
- Running out of memory: smaller thread stacks (about 700 MB freed on the test PC),
  textures read in smaller batches, and a leak in NVIDIA's driver kept out.
- Loading and objective pictures from a texture pack keep their size.
- The picture of what Elizabeth offers no longer stays on screen after a quick press of
  the use key.
- Voxophones have subtitles while they play, when subtitles are on.
- Optional, off by default: less flicker on distant buildings, and quick save (F10)
  and quick load (hold F11).

Requirements:
- BioShock Infinite: Legacy Edition on Steam (Binaries\Win32, Version.ini:
  Changelist=29795). On another build only the fixes that need no game address run.
- A 32-bit ASI loader in Binaries\Win32, for example the one in BioShock Infinite Mod
  Loader, or Ultimate ASI Loader.

Install: extract the zip into the game folder (the one with the Binaries folder).
bioshock_infinite_enginefix.asi and .ini end up in Binaries\Win32\scripts. After
starting the game, the log next to them says what was applied.

Settings: bioshock_infinite_enginefix.ini explains each one.

Uninstall: delete bioshock_infinite_enginefix.asi, .ini and .log from
Binaries\Win32\scripts, and the quicksave folders if you used quick save.

License: MIT (LICENSE_BioshockInfiniteEngineFix.txt).
