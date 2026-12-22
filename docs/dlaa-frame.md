# How the game draws one frame

Read from six frame traces of the Steam build 26635214 at 3840x2160 (two frames in a row each), the last
three with pictures. How they were made:
[validation/dlaa-frame-trace-2026-12-22.md](validation/dlaa-frame-trace-2026-12-22.md). Matrices
and RVAs: [dlaa-view-matrices.md](dlaa-view-matrices.md).

**Confirmed** = read in at least two traces unless it says otherwise; **likely** = fits, one step assumed;
**guess** = a lead only. `T`, `P` and `#` numbers (resource, pass, event) change from trace to trace, so
code must never use them. Shader hashes stay the same.

## Summary and recommendation

- **Insert DLSS on the HDR scene colour, after the last copy of scene colour and before the half-size
  picture for bloom.** That is right before the first draw with pixel shader `554103251cc8923d`. Read
  `SceneColorTexture` (RGBA16F, full size) from there, and write the result back into the same texture.
  The game's depth of field, bloom and tone mapping then use the result.
- **Depth: use the game's own copy**, an R32_FLOAT texture in full size with the unchanged device depth. Its
  last update is after translucency and before the world's depth is wiped. It holds world and weapon. The
  depth buffer itself is useless at the insert point, but its stencil still marks the weapon (`0x80`).
  Pictures confirm all of this.
- The scene colour is linear HDR without exposure. Exposure is `ImageAdjustment.x` in the tone mapping.
- One camera matrix is used by every pass that draws the scene, weapon included.
- There is no velocity target and no motion blur pass. Camera motion comes from depth and two matrices
  (section 7). For a first picture, give the weapon zero motion by its stencil. Then draw motion vectors for
  the skinned draws, 2 to 52 per frame (section 8).
- The HUD always starts after everything else, straight onto the back buffer.
- For DLAA, turn off SMAA, FXAA and SSGI first: all run on the picture after tone mapping. VBAO can stay.

## 1. Passes

Event numbers are frame 1. A = `01-40-55` (outdoors, camera turning), B = `01-42-33` (still camera),
C = `01-42-45` (pause menu, same place as B). Later traces: D = `02-02-17` (beach, walking sideways, two boys
running, no weapon), E = `02-04-20` (still camera, pistol held up), F = `02-04-42` (aiming the pistol).

