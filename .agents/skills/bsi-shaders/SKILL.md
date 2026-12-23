---
name: bsi-shaders
description: Use when a picture is wrong with DLSS or in one of its modes - something too strong, displaced, ghosting, too bright, blurry or missing compared with DLSS off or DLAA - or when work needs the game's shaders, a frame trace, or a change to how the plugin draws the scene small. Not for functions in the exe (bsi-game-re) or for asking the owner to test (bsi-runtime-test).
---

# Shaders and the frame

In Quality, Balanced and Performance the scene is drawn in the upper left corner of the game's
full-size textures. The game never expected that, so anything that thinks in parts of the whole
texture is wrong by full / small. Most picture faults so far came from there.

Read first: `docs/dlaa-frame.md` (the order of a frame), `docs/dlaa-upscaling.md` (what the small
scene does, and every fault found), `dlaa/README.md` (the modules).

## Method

1. **Narrow it with the owner's switches.** DLSS off, DLAA and Quality are three different
   answers. Wrong only below DLAA: the small scene. Wrong in DLAA too: motion, jitter, exposure or the
   insert point. Wrong with DLSS off: the game or another mod.
2. **Take a trace before a fix.** `[trace] key=0x91` in the plugin's ini, one with the fault and one
   without, from the same spot. A guess that fitted the story has already cost one wrong fix.
3. **Find the draw.** `frame.txt` has every draw with its shaders, textures and viewport,
   `constants.txt` the constants, `shaders/` the code. Compare the two traces draw by draw.
4. **Ask of the shader:** where does each texture coordinate come from; is it in parts of the whole
   texture, of the picture, or in pixels; is there a distance written in; does it read past the edge
   of the corner; does it read colour, depth, or something the plugin has replaced by then?
5. **Search the whole game, both places.** `dlaa/tools/game_shaders.py` extracts shaders by the names
   they use, from the level packages and from the global shader cache. A trace shows only what was drawn.
6. **Correct the kind, not the one.** If the same fault is in many shaders, change what they share.
   Then ask which shaders match the rule but are right already.
7. **Prove it by drawing.** `dlaa/build-game.ps1 -Materials <folder>` draws extracted shaders at full
   size and in the corner, original and changed, and compares. Add the case to the stand-in tests:
   it must fail without the change.

## Traps

- Direct3D adds a sampler's bias to a level the shader works out itself (reflection probes).
- `min(NaN, x)` is `x`, while a sampler treats NaN as 0.
- A shader can name a constant without using it: look at the "used" flag, not at the name.
- Mods draw too, after the game: what the plugin leaves in the game's textures is what they read.
- Offsets of one pixel to a neighbour are right in the corner. A reach in pixels (ambient occlusion) or in parts of the
  picture is not. Compare with a full-size picture: a small target has the same fault and hides it.

## Done when

- The cause is shown by a trace or a drawing, not only by reading.
- `dlaa/build-game.ps1 -Test` passes and has a test for the case.
- `docs/dlaa-upscaling.md` or `docs/dlaa-frame.md` says what was found, and what was not checked.

## Delegating this pass

Spawn a subagent with: "You are the shader analyst for BioShock Infinite Engine Fix. Load the
`bsi-shaders` skill, then <the fault or the area>. Report each fault with the shader or file:line,
what the player would see and in which mode, how it was shown, and what remains unproven. Do not edit
repository files and do not commit."
