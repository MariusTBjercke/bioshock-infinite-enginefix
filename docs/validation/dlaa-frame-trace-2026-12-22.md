# Frame traces, 2026-12-22

What does the game draw in one frame? Six traces made in play with `bioshock_infinite_dlaa.asi`
(see [dlaa/README.md](../../dlaa/README.md)). Result: [dlaa-frame.md](../dlaa-frame.md).

- Steam build 26635214, 3840x2160, RTX 5070 Ti, driver 621.40.
- Infinite Advanced Configurator active with VBAO, SSGI and SMAA; engine fix with `distant_flicker` (near plane 20).
- First three: `frames=2`, `pictures=0`, `constants_draws=24`, `min_free_mb=300`. Last three: `pictures=1` (every
  third pixel, 1280x720) and `constants_draws=200`. Key: Scroll Lock.

| Trace | What it shows | How sure | Draws per frame |
|---|---|---|---|
| `01-40-55` | Outdoors, weapon and HUD, camera turning 0.55 degrees per frame | likely: a sun light, light shafts and objects up to 290,000 units away; the only one with a moving camera | 605, 607 |
| `01-42-33` | Play with a still camera; skinned objects moving. Should be the one indoors with Elizabeth | likely: no sun light; her mesh was not identified | 1325, 1313 |
| `01-42-45` | Pause menu, same place 12 s later | near certain: same camera as the one before, nothing moves between the frames, 183 HUD draws against 42 | 1417, 1431 |
| `02-02-17` | Beach, camera moving sideways 19.9 units, two boys running, no weapon | certain, seen in the pictures | 1522, 1577 |
| `02-04-20` | Outdoors, still camera, pistol held up | certain | 323, 323 |
| `02-04-42` | Same area, aiming the pistol | certain | 474, 488 |

No constants were left out for lack of room in the first three (1,828 to 1,856 copies per trace), but only the
first 24 draws of each pass and draws with a new shader have them. In `02-02-17` 135 copies were left out.

The traces were read offline with throwaway scripts: pass order, textures read by each shader (from its
resource list, since old textures stay bound), matrices, and the motion formula against both frames. For the
first three, statements about what is in a texture come from the order of draws and their state.

With the pictures of the last three:

- Depth and stencil before and after the wipe, and the last depth copy, compared pixel by pixel.
- Frame 1 moved to frame 2 with the depth copy and the matrices, then compared.
- Motion of the boys, the weapon and the still world: blocks of 24 to 48 screen pixels matched between the two
  scene colour pictures. With every third pixel, expect an error of up to about a pixel.
- The effect of `LocalToWorld` and bones on the boys: each matched block was compared with every bone of that
  draw, and the best one kept. This is a lower limit for the error, not a test of the real bone weights.