| # | Pass | Target | A | B | C |
|---|---|---|---|---|---|
| 1 | Weapon into depth, stencil `0x80`; depth cleared to 1 before | depth | 5-6 | 5-6 | 5-6 |
| 2 | Pre-pass: normals and depth, world where stencil is not `0x80`, weapon last | RGBA8 normals, RGBA8 baked shadow, depth | 8-129 | 8-311 | 8-291 |
| 3 | **Depth copy 1** (`d02e9ffe0c6b454f`) | R32F | 133 | 315 | 295 |
| 4 | Boxes, no colour or depth write: likely occlusion queries | none | 136-168 | 318-519 | 298-500 |
| 5 | Light volumes | 128x96 and 128x288 RGBA16F | 170-225 | 521-553 | 502-534 |
| 6 | VBAO (Advanced Configurator, two draws) | R16F, RGBA8 | 227-229 | yes | yes |
| 7 | Shadow maps (2048x2048) and shadow projection, in turns | D32; RGBA8 | 231-308 | 559-693 | 540-662 |
| 8 | Lights, stencil volumes | two R11G11B10F | 312-342 | 697-905 | 666-874 |
| 9 | Base pass, weapon first (stencil `0x80` again) | **scene colour RGBA16F** | 346-471 | 909-1213 | 878-1162 |
| 10 | Depth copy 2, then AO and fog (`236825f46c1d78b5`) | scene colour | 473-479 | 1215-1220 | 1164-1169 |
| 11 | Distortion: collect, then apply | RGBA8, scene colour | 482-485 | none | none |
| 12 | Depth of some translucent objects; depth copy 3 | depth; R32F | 487-490 | 1222-1225 | 1171-1174 |
| 13 | Translucency; the last draws write depth only | scene colour | 493-528 | 1228-1274 | 1177-1222 |
| 14 | **The last depth copy** (rows 12 to 14 are missing in E and F: row 10 is then the last) | R32F | **531** | **1276** | **1224** |
| 15 | Light shafts | RGBA16 960x540 | 536-551 | cleared only | cleared only |
| 16 | **World depth wiped** (quad, compare ALWAYS, stencil not `0x80`) | depth | **553** | **1281** | **1229** |
| 17 | Foreground group: glare sprites (A, F), full-screen material (C, D) | scene colour | 558-579 | none | 1236 |
| 18 | **Last copy of scene colour** | RGBA16F | **580** | **1283** | **1237** |
| 19 | Colour grading table | RGBA8 256x16 | 582-597 | 1286-1301 | 1239-1254 |
| | **Insert DLSS here** | | | | |
| 20 | Half-size picture for bloom (`554103251cc8923d`) | RGBA16F 1920x1080 | **600** | **1304** | **1257** |
| 21 | Depth of field, about 38 draws (`de0af538a9bc264c` to `dd144aaa8fe3d0be`) | RGBA32F and RGBA16F, full to 3 pixels | 603-770 | 1307-1473 | 1260-1426 |
| 22 | Bloom | R11G11B10F 960x540 | 777-797 | 1481-1501 | 1434-1454 |
| 23 | **Tone mapping and grading** (`4ab9826300c38429`) | RGBA8, the texture that held the normals | 799 | 1503 | 1456 |
| 24 | Bloom chain of Advanced Configurator, 13 draws | RGBA16F, half to 30x16 | 801-825 | yes | yes |
| 25 | FXAA (`29460d9314787c99`) | back buffer | 828 | 1532 | 1485 |
| 26 | SSGI (4 draws, half size), its result, SMAA (3 draws): Advanced Configurator | back buffer | 830-847 | yes | yes |
| 27 | HUD | back buffer | 851- | 1555- | 1508- |

Frame 2 has the same order in all six. No video was playing in any trace.

