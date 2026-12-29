# Elizabeth's picture stays on screen

`[fixes] prompt_icon`, on by default. Source: `src/prompt_icon.c`. Steam build 26635214.

## Symptom

Elizabeth offers money, the player presses the use key at once and gets the money, but the coin stays on screen, fully
visible and without a key hint. Reported 2026-12-27 with a screenshot: the key was pressed several times to loot something else
when her offer came up.

## Cause

Read from the exe and the HUD movie (in `Master_P.xxx`), not reproduced.

The prompt is `XClikHUDButtonActionFeedback`: the kind that is wanted at `+0x194`, the kind on screen at `+0x195` (8 is the coin),
and bit 1 of `+0x1AC` while the key's animation runs. Until that animation is over, changes wait. The movie runs at 30 steps a second:

| Clip | Starts | 10 steps later |
|---|---|---|
| The picture, `Show` | frame 10 | frame 20: script `Stop`, fully visible |
| The key, `Pressed` | frame 10 | frame 20: script that calls `CompletedButtonUse` in the game (RVA `0xA0D0C0`) |

When the key goes down in the step in which the picture came up, both reach frame 20 in the same step. The movie player
first moves all clips, newest first, and puts their scripts in a queue; then it runs the queue in that order. The key's clip
is newer than the picture's, so:

1. The key's script runs. The game hides the picture: it jumps to `Hide` (frame 30) and plays.
2. The picture's own `Stop` from frame 20 runs, and stops it in frame 30, where it is still fully visible.

The game takes the picture as hidden and does not try again until the next prompt with a picture of Elizabeth's.

Not proven: that the offer counts as over within those 333 ms.

## Change

The game does the same work, but from the HUD's next tick and not from inside the movie. The queue is empty then.
Two calls are redirected, after the bytes around both are checked:

| RVA | Call to | Now |
|---|---|---|
| `0x66AFE4` | `0xA0D0C0`, the key's animation is over | remembers the widget |
| `0x8CF328` | `0x6ED9F0`, asked in the HUD's tick before the prompt is updated | does the remembered work first |

If the HUD has not ticked for 250 ms the work is done at once, as in the game. A widget that is gone is never touched.

## In the log

`picture 8 goes, 345 ms after it came`: the picture went together with the end of the key's animation. About 333 ms is
the case that used to freeze it, and shows that the assumption above holds.

## Verified

- Stand-in test (2026-12-27): the game's own code around both calls, with test functions behind them.
- In the game (2026-12-27, by the owner, two sessions, about 70 minutes): everything worked as usual and no picture stayed on screen.
  The log has 12 pictures hidden this way (ammo, Salts, lockpicks, coins), 625 to 1531 ms after they came, and no crash.
  Two more on 2026-12-29, 922 and 1578 ms.

**Not seen:** the case that used to freeze. The fastest press was well over 333 ms, so the sessions show that the change does no
harm, not that it cures the fault. A line near 333 ms with the picture gone would show that. If a picture stays on screen
with the fix on, the explanation above is wrong or not complete: keep the log.
