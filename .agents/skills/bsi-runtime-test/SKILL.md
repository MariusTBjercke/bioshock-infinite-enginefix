---
name: bsi-runtime-test
description: Use when a BioShock Infinite Engine Fix or DLSS change has to be seen in the real game or on the graphics card - running the card tests, installing a build, asking the owner for a check, reading the plugins' logs, a trace or a dump afterwards, or storing the result as evidence. Not for software tests or for finding the cause (bsi-shaders, bsi-game-re).
---

# Testing in the running game

The owner plays the game; an agent does not. So each test has to be cheap for them, and the logs
have to answer the rest.

Read first: `AGENTS.md` ("Paths", "Build, run, release") and the document of the feature.

## Method

1. **Software tests first.** `.\build.bat test`, `dlaa\build-game.ps1 -Test`.
2. **Is the game closed?** Look for `BioShockInfinite` and `dsf-dlss5-helper` before anything on the
   card and before copying files. The stand-in has the same process name. Never stop the game.
3. **Card tests one at a time**, `BioShockInfinite.exe <scenario> hardware` in
   `dlaa\build\game-test`. Then look for `nvlddmkm` events in the system log. Stop at the first.
4. **Install.** Keep a copy of what is replaced. Copy the plugin that changed, compare it, and leave
   the owner's ini alone; add a new key to it instead of replacing the file.
5. **Say what state they start in.** The menu remembers mode, model and on or off.
6. **Ask for one short check**, in steps, with what to look for and how to go back. DLSS off, DLAA and
   the mode in question from the same spot say more than a description.
7. **Read the logs yourself.** The plugins write in the plugin folder, `.prev.log` is the session
   before. Look for the line that proves the change was in use, and for lines that should not be
   there. Slow minutes while the game is behind another window do not count.
8. **Report honestly.** What was seen, by whom, in which mode, with which mods. "Installed" and "the
   tests pass" are not "works in the game".

## Done when

- The owner's answer and the log agree with what the change predicted.
- The document says what was seen in the game and when; interesting numbers are in
  `docs/validation/`, without machine paths.

## Delegating this pass

Spawn a subagent with: "You are the log reader for BioShock Infinite Engine Fix. Load the
`bsi-runtime-test` skill, read <log or trace> and compare it with <what the change predicted>.
Report what matched, what did not and what the log cannot show. Do not run anything on the graphics
card, install, edit or commit."
