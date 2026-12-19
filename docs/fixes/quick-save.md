# Quick save

`[quicksave] enabled`, default 0; `save_key` (F10) and `load_key` (F11, held for half a second).
Code: `src/quicksave.c`.

## Why

The game saves only where a level script asks for it. For testing fixes, and for leaving at any
moment, a save on demand is useful. The console commands `SaveCheckpoint` and `LoadCheckpoint` are
still listed in `XInput.ini`, but the exe no longer has them.

## What it does

The engine's `Tick` (vtable slot RVA `0xFBC05C`, function `0x865D60`) is redirected. The engine
handles a waiting save or load first thing in that function, so the keys are read just before it.

- **Save:** calls the function the level scripts call (`0x865A90`), with the name of the newest
  checkpoint, because the game finds the chapter by that name on a load. No chapter entry (`.bkm`)
  is asked for.
- **Load:** calls the player controller's "load the newest checkpoint" (`0xA5CC40`).

A save is refused, with a Windows sound and a log line, when:

- the game is saving, loading or still writing
- there is no player, or it is not the kind of game level scripts save in (the main menu)
- one of the three flags is set that also make the level scripts' checkpoint action wait
- there is no checkpoint yet in this game
- the current saves could not be copied first

## Backups

The game keeps two `.sav` files and replaces the one with the same name first, so a quick save
replaces the normal checkpoint of that name. Before each save, every `.sav` in Steam's
`userdata\<id>\8870\remote\SaveData` is copied to `quicksave_backup` next to the plugin. The newest
20 copies are kept.

## Risks

Level scripts save at quiet points. A save in a fight, a scripted scene, a lift or on a Sky-Line may
bring enemies, doors or events back wrong. Use the normal checkpoints as the safety net.

## Keys

F1 to F8 are used by Infinite Advanced Configurator, F9 is the game's own screenshot key and F12 is
Steam's. The game binds F10 and F11 to developer commands.

## Verification

2026-12-19, in the first church, build 26635214:

- Refused at the main menu.
- Walked on, saved (62 ms), walked back, loaded: back at the place of the quick save.
- Quit and started the game again, Continue: same place.
- Saved from the pause menu, loaded: the game runs on normally.
- Both earlier `.sav` files were in `quicksave_backup`; the `.bkm` files were not touched.

Not tested: during or after a fight, scripted scenes, lifts, Sky-Lines, the next normal checkpoint
after a quick save, the DLCs, putting a backup back.
