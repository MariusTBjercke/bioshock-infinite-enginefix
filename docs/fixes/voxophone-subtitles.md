# Voxophone subtitles

`[subtitles] voxophones`, default 1; `voxophone_color` is the text color. Code: `src/voxophones.c`,
`src/captions.c`.

## Symptom

With subtitles on, dialogue has text but a Voxophone has none while it plays. The text can only be
read in the menu's Voxophones tab.

## Cause

The last step is missing. The recording queue tells the subtitle manager how long a recording lasts
and when it stops, and the manager's config has `AudioLogColor`, `AudioLogPriority` and
`DefaultAudioLogTime`. None of the three callers of "add subtitle" is the recording queue, so the
manager never gets a text. Read from the code; the config keys suggest it was planned.

The manager also sleeps: the game asks its `IsTickable` every frame, and the answer is no unless it
has subtitles of its own. Without a change there, nothing can show until someone speaks.

## Change

Three vtable slots are redirected, after checking what they hold:

| What | Slot RVA | Function RVA |
|---|---|---|
| Queue's sound listener, duration known | `0xFBEAFC` | `0x8703E0` |
| Subtitle manager, tick | `0x100F62C` | `0x9FDF10` |
| Subtitle manager, is tickable | `0x100F630` | `0x9FC9C0` |

While a recording plays, `IsTickable` also answers yes when there is a HUD. On those extra ticks only
this code runs; the game's own tick is skipped, because the game would not have run it.

Each tick, while a recording plays and the subtitle option is on:

1. The transcript comes from the player's own list of recordings (the string the menu shows), so it
   follows the game's language.
2. It is split into captions of at most 120 characters, at sentence ends where possible.
3. `GetSourcePlayPosition` gives the position in the sound. The caption is chosen by its share of
   the text, because the game has no timing for recordings. Expect it to be a little early or late.
4. The caption goes to the HUD's subtitle field. When someone speaks, their subtitle wins and the
   caption returns afterwards.

Other addresses used are listed at the top of `src/voxophones.c`. Only known builds are patched, and
an exception in this code turns it off for the session.

## Verification

- All 155 transcripts of the game and its three story DLCs split without a lost word
  (`build.bat test`, then the stand-in with a transcript file).
- In play, 2026-12-19, first version: no text until Booker spoke 14.7 s into a 22.6 s recording, then
  the end of the recording's text. Drawing and the return after dialogue work; the sleeping manager
  was the fault.
- With `IsTickable` redirected: all three slots hooked and a save loaded, 2026-12-19.
- In play, 2026-12-19, corrected version: the owner sees the text; first caption 16 ms after the start
  of a 22.6 s recording, position followed to 22.5 s.
- Not yet seen: dialogue during a recording with the corrected version, DLC recordings, other languages.

In the log: `voxophone: playing ...` with length and caption count, the first position, and the end.
