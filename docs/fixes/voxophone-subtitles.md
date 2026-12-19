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

## Change

Two vtable slots are redirected, after checking what they hold:

| What | Slot RVA | Function RVA |
|---|---|---|
| Queue's sound listener, duration known | `0xFBEAFC` | `0x8703E0` |
| Subtitle manager, tick | `0x100F62C` | `0x9FDF10` |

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
- Both slots hooked and the main menu reached, 2026-12-19.
- Not yet seen: a recording with text in the game, DLC recordings, other languages.

In the log: `voxophone: playing ...` with length and caption count, the first position, and the end.
