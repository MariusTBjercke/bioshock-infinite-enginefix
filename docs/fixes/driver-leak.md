# Keep nvppe.dll out of the game

`[fixes] driver_leak`, on by default. Source: `src/driver_leak.c`. Works on every game build; only for NVIDIA cards.

## Symptom

Free address space falls all through a session, over 100 MB an hour, until a level load no longer fits.

## Cause

A leak in NVIDIA's 32-bit driver, seen with 621.40 (32.0.16.2140). For every frame it shows, the Direct3D 11
driver makes a command list object in `nvppe.dll` (144 bytes plus two lists of 128 and a 32 byte holder)
and never destroys it. The dump of 2026-12-20 had 710,355 of them after 2 h 48 min, 314 MB, 70 a second with a
frame limit of 71. Object and holder only point at each other.

It does not need the game. A 60 line Direct3D 11 program that clears and presents a window leaks one object per
frame when its file is called `BioShockInfinite.exe`, and none under another name. So something in the game's driver
profile starts it. The profile on the test machine had a frame limit of 71, vertical sync, low latency mode and
the predefined Ansel setting. Which of them it is has not been tested.

## Change

`NtOpenFile` in ntdll is hooked as in [thread-stacks.md](thread-stacks.md). A path that ends in `\nvppe.dll`
gets "not found". The driver goes on without the file.

What the driver uses it for is not documented. The file mentions DLSS, video and denoising features, which a 32-bit
game of 2013 does not have. If a driver setting stops working in this game, try `driver_leak=0`.

## Verified

2026-12-20. Test program: 390 frames, 390 objects without the plugin; with it the file is not loaded, and the frame
limit of the driver still holds. In game: menu and play look the same, and free memory stayed at 2048 to 2059 MB over the
minutes measured.
Not tried: other drivers, other cards, a long session.
