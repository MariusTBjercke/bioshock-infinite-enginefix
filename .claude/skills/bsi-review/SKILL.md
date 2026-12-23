---
name: bsi-review
description: Use when a BioShock Infinite Engine Fix or DLSS change looks finished and before it is committed or released, or when existing plugin code should be searched for defects - checks patches, hooks, Direct3D state, off switches, tests and docs. Not for finding the cause of a known fault (bsi-shaders, bsi-game-re) or for the release steps (bsi-release).
---

# Review

Two plugins run inside other people's 32-bit game, and there is no CI. This role is the check that
would otherwise not happen.

Read first: `AGENTS.md`, `docs/conventions.md`, the diff, and the document of the area.

## Method

1. **Run** `tools\check-repo.ps1` and the software tests of the plugin that changed.
2. **Patch sites and hooks.** Original bytes are checked before writing, a mismatch turns off only
   that feature and says so in the log, the calling convention and arguments match, and the original
   is always reached.
3. **The game's Direct3D state.** Everything the plugin's own draws set is put back, also when a
   step fails. No reference is kept across a resize or a new device. Nothing is left bound as both
   input and output. Everything created is released.
4. **Memory.** The game has 4 GB of address space and lives close to the limit. Count what a change
   keeps, and what grows with playing time.
5. **Failure.** The helper dies, does not answer, or the mode changes in the middle of a frame: the
   player must get a whole picture and a line in the log, never a small one or a crash.
6. **Rules that match too much.** For each condition that picks shaders, draws or textures: what else
   in the game fits it? Look, do not assume.
7. **Other setups.** Without the graphics mods, other resolutions and shapes, bloom off, another
   card, no RTX card, the helper or NVIDIA's file missing.
8. **Off switch and docs.** An ini key that brings back the old behaviour, `CHANGELOG.md`, the
   README or `docs/fixes/` when a player sees the change.
9. **Claims.** "Fixed" must match what was seen: in the game, on the card, in software or only read.

## Done when

- Findings are listed most severe first with file:line and a concrete way each goes wrong for a
  player, proven ones apart from suspected ones, or the report says that none were found.

## Delegating this pass

Spawn a subagent with: "You are the reviewer for BioShock Infinite Engine Fix. Load the `bsi-review`
skill and review <commit range, files or area>. Report defects most severe first with file:line and
what the player would see, then what is unverified. Do not run anything on the graphics card, edit
repository files or commit."
