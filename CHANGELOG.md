# Changelog

## 0.1.4 (2026-12-29)

**DLSS**

- All modes, DLAA too: the dust that floats in light shafts stays as sharp and clear as with DLSS off. DLSS washed out more than half
  of it. `dust=0` turns it off.
- All modes, DLAA too: the TV static of tears that are not open yet, of what is seen in them and of the beam stays as well. The
  unstable tears still lose some of it. `tears=0` turns it off.

**Engine Fix**

- The picture of what Elizabeth offers (a coin, ammo, health) should no longer stay on screen when the use key is pressed just as
  it appears. `prompt_icon=0` turns it off. Runs well in the game; the rare fault itself could not be provoked.

## 0.1.3 (2026-12-23)

**DLSS**

- All modes, DLAA too: the TV static on the things that Elizabeth's tears bring stays as the game draws it. DLSS smoothed it away.
- Quality, Balanced and Performance: the game's own ambient occlusion no longer reaches too far and gets too dark, at any setting.
- Quality, Balanced and Performance, with the mod Infinite Advanced Configurator 0.1.38: a compatibility patch gives its
  VBAO the right width too. It works in memory only, does nothing without the mod or with another version, and
  `advanced_configurator=0` under `[compatibility]` turns it off.

**Engine Fix**

- `distant_flicker` above 1: weapons are no longer cut open while aiming. The game's own limit is used until the weapon is down again.

## 0.1.2 (2026-12-23)

**DLSS**

- Quality, Balanced and Performance: distortion (the lens of the sniper rifle, heat haze, glass) is no longer stronger than at
  full size, and patterns and reflections that are placed by the screen have the right size. DLAA was right already.
- Quality, Balanced and Performance: light shafts are no longer missing.
- Quality, Balanced and Performance: shadows of characters and things are as sharp, and reach as far, as at full size.
- Quality, Balanced and Performance: people far away move and talk as smoothly as at full size.
- Quality, Balanced and Performance: the game's own ambient occlusion (Very High and Ultra) is no longer too dark on one side of
  the picture and too light on the other.
- Aiming with the sniper rifle no longer gives a few raw frames, and large things that turn no longer smear.
- A few short hiccups in a long session no longer switch it off for good. If it gives up, a text on screen says why.
- The menu no longer reacts to an arrow key that was pressed before it was opened.

**Engine Fix**

- Quick save: when a save or load is refused, a short text on screen says so. Before, there was only a sound.
- `distant_flicker` above 1: the limit is left alone while the game sets its own, as it does with the sniper
  rifle, whose sight went missing.

## 0.1.1 (2026-12-22)

**DLSS**

- Quality, Balanced and Performance: metal and other shiny surfaces no longer get brighter and sharper reflections than
  at full size. DLAA was right already.

**Engine Fix:** the same as in 0.1.0, only the version number is new.

## 0.1.0 (2026-12-22)

First release. Tested on Steam build 26635214 (`Version.ini`: `Changelist=29795`).

**Engine Fix**

- Smaller stacks for threads that would get the game's 5 MB default (`[fixes] thread_stacks`).
- The game reads at most 256 MB of textures at once during a load (`[fixes] texture_load_mb`).
- NVIDIA's `nvppe.dll`, which leaks memory every frame, is kept out (`[fixes] driver_leak`).
- Loading and objective pictures from a texture pack keep their size (`[fixes] ui_image_size`).
- Less flicker on distant buildings, off by default (`[fixes] distant_flicker`).
- Subtitles for Voxophones while they play (`[subtitles] voxophones`).
- Quick save and quick load keys, off by default (`[quicksave]`). The quick save is kept: autosaves
  do not replace it. The text on screen says that it is a quick save.
- Address space log, with the owners of large blocks at level 2 (`[diagnostics] memory_log`).
- Crash capture: log lines and a minidump on an unhandled exception (`[diagnostics] crash_dump`).

**DLSS** (optional, a download of its own, off until it is switched on)

- NVIDIA DLAA, and DLSS Quality, Balanced and Performance, through a 64-bit helper program.
- A small menu (`+` on the number pad): mode, sharpness, small lamps, DLSS model, frame rate.
- People, animals, the weapon, the arms and rigid things that move (floating buildings and their signs, doors, gondolas)
  have motion vectors of their own. Leaves and water do not yet.
- `install-dlss.cmd` downloads NVIDIA's `nvngx_dlss.dll`; it is not included.
