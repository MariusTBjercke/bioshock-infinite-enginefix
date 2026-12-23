BIOSHOCK INFINITE DLSS
NVIDIA DLSS and DLAA for BioShock Infinite: Legacy Edition
https://github.com/MariusTBjercke/bioshock-infinite-enginefix
=========================================================================

Smoother edges with DLAA (full resolution), or less work for the graphics card with
DLSS Quality, Balanced or Performance. It is off until you switch it on. The game's
files are never modified. It does not need the Engine Fix, and works next to it.

Requirements:
- BioShock Infinite: Legacy Edition on Steam (Binaries\Win32, Version.ini:
  Changelist=29795). On any other build nothing is hooked.
- A GeForce RTX card and a recent driver. Tested on one PC: RTX 5070 Ti,
  driver 621.40, Windows 11, 3840x2160.
- A 32-bit ASI loader in Binaries\Win32, for example the one in BioShock Infinite Mod
  Loader, or Ultimate ASI Loader.

Install:
1. Extract the zip into the game folder (the one with the Binaries folder).
2. Run Binaries\Win32\scripts\dlaa\install-dlss.cmd. It asks first, then downloads
   nvngx_dlss.dll (56 MB) from NVIDIA's GitHub page and checks it.
3. In the game, turn off other anti-aliasing: the game's own, and SMAA in Advanced
   Configurator. Leave ScreenPercentage at 100.
4. Press + on the number pad, and switch DLAA on with the right arrow key.

The menu (+): arrow keys, or 8 2 4 6 on the number pad. Everything is saved.
- Mode: Performance, Balanced, Quality or DLAA, from fastest to best.
- Sharpness: off, or 10% to 100%.
- Small lamps: DLSS dims small, bright lamps. Lower numbers keep more light.
- DLSS model: Auto takes the one NVIDIA recommends. L and M cost more than K.
Other keys: * switches DLSS on and off, - switches the lamp setting. All keys can be
changed in bioshock_infinite_dlaa.ini. No number pad: set menu_key=0x24 there for the
Home key.

Known limits:
- Leaves and water may smear a little when they move.
- The TV static of Elizabeth's tears looks smoother than it should.
- With bloom turned off completely, DLSS may not start.
- If something looks wrong, press * to compare, and look at
  bioshock_infinite_dlaa.log.

Infinite Advanced Configurator: not needed, but works together with this. When version 0.1.38
of it is installed, its ambient occlusion (VBAO) is adapted to Quality, Balanced and
Performance while the game runs. Its files are not changed. advanced_configurator=0 in
bioshock_infinite_dlaa.ini turns this off.

Uninstall: delete bioshock_infinite_dlaa.asi, .ini and .log and the dlaa folder from
Binaries\Win32\scripts.

License: MIT (LICENSE_BioshockInfiniteDLSS.txt), except NVIDIA's parts. This software
uses NVIDIA DLSS, (c) NVIDIA Corporation. See THIRD-PARTY_BioshockInfiniteDLSS.txt.
