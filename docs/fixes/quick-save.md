# Quick save

`[quicksave] enabled`, default 0; `save_key` (F10) and `load_key` (F11, held for half a second);
`keep`, default 1. Code: `src/quicksave.c`, and `src/kept_save.c` for the files.

## Why

The game saves only where a level script asks for it. For testing fixes, and for leaving at any
moment, a save on demand is useful. The console commands `SaveCheckpoint` and `LoadCheckpoint` are
still listed in `XInput.ini`, but the exe no longer has them.

## What it does

The engine's `Tick` (vtable slot RVA `0xFBC05C`, function `0x865D60`) is redirected. The engine
handles a waiting save or load first thing in that function, so the keys are read just before it.

- **Save:** calls the function the level scripts call (`0x865A90`), with the name of the checkpoint
  last saved or loaded (engine `+0x4F0`), because the game finds the chapter by that name on a load.
  No chapter entry (`.bkm`) is asked for. The finished file is then copied: see below.
- **Load:** loads the kept quick save, also when there are newer autosaves and after a restart of
  the game. When none was ever kept for this slot, it calls the player controller's "load the
  newest checkpoint" (`0xA5CC40`), and the log says so.

A save is refused, with a Windows sound, a text on screen and a log line, when:

- the game is saving, loading or still writing
- there is no player, or it is not the kind of game level scripts save in (the main menu)
- one of the three flags is set that also make the level scripts' checkpoint action wait
- there is no checkpoint yet in this game
- the current saves could not be copied first

A load is refused the same way when the kept file is damaged, was removed during the session or has
another slot, when the last quick save could not be copied, or when the current saves could not be
backed up. It never takes another save instead.

## The kept quick save (`keep=1`)

The game replaces its `.sav` files (see Backups), so the quick save is copied to
`quicksave\<Steam user number>` next to the plugin, one file per slot. Nothing is added to the
game's save folder, the chapter list or Steam Cloud. `keep=0` turns this part off: the load key then
loads the newest checkpoint, whatever made it.

How the game does it (read from the exe, build 26635214):

| What | RVA |
|---|---|
| Checkpoint entry, `0x2C` bytes: file name, name `+0x0C`, date `+0x14`, type `+0x1C`, slot `+0x1D`, running number `+0x20` | |
| Lists of entries, highest number first | engine `+0x4E4` (`.sav`), `+0x4D8` (`.bkm`) |
| Fill in an entry from its file name `<name>-<slot>_<month>_<day>_<year>_<hour>_<minute>_<second>_<number>` | `0x85E980` |
| Newest entry of a slot | `0x860450` |
| Load an entry (object at engine `+0x1BC`) | `0x86A3B0` |
| After the level change: take the checkpoint in memory when the file name is the same, else read the file | `0x862410` |
| `CheckpointReaderThread`, opens the file through Steam's remote storage | `0x8648A0`, vtable slot `0xFBCE3C` |
| Check the MD5 and read the content | `0x983430` |
| New file name, and which file goes | `0x85F9A0` |
| `CheckpointWriterThread` | `0x864910` |

- **What the game deletes:** the `.sav` of the same slot with the same checkpoint name; when there is
  none and the slot is full (two for the story), the one with the lowest number. A `.bkm` goes only
  when a new one has the same name.
- **The request's last flags:** "chapter" also writes a `.bkm`. "keep" allows a checkpoint outside
  the kind of game the level scripts require; in the story it makes no difference.
- **Slots:** 0 is the story, the others are the numbers of the DLCs (`UniqueDLCID` in their ini).
  So a save from another DLC or from the story is never loaded into this one.

Our copy: the name is taken from the writer's object while it writes. Our request blocks all others
until that object exists, so it cannot be an autosave's. When it is done, the file is read from the
save folder, checked (MD5 and the marks at the start and the end), written to `new.tmp`, flushed,
checked again and renamed. Only then the older kept file is deleted. If the file is not there
within ten seconds, the log says so and the older one stays.

Our load: the player controller's steps, with an entry made from the kept file's name instead of the
newest one. The vtable slot of the reader thread's `Run` is redirected; for that one file name it
opens our copy with the engine's own disk file reader (`0x26B450`), which the engine itself uses for
saves when Steam's storage is not there. Every other name goes to the game's own code.

### After loading an older save

