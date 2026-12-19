# Pictures from a texture pack keep their size

`[fixes] ui_image_size`, on by default. Source: `src/ui_images.c`. Steam build 26635214.

## Symptom

With BSI Base HD and BSIModLoader 1.2 the loading picture is twice as large as it should be. It
covers the frame and the hint text. The picture on the Objectives page has the same fault.

## Cause

A menu loads such a picture by name (`img://`). RVA `0x607C30` makes a picture object from the
texture and gives it `SizeX` (+0x50) and `SizeY` (+0x54), the pixels in the file. The menu draws the
picture at that size. The texture also has `OriginalSizeX` (+0x58) and `OriginalSizeY` (+0x5C). In
the game's own 18 loading packages all four fields say 608x400. The pack brings 1216x800.

## Change

At RVA `0x607C5D`, checked before writing:

| | Bytes |
|---|---|
| Before | `6A 00 FF 76 54 FF 76 50 6A 00` |
| After | `6A 00 FF 76 5C FF 76 58 6A 00` |

Without a texture pack the two sizes are the same in the loading packages, so nothing changes there.

## The mod loader must keep the original size

BSIModLoader 1.2 writes the new size to `OriginalSizeX` and `OriginalSizeY` as well, although the
pack's `GameProfile.xml` says `updateUITextureSizeProperties="false"`. This fix then has nothing to
read. The test below used a copy of the loader (498,688 bytes) without those two writes: file offsets
`0x189DB` and `0x189F6`, `89 0C 30` replaced with `90 90 90`. The patched loader alone did not help.

## Not this fault: wrong pieces in the Objectives menu

The menu frames come from picture sheets. The menu file says where each piece is on the sheet. BSI
Base HD has sheets with another arrangement than this build: `BackButtonScreen_Dec12_Data_I1` is
2048x2048 for a 1016x992 original, and `OptionsMenu_Nov22_Data_I85` is 168x936 for 808x56. No change
in the exe can repair that. The pieces are in the pack, under other names or in other places.

The test install has a mod folder, `A HD Menu Layout Fix`, with 22 sheets put together again: each
piece from the game's sheet was found in the pack's sheets and placed where the menu file expects it.
Pieces without a match keep the game's own picture, scaled up. The folder is made from the pack's
pictures, so it is not part of this repo.

## Verified

2026-12-19, in game at 3840x2160 with all mods on: the Welcome Center loading screen and the picture on
the Objectives page have the right size. With the rebuilt sheets the Objectives and Voxophones pages, the
pause menu and the options pages look right. Not tried: the other 17 loading screens, the DLCs.