**The menu (C)** draws the full world every frame. Between its two frames nothing captured moved: camera,
objects and bones are identical. It has one more scene pass, `40768cdc72ab60bf`: a quad that takes the colour
out of the picture beyond a distance (likely the menu's own effect). The HUD is 183 draws instead of 42.

## 2. Scene colour

- R16G16B16A16_FLOAT, full size (A `T122`, B and C `T158`). One texture for all passes. **Confirmed.**
- It is never read directly. Shaders read a second texture of the same format (A `T232`, B and C `T266`),
  filled with CopySubresourceRegion when a pass needs it. **Confirmed.** After row 18 only the copy is
  used, so the result must go into **the copy**.
- Linear HDR, no exposure in it (**confirmed** from the tone mapping code and the pictures: the highest value is
  17.8 in D, 1.7 in E and 26.3 in F, no NaN or infinity):

```hlsl
c = lerp(scene, dofAndMotionBlur, info) + bloom;      // info and bloom are 960x540
c = c * shafts.a + 4 * shafts.rgb * min(1, exp2(-3 * luma(c)));
c = saturate(1.035 * c * E / (c * E + 0.187));        // E = ImageAdjustment.x: 1.5 in A, 2.0 in B and C
out = gradingTable(c);                                // 256x16, gives the finished picture
```

- In D the quad in row 17 (`1038b94985b132de`) darkens the edges of the screen, by up to 60 percent. It is in
  the picture before DLSS and stands still on the screen while the world moves behind it, so it may smear a
  little (**likely**).
- The alpha of the copy is not read after the insert point (**confirmed**), so DLSS may change it.

## 3. Insert point

### Recommended: HDR, before row 20

After this point the game draws only full-screen quads until the HUD. It reads the scene colour copy in
three draws and the R32F depth copy in five, plus SSGI. Nothing draws geometry, and nothing reads the depth
buffer itself. **Confirmed.**

| For | Against |
|---|---|
| Best input for DLSS: linear, before bloom and depth of field | Bloom and depth of field still read depth with jitter: edges in blurred areas may shimmer a little |
| Bloom gets a steady picture | Light shafts (row 15) were made from the picture with jitter; they are quarter size and blurred |
| SSGI, FXAA and SMAA are after it and can be on or off without breaking it | SSGI combines a steady picture with depth that has jitter |
| HUD not touched | With a lower render size, rows 20 to 23 still work in the small rectangle (section 11) |

**How to find it.** The first draw with `554103251cc8923d` is the first reader in all twelve frames. The number of
scene colour copies differs (2 to 5), so do not count them. If bloom can be turned off, this draw may be
missing; `de0af538a9bc264c` (depth of field) is the next reader, with the same two slots. How the plugin gets in
there: [dlaa-present-device.md](dlaa-present-device.md), "Shader state and drawing".

### Fallback: after tone mapping, before row 25

Read and replace the RGBA8 target of the draw with `4ab9826300c38429` before FXAA reads it.

| For | Against |
|---|---|
| One draw to find; a full-size output fits a lower render size better | 8 bits, already graded: more error in our own test (0.532 against 0.161) |
| Everything after it is HUD or a mod's pass | Bloom and depth of field have been made from the noisy picture |
| | Blur and bloom do not match depth and motion vectors |

## 4. Depth

- R24G8_TYPELESS as D24_UNORM_S8_UINT, full size, can be read by shaders. Cleared to 1.0, compare
  LESS_EQUAL. **Confirmed.**
- The game's copy is R32_FLOAT, full size (A `T121`, B and C `T157`). The shader loads each pixel and writes it
  unchanged: device depth, not linear. **Confirmed**; it equals the depth buffer in the pictures (difference under
  0.00000003). It is made two times (E, F) or four times (A to D): after the pre-pass, after the base pass, and
  twice more when translucent objects write depth. **So never count the copies; keep the last one before the
  wipe.** No draw writes depth between it and the wipe in any frame of D to F (**confirmed**).
- **The last moment with all world depth in the depth buffer is just before row 16.** The copy keeps it until
  the end of the frame, so no copy of our own is needed at RVA `0x5B07A0`. **Confirmed.** The
  wipe writes exactly 1.0 everywhere except where stencil is `0x80`; there the weapon's depth stays.
- The weapon is in the copy, 43 to 112 units away (**confirmed**).
- The sky is a mesh about 360,000 to 490,000 units away. No pixel has depth 1.0 before the wipe (**confirmed**).
- Most translucent objects write no depth. Their pixels get the motion of what is behind them. In D this is 12
  percent of the picture: clouds (harmless, they are as far away as the sky) and the sea. The far part of the sea
  has the depth of the sky (**confirmed**); the near part likely has that of the bottom. Glow sprites are not in
  depth either. Leaves, railings and other cut-out shapes are.
- Shaders turn it into distance with `z = 1 / (min(d, 0.999) * -0.05005 + 0.05)`; the numbers are
  `MinZ_MaxZRatio` in PS slot 2, here `(-19.98, 0.999, -0.05005, -0.05)`. **Confirmed.** The near plane is 20
  because the engine fix's `distant_flicker` was on; the game's own is 10.

## 5. Weapon

- Two skinned draws (10,824 and 30,264 indices), first in row 1, and again first in the base pass. The
  pistol has 13,059 and the same 30,264. Same view-projection matrix as the world and depth range 0 to 1.
  **Confirmed**, also when aiming.
- **Aiming (F)** changes the matrix for everything: `P00` 1.69567, `P11` 3.01452, 61.1 degrees. Same near plane.
  Read the matrix every frame. The depth of field uses the same shaders and 38 draws, with other constants
  (`MinMaxBlurClamp.x` 0.43 instead of 0).
- **Idle sway** with a still camera, matched in the pictures: median 2.0 pixels held up (90 percent under 3.2),
  0.5 aimed (under 1.6).
- Stencil is cleared many times between rows 2 and 9. The base pass clears it one last time and marks the
  weapon with `0x80` again. After that there is no clear, and the wipe does not write stencil. So **`0x80` is
  intact at the insert point**. **Confirmed** in the pictures: in E and F the only values are 0 and `0x80`, 9.3
  and 6.3 percent of the screen, the same before and after the wipe. Bit `0x01` marks distortion; without a
  weapon (D) only 0 and 1 are there.
- Read it with an `X24_TYPELESS_G8_UINT` view of the depth texture.

## 6. Matrices

- VS slot 1, `c0..c3` = `ViewProjectionMatrix`, `c4` = `PreViewTranslationAndViewOriginW`. Shaders do
  `clip = x*c0 + y*c1 + z*c2 + c3`, so each register is a row of a matrix for row vectors. **Confirmed.**
- It is the translated one. `LocalToWorld` already has the PreViewTranslation in it: world position of an
  object = `LocalToWorld[3].xyz - PreViewTranslation.xyz`. **Confirmed.**
- One matrix per frame in every captured scene draw of all six traces. The exception is the
  light volume pass in A: 10 draws have the untranslated matrix bound, and use only `c4`.
- `P00` 1.15037, `P11` 2.04510: horizontal field of view 82 degrees, no off-centre terms, `P22` 0.999.
- `c3` is not exactly `(0, 0, -19.98, 0)`: the origin is about 70,000 units away and gets rounded to 1/128. Use
  the matrix as it is; do not rebuild it.

Constants that must agree with the jitter. The patch of the renderer's copies should cover all of them
(**likely**; to be checked with a trace with jitter on):

| Constant | Stage, slot | Used by |
|---|---|---|
| `ViewProjectionMatrix` | VS 1 | all scene geometry, light and shadow volumes |
| `ScreenToTranslatedWorldMatrix` | VS 0 | shadow projection, lights |
| `ScreenToWorld` | VS 0 | fog and AO (`236825f46c1d78b5`), light shafts. Has no translation in it either |
| `ScreenToLight` | PS 0 | lights with a texture (`7041c71e55c05143` in A, `de50005e23d5a5e7` in B and C) |
| `ViewProjectionMatrix` | PS 0 | distortion (`6d2a7182d2adfee3`), A only |

Not affected: `ScreenPositionScaleBias` `(0.5, -0.5, 0.5, 0.5)`, `MinZ_MaxZRatio`, `ProjectionMatrix` (belongs to
the shadow's light), `TranslatedWorldToShadowMatrix`, `WorldToViewMatrix`, `CameraRight`, `CameraUp`.
`TextureSpaceBlurOrigin` (light shafts) is a position on the screen; whether it follows the jitter is not known,
and it matters little. Names marked "unused" in `constants.txt` have leftover values. VBAO and SSGI work
from depth with their own numbers and do not know the jitter.

## 7. Camera motion

`VP` is the translated matrix (`c0..c3`) and `T` the PreViewTranslation (`c4.xyz`), both without jitter:

```python
# row vectors; pixel centres at +0.5
reproject = inverse(VP_cur) @ translation(T_prev - T_cur) @ VP_prev      # in double, then to float
ndc  = [(px + 0.5) / W * 2 - 1, 1 - (py + 0.5) / H * 2, depth, 1]
q    = ndc @ reproject
prev = ((q.x / q.w + 1) * W / 2 - 0.5, (1 - q.y / q.w) * H / 2 - 0.5)
motion = prev - (px, py)                                                 # pixels, current to previous
```

```hlsl
float  d = DepthCopy.Load(int3(pixel, 0)).r;                  // the sky has a depth too: no special case
float2 uv = (pixel + 0.5) / size;
float4 q = mul(float4(uv.x * 2 - 1, 1 - uv.y * 2, d, 1), Reproject);     // row_major Reproject
float2 prevUv = float2(q.x / q.w, -q.y / q.w) * 0.5 + 0.5;
float2 motion = (prevUv - uv) * size;
```

If the depth was drawn with jitter `(dx, dy)` pixels, subtract it from the pixel position first.

Tested outside the game with the captured matrices:

| Test | Result |
|---|---|
| World to clip and back, 2,000 points | relative error under 2e-12 (double) |
| `ScreenToWorld` from the game against our inverse | A: equal to 0.001 units at distance 1000. B, C: 0.2 units, from the rounding in `c3` |
| Camera turn in A | 0.547 degrees per frame: 21.1 pixels in the centre, 36 to 38 at the corners |
| Formula against the real matrices of still objects, 31 points in A | largest difference 0.00008 pixels |
| `reproject` in 32-bit float against double, 20,000 points | largest difference 0.0003 pixels |
| Jitter patch from the matrix document on the captured matrix | moves the picture by exactly `(dx, dy)`; its inverse fits |
| Camera moving sideways 19.9 units in D, 164 still objects on screen | median error 0.0002 pixels, largest 0.0009; they moved up to 23 pixels |
| Picture of frame 1 in D moved to frame 2 with depth and matrices | mean difference 0.085 before, 0.028 after; an extra shift in any direction makes it worse. What is left is the boys, their shadows and edges |

The game's own time constants moved 28 to 29 ms between the two frames of D to F. At 60 frames per second all
motion in this document from D to F would be about 0.6 times as large.

## 8. Moving objects

**Skinned draws:** the vertex shader uses `BoneMatrices` in VS slot 3, 3,360 bytes, 70 bones of 3 registers.
**Confirmed.** Use that as the test. The `SKINNED` mark in the trace goes by the vertex layout and is wrong
for some, mostly instanced, draws.

| Per frame (D: frame 2) | A | B | C | D | E | F |
|---|---:|---:|---:|---:|---:|---:|
| All draws | 605 | 1325 | 1417 | 1577 | 323 | 488 |
| Base pass | 125 | 304 | 284 | 351 | 85 | 151 |
| Skinned in the base pass, weapon included | 7 | 12 | 12 | 52 | 2 | 2 |
| Rigid with `LocalToWorld` captured in both frames | 43 | 51 | 51 | 202 | 83 | 149 |
| Of these, moved | 10 | 3 | 0 | 7 | 0 | 0 |

A to C have constants for the first 24 draws of a pass only. D to F have them for all base pass draws except 88
rigid ones in D.

- `LocalToWorld` is at offset 0 of VS slot 0 in all shaders of scene draws that write depth. Subtract each
  frame's PreViewTranslation before comparing; otherwise everything seems to move.
- **Rigid moving objects matter little** in these scenes. In D six of the seven are more than 100,000 units away
  and move under 1 pixel on their own; the seventh is a small prop near a person, about 5 pixels. Doors, lifts
  and vehicles were not captured.
- **Skinned objects matter.** 51 of 52 in D have a partner in frame 1, and the bones of all 51 changed; about 30
  move more than half a pixel (estimate from sample points). The boys are one draw each, 23,484 indices.
  `LocalToWorld` moves in steps with the body, and the bones do the rest.

What is left when a moving object gets something simpler than its real motion. Pixels, median and (90 percent),
found by matching the two pictures of D:

| Object | Camera motion only | Plus its `LocalToWorld` | Plus the bone that fits best |
|---|---:|---:|---:|
| Boy 820 units away, 39 blocks | 34 (58) | 18 (36) | 1.9 (10) |
| Boy 1,660 units away, 12 blocks | 16 (18) | 4.7 (5.7) | 0.6 (1.1) |

So `LocalToWorld` alone is not enough for people; the bones are needed.

- **Pairing:** key = vertex shader, pixel shader, index count, start, base vertex, instance count; then the nearest
  position. In D 44 of 52 skinned and 126 rigid draws share the key with others, and the nearest one was clear
  for all but two rigid draws with identical matrices, where it does not matter (**confirmed**). Require a limit
  (200 units here): D has objects that are only in one of the frames, and they otherwise get a wrong partner. The
  order of draws is the same in both frames in A, B, C, E and F, but not in D. Vertex and index buffers are not in
  the trace; add them to the key.
- **Vertex animation** (**confirmed** in shaders and constants). Leaves use `WindDirectionAndSpeed` and
  `sincos` with a time in `UniformVertexScalars`: 36 draws of the base pass in E, 43 in F. Others use `sincos`
  without wind: 23 in D, 4 in F. The movement is small: with a still camera the blocks of the world that could be
  matched moved 0 pixels in the middle and 0.75 at most. Camera motion is enough for them for now. Not
  measured: strong wind and water.

### Recommended motion vectors

1. **Weapon, first picture:** zero motion where stencil is `0x80`. It follows the camera, so camera motion would
   be wrong by the whole turn (21 pixels or more in A). Zero leaves the sway of 0.5 to 2 pixels. **That was too much:**
   in the game its textures were blurred and it had ghosts from breathing (2026-12-22). The two draws are skinned like the
   others, so they now get their own motion, told apart by the stencil. Zero is left for a weapon just drawn.
2. **Skinned draws:** *built another way, see below.* The first idea: draw them again with the bones of the last frame, right after the game's own draw in the
   base pass. The vertex buffers, index buffer and current constants are bound then; put our shaders and an
   RG16F target in, test against the finished depth without writing, and put the state back. All 31 skinned
   vertex shaders found in depth-writing passes have the same `POSITION`, `BLENDINDICES` and `BLENDWEIGHT`, use
   `MeshOrigin` and `MeshExtension` the same way and have no other animation. So **one vertex shader of our own
   should do (likely)**. The offsets of the two mesh constants must be looked up per shader, and our depth may
   differ in the last bits, so allow a small bias.
   Cost: 2 to 52 extra draws, at most 860,000 indices, and a copy of 3.4 KB of bones per draw.
3. **Rigid moved draws:** the same with `LocalToWorld` only. Can wait: 0 to 10 draws, mostly under 1 pixel.

**What was built** (`dlaa/game/characters.c`): the bones are only copied at the game's draw, and all characters are drawn
at the insert point, after the camera's vectors. The camera pass fills the whole target, so drawing earlier would need
a second one; the depth is finished by then; and no state is changed in the middle of the base pass. A pixel counts
only when its depth is the finished one, within a tenth of a pixel of slope plus 0.000002.

- **Shaders** are recognised by their bytecode (`skin_shader.c`). All 173 skinned base pass draws of the six traces are
  recognised. Five other skinned shaders are not, and are used in shadow maps only.
- **Pairing** in the traces: 51 of 52 in D have the same mesh in the frame before. The bodies had moved 44 units at
  most, and the next one of the same mesh was at least 6.7 times as far away. Limit 100 units, and a factor of 3 from both sides.
- **The boys in D**, pixels of their bodies, mean difference of the pictures: camera 0.085; the bone that fits best in
  each block of 6 by 6 pixels 0.021. With the same choice among wrong motions (reversed or turned by a quarter) 0.040 to 0.067. The
  meshes are not in the trace, so which bone moves which pixel, and the plugin's own vectors, could not be compared.

**Rigid things that move are built** (`dlaa/game/things.c`), in another way than below: whether one moved is seen from its
matrix alone, and only the moved ones are noted and drawn again, with the game's own shader and constants, into a
stencil. So vertex formats, groups of instances and wind need no code. With the plugin's limits the traces have 39 and
32 moved draws in A and D (floating buildings and a few props), 9 in B and none in the scenes that stand still.
All instanced draws have a `LocalToWorld` for the whole group. The text below is how it looked before.

**Rigid things that move** need the same with `LocalToWorld` alone, but: all 85 to 350 base pass draws have to be
recorded to find the few that moved, their vertex layouts and position formats vary, some are instanced, and identical ones
are common. Capture a door, a lift and a gondola first.

Stream output of positions is not needed: it would save the bones but costs a buffer per object and as many draws.

## 9. Velocity and motion blur

No velocity target and no draw that writes one. No motion blur shader ran, not even in A with the camera
turning. The tone mapping has inputs named `DOFAndMotionBlurImage` and `DOFAndMotionBlurInfoImage`; they were filled
by the bloom passes (row 22). **Confirmed** for these traces; motion blur may be off in the settings.

## 10. HUD

- First HUD draw: A #851, B #1555, C #1508. Target: back buffer, with the depth texture bound but depth and
  stencil off. **Confirmed.**
- Blend `srcA, 1-srcA`, a few `srcA, 1`. Viewport depth range **0 to 0**, which no other pass has: a safe mark.
- Shaders: `fa36d587e7a9d454`, `17df69e442679ce8`, `a11bfdb3134c772a`, `b84488fb00e78646`.
- All HUD draws come in one block after the last post-process pass, in the menu too. They do not read the scene.
- Without a mod the block follows FXAA. With anti-aliasing off in the game it is not known which pass writes
  the back buffer.

## 11. Sizes

| Size | What |
|---|---|
| 3840x2160 | depth, depth copy, normals, light, scene colour and copy, tone mapping, VBAO, SMAA; depth of field has two RGBA32F and two RGBA16F |
| 3840 x smaller and smaller x 2160 | the rest of depth of field |
| 1920x1080 | source of bloom; SSGI |
| 960x540 | light shafts, bloom |
| Fixed | shadow maps 2048x2048, light volumes 128x96, grading table 256x16 |

All scene targets have the size of the back buffer, and every scene viewport is the full target. No trace
was made with `ScreenPercentage` under 100. By the static reading the game then draws in a smaller
rectangle in the upper left corner of the same targets (only the game thread's view is centred). Rows 20 to 23
would do that too, with `g_vImageSize`, `SampleOffsets` and `SceneCoordinateScaleBias` for that rectangle, so a
full-size result at the recommended point would not fit them (**likely**). They read the rectangle after that
point, so the plugin puts the full one back there: [dlaa-upscaling.md](dlaa-upscaling.md).

## 12. Other findings

- No deferred command lists, no compute shaders, no UAVs bound, and no calls from other threads. **Confirmed.**
- Textures are used again for other things. The RGBA8 normals become the distortion buffer (A) and then the
  tone mapping target. So the normals are gone at the insert point if there is distortion.
- FXAA runs, and Advanced Configurator then overwrites its result with SSGI and SMAA. Its bloom chain (row 24) is
  never read by a draw in the trace.
- Depth of field runs at full size with RGBA32F in every frame, menu included, also when nothing is visibly
  out of focus. It may cost a good part of what DLSS costs.

## Open questions

1. What do rows 20 to 25 look like with SMAA, SSGI and the game's anti-aliasing off?
2. `ScreenPercentage` under 100: viewports and constants in rows 20 to 23.
3. A camera cut: no data. Use no history when the camera jumps.
4. Cutscenes and full-screen video: do they use the same tone mapping and HUD block?
5. Where in the exe the call before row 20 is. No longer needed: the slots for shader state and drawing do.
6. What is the bloom chain of Advanced Configurator used for?
7. Moving lifts, doors, sky-lines and strong wind: how many rigid draws, and how large is the motion?
8. Is the depth of our own skinned draw equal to the game's? To be tested in the game.

## Next captures

In `bioshock_infinite_dlaa.ini`; the game stands still for some seconds with pictures on. The `pictures_max`
limit is for the whole trace, so raise it to reach the end of the frame.

| Settings | What to do |
|---|---|
| `frames=1`, `pictures=1`, `pictures_max=200` | Any view with SSGI, SMAA and anti-aliasing off |
| `frames=1`, `pictures=1`, `pictures_max=200` | `ScreenPercentage` at 67 |
| `frames=2`, `pictures=0`, `constants_draws=200` | Ride a sky-line or a lift. Not needed before the motion vectors for people work |
