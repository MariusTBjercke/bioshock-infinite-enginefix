# Limit how much texture data is read at once

`[fixes] texture_load_mb`, default 256, 0 turns it off. Source: `src/texture_queue.c`. Steam build 26635214.

## Symptom

"Ran out of virtual memory" or a hang a few seconds into loading a save, mostly with a texture pack and
after a long session.

## Cause

After a load every texture is at its smallest size and the texture streamer asks for the rest. For each one
the rendering thread allocates the memory (RVA `0x64CD30`) and then queues the disk read. The memory is
freed only after the data has arrived and gone to the graphics card. In the dump of 2026-12-20:

- 723 textures under way at once, 1579 MB. 694 read buffers, 1394 MB, existed already, all still empty.
- 1117 MB of them were reads from BSI Base HD, about 270 MB from the game's own files.

The streamer has a limit for this (object +0x1994, 10 MB), but it adds up the size each texture has now, not the
size it will get, so it has no effect after a load.

## Change

RVA `0x3A2F10` starts one size change. It has a way out for "not now": it notes the wanted size, keeps the
texture's mark and returns 0, and the streamer tries again in a later round, most important first. The
three calls to it (`0x3A3E6D`, `0x3A3F47`, `0x3A40BC`, each `E8` with that target, checked first) go to a hook
that takes this way out while the growth under way would pass the limit. One texture may always start. With less than
1024 MB free the limit is 64 MB.

The hook never waits: the rendering thread itself frees the buffers, so waiting there would hang the game.

| | Offset |
|---|---|
| Streamer | +0x0C round, +0x18FC list, +0x1900 count |
| List entry, 0x78 bytes | +0x10 texture, +0x14 bytes by number of mips, +0x6D mips now, +0x6E asked for, +0x6F wanted, +0x76 flags (4: under way) |

The log has a line after each burst: `fix: texture queue: 5536 starts waited, at most 256 MB at once`. A start
that waits is counted in every round.

## Verified

2026-12-20, the save that crashed: one load from the menu and four more in a row, lowest free 1745 MB
(172 MB and then the crash before). The pictures were sharp and the loading screen ended normally.
See `docs/validation/memory-2026-12-20.md`.