- The newer autosaves are not deleted by the load. They were also copied to `quicksave_backup`.
- The next save gets a higher number than all others, so it is the newest from then on.
- **Until then the autosave is still the game's newest:** dying, "restart checkpoint" and Continue in
  the main menu load the autosave, not the quick save. Hold the load key, or press the save key once
  after the load.
- That next save can replace an autosave with the same checkpoint name, as always.
- The kept save is also there in a new playthrough, until the first quick save in it. Loading it
  goes back to the old playthrough; the current saves are backed up first.

## The text on screen

While it saves, the game shows `AUTOSAVING...`. For a quick save this becomes `QUICK SAVING...`, or
the same in German, Spanish, French, Italian or Polish; other languages get the English text. Every
other save keeps the game's text.

| What | RVA |
|---|---|
| `XAutoSaveIndicator`: Update | `0x8DA480`, vtable slot `0xFD81FC` |
| Told that a checkpoint starts or ends, with its file name (kept at `+0xD8`) | `0x8D9B10` |
| Shows it: picture, and the text `AutoSaveLabel[kind]` from `UserInterface.int` (`+0x148`: 0 saving, 1 loading, 2 profile) | `0x8DB100` |
| Find the text field; set it from the language files; set it to a given text | `0x8DD560`, `0x8DE550`, `0x8DE790` |

The Update slot is redirected. After the game's own update, if the file name there is that of our
save, the text field gets our text through the game's own function. When another save starts while
ours is still on screen, the game does not set the text again, so the plugin puts the game's back.
No game file, movie or language entry is changed.

When a save or load is refused, or a save could not be kept, the same place shows `CANNOT SAVE NOW`,
`CANNOT LOAD NOW` or `QUICK SAVE FAILED` for three seconds, in the same languages. The reason is in
the log. The plugin calls the game's own "show" (`0x8DB100`) and puts its text in. Afterwards the
game's own function that looks at what is going on (`0x8DB1D0`) hides it, or shows the text of a
save that started meanwhile. A text of the game is never replaced by a notice. The indicator is
deleted at a level change, so its destructor (`0x8D8480`, vtable slot `0xFD8150`) is redirected to
forget it.

## Backups

The game keeps two `.sav` files and replaces the one with the same name first, so a quick save
replaces the normal checkpoint of that name. Before each save, and before the kept quick save is loaded, every `.sav` in Steam's
`userdata\<id>\8870\remote\SaveData` is copied to `quicksave_backup` next to the plugin. The newest
20 copies are kept.

## Risks

Level scripts save at quiet points. A save in a fight, a scripted scene, a lift or on a Sky-Line may
bring enemies, doors or events back wrong. Use the normal checkpoints as the safety net.

## Keys

F1 to F8 are used by Infinite Advanced Configurator, F9 is the game's own screenshot key and F12 is
Steam's. The game binds F10 and F11 to developer commands.

## Verification

Kept quick save in the game, 2026-12-22, build 26635214, one session:

- Saved: the file was kept after 94 ms. Loaded: back at that save.
- Saved again, played on until the game made its own checkpoint with a higher number, loaded: the
  quick save came back, and the log has "the game reads the kept save".
- In a later session, after two restarts and with newer checkpoints from other places: the kept save of
  the earlier session was loaded (from the log).
- The text on screen was set at a quick save, without an exception (from the log; not yet confirmed by eye).

Outside the game, the same day:

- `build.bat test`: the right file with an autosave next to it, two slots, the game's file missing or
  damaged, the copy cannot be written, the old copy cannot be deleted, a damaged kept file.
- The check accepts all 30 real checkpoint files at hand (`.sav` and `.bkm`, old and new game version).
- The addresses and the first bytes of each function were compared with the exe.

The notices (2026-12-22): built and the addresses compared with the exe. Not seen in the game yet.

Not tested: a DLC.

2026-12-19, in the first church, build 26635214:

- Refused at the main menu.
- Walked on, saved (62 ms), walked back, loaded: back at the place of the quick save.
- Quit and started the game again, Continue: same place.
- Saved from the pause menu, loaded: the game runs on normally.
- Both earlier `.sav` files were in `quicksave_backup`; the `.bkm` files were not touched.

Not tested: during or after a fight, scripted scenes, lifts, Sky-Lines, the next normal checkpoint
after a quick save, the DLCs, putting a backup back.
