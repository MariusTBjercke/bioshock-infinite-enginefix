# Frame traces, 2026-12-22

What does the game draw in one frame? Three traces made in play with `bioshock_infinite_dlaa.asi`
(see [dlaa/README.md](../../dlaa/README.md)). Result: [dlaa-frame.md](../dlaa-frame.md).

- Steam build 26635214, 3840x2160, RTX 5070 Ti, driver 621.40.
- Infinite Advanced Configurator active with VBAO, SSGI and SMAA; engine fix with `distant_flicker` (near plane 20).
- `frames=2`, `pictures=0`, `constants_draws=24`, `min_free_mb=300`. Key: Scroll Lock.

| Trace | What it shows | How sure | Draws per frame |
|---|---|---|---|
| `01-40-55` | Outdoors, weapon and HUD, camera turning 0.55 degrees per frame | likely: a sun light, light shafts and objects up to 290,000 units away; the only one with a moving camera | 605, 607 |
| `01-42-33` | Play with a still camera; skinned objects moving. Should be the one indoors with Elizabeth | likely: no sun light; her mesh was not identified | 1325, 1313 |
| `01-42-45` | Pause menu, same place 12 s later | near certain: same camera as the one before, nothing moves between the frames, 183 HUD draws against 42 | 1417, 1431 |

No constants were left out for lack of room (1,828 to 1,856 copies per trace). By design only the first 24
draws of each pass and draws with a new shader have them, so counts of moving objects are samples.

The traces were read offline with throwaway scripts: pass order, textures read by each shader (from its
resource list, since old textures stay bound), matrices, and the motion formula against both frames. No
pictures were made, so statements about what is in a texture come from the order of draws and their state.
