# Camera matrices: where to add jitter and where to read motion

Static reading of the Steam build 26635214 (`TimeDateStamp 6AF67D46`). Parts have since been checked
against frame traces of the running game ([dlaa-frame.md](dlaa-frame.md)); see the list at the end. All addresses are RVAs (image base `0x400000` removed).

Confidence words: **confirmed** = read in the code; **likely** = fits the code and Unreal Engine 3,
but one step is assumed; **guess** = a lead only. Function and field names are Unreal Engine 3
names given by us; the exe has no symbols.

## Summary

**Recommended hook: the FSceneRenderer constructor, RVA `0x4951C0`, acting after the original
returns, and only when it was called from BeginRenderingViewFamily (return address RVA
`0x4A54FB`).**

- The constructor copies every view by value into the renderer. The copies are what the render
  thread uses. The view on the game thread stays as it was, and the HUD, picking, streaming and
  audio use that one.
- At that point the render command is not queued yet, so nothing else reads the copies.
- Patch seven matrices in each copy (table in section 3). Leave the frustum, the view matrix, the
  origin and the view rect alone.
- Read the unjittered matrices for motion vectors from the source view (or from the copy before the
  patch) and keep them in the plugin.
- The engine has its own previous-frame camera matrices and its own reset flag for camera cuts:
  `FViewInfo+0x10A0` bit 2, set in InitViews. After the patch the engine's previous matrices contain
  last frame's jitter, so do not use them for DLSS.
- Depth is normal (0 near, about 0.999 far), cleared to 1.0, with an infinite far plane.
- The weapon uses the same view-projection buffer and depth range as the world. It is separated
  with the stencil buffer.
- The world's depth is overwritten before the foreground group is drawn (RVA `0x5B07A0`, section 5). The
  game makes its own R32_FLOAT copy just before, which stays valid; no copy of ours is needed.
- No previous transform per object or bone was found.

## 1. FSceneView constructor

RVA `0x495B60`, `__thiscall`, 24 stack arguments, `ret 60h`. Object size `0x6D0`. **Confirmed.**

Argument order: family, state, parent view index, parent family, view actor, post-process chain,
post-process settings, (0), drawer, X, Y, SizeX, SizeY (floats), pointer to view matrix, pointer to
projection matrix, background colour, overlay colour, colour scale, hidden primitives, LOD distance
factor, 1, 0, pointer to a vec4, 0. The names of the plain numbers are not known. The last one
selects a variant for the origin of an orthographic view.

Matrices are 4x4 floats for row vectors (`clip = position * M`), stored row by row.

| Offset | Field | Uses the projection? |
|---|---|---|
| `+0x04` | Family | |
| `+0x08` | State (FSceneViewState) | |
| `+0x34..0x40` | X, Y, SizeX, SizeY (float) | |
| `+0x54..0x60` | Render target X, Y, SizeX, SizeY (int) | |
| `+0x70` | View | no |
| `+0xB0` | Projection | is the projection |
| `+0x170` | View without translation | no |
| `+0x1B0` | Translated view-projection | yes |
| `+0x1F0` | Inverse of `+0x1B0` | yes |
| `+0x230` | PreViewTranslation (minus the origin) | no |
| `+0x240` | View-projection | yes |
| `+0x280` | Inverse projection | yes |
| `+0x2C0` | Inverse view | no |
| `+0x300` | Inverse view-projection | yes |
| `+0x340` | Screen to world, for input `(x*w, y*w, w, 1)` | yes |
| `+0x380` | View origin (vec4) | no |
| `+0x390` | View frustum, built from `+0x240` | yes |
| `+0x4B0`, `+0x4C0` | Has a near plane, and the plane | depth terms only |
| `+0x4D0` | Near distance (`-P32/P22`) | depth terms only |
| `+0x4E0` | Device depth to world depth: `P32, P22, 1/P32, P22/P32` | depth terms only |
| `+0x4F0` | ScreenPositionScaleBias | no (rect and buffer size) |
| `+0x500` | LOD distance factor | |

All of these are filled in inside the constructor, so its arguments decide every derived matrix.

The view matrix in CalcSceneView is translation by minus the origin, then the inverse camera
rotation, then the swap of axes.

The copy constructor is RVA `0x495600` and copies the fields without recalculating them.

## 2. Callers, and how to find the main view

Direct calls to the constructor (**confirmed**; the names of the callers are likely):

| Call at | Caller | What |
|---|---|---|
| `0x3E4336` | `0x3E38E0` | CalcSceneView, the player's camera |
| `0x3EA270` | `0x3EA040` | A 1x1 dummy view in UGameViewportClient::Draw, State = 0 |
| `0x3E60E4` | `0x3E5E50` | 2D scene capture |
| `0x3E6F57` | `0x3E6C20` | Reflection capture |
| `0x3E7713` | `0x3E70B0` | Cube capture |
| `0x4982F1` | `0x498240` | FViewInfo constructor with full arguments (hit masks and one unknown user) |
| `0x513F81` | `0x513E50` | Makes a view again for a parent family |
| `0x594901` | `0x5946B0` | Helper for local passes, probably shadows |

CalcSceneView is also called outside the main draw: for a viewport update without drawing
(`0x38D34A`), for the tiled screenshot (`0x3A680D`), and to turn a screen point into a world ray
(`0x3E9BAC`). A hook on CalcSceneView must therefore not count calls as frames.

**How to recognise the main view.** State alone is not enough, because a scene capture can have
one. BeginRenderingViewFamily (RVA `0x4A5480`, `cdecl (canvas, family)`) is called from only two
places, both in Draw: the dummy view (`0x3EA2CB`) and the player's views (`0x3EA7A4`). Captures make
their renderer without it. So the test is:

1. the FSceneRenderer constructor returns to RVA `0x4A54FB` (the branch where the family has a
   scene), and
2. `view+0x08` (State) is not 0.

## 3. Where to add the jitter

### Recommended: patch the copies in the renderer

FSceneRenderer constructor, RVA `0x4951C0`, `__thiscall (family, canvas transform, x)`, `ret 0Ch`
(**confirmed**). It runs on the game thread.

| Renderer offset | Field |
|---|---|
| `+0x00` | Scene |
| `+0x04` | Its own copy of the family |
| `+0x14` | Render target |
| `+0x50` | Pointer to the FViewInfo array |
| `+0x54` | Number of views |
| `+0xB0`, `+0xB4` | Family width and height |

Each FViewInfo is `0x11A0` bytes and starts with the FSceneView fields of section 1.

For a jitter of `(dx, dy)` pixels: `jx = 2*dx/SizeX`, `jy = -2*dy/SizeY`, with the view rect size.
The signs that DLSS expects must be tested. The perspective projection here has `clip.w = view z`.

| Field | Change |
|---|---|
| `+0xB0` Projection | `P[2][0] += jx`, `P[2][1] += jy` |
| `+0x1B0`, `+0x240` | column 0 `+= jx *` column 3; column 1 `+= jy *` column 3 |
| `+0x1F0`, `+0x280`, `+0x300` | row 3 `-= jx *` row 0 `+ jy *` row 1 |
| `+0x340` | row 2 `-= jx *` row 0 `+ jy *` row 1 |

In the last two rows both products are subtracted. The formulas were checked with random camera
rotations against a full recalculation outside the game, and they match.

Leave alone: `+0x70`, `+0x170`, `+0x230`, `+0x2C0`, `+0x380`, `+0x390`, `+0x4B0..0x4E0`, `+0x4F0`.

### Compared with the other places

| Place | Good | Bad |
|---|---|---|
| Arguments of the FSceneView constructor | One small change; every derived field agrees | Also moves the HUD projection, picking and the frustum; has to pick out the right caller |
| **Finished copies in the renderer** | Only rendering sees it; once per main frame | Seven matrices to patch |
| RHISetViewParameters (`0x652620`) | Close to the GPU | Misses the inverse matrices that are set as shader parameters, so lights and depth would not agree |

### Uses that should not see the jitter

- **HUD, picking, streaming, audio:** they use the game-thread view, which is not changed
  (**confirmed** for the canvas, the screen-to-world call and streaming).
- **Frustum culling:** `+0x390` is not patched. The error would be under a pixel anyway.
- **Projecting points to the screen on the render thread:** several functions read `+0x240` from the
  copy (`0x4C6150`, `0x4E4250`, `0x4E9660`, `0x4E9790`, `0x4EBC20`, `0x50C1C0`). They will see the
  jitter. That is right for light rectangles; a lens flare or light shaft may move by less than a
  pixel.
- **Shadow cascade fitting: not found.** Its input is not identified. If shadow edges shimmer with
  jitter on, look here first. The shadow functions `0x58F900` and `0x5914E0` pass `+0x240` to the
  GPU, which must have the jitter.

## 4. How the matrices reach the GPU

The view is copied **by value** (**confirmed**):

1. Draw calls CalcSceneView, which makes an FSceneView on the game thread.
2. BeginRenderingViewFamily makes the FSceneRenderer. Its constructor calls the FViewInfo copy
   constructor (RVA `0x497AC0`, one caller, `0x495334`) for each view.
3. It queues the command `0x4D0750`, which runs FSceneRenderer::Render (`0x4CA120`).
4. Render calls InitViews (`0x4C12F0`), then the passes.

The D3D11 renderer is an object with a function table at RVA `0xF6B7DC`; the pointer to the object is
at RVA `0x131596C`. (The table at `0xF0A240` belongs to the null renderer.)

**RHISetViewParameters** is slot `+0x1AC`, RVA `0x652620`, `__thiscall (view, translated
view-projection, view origin)`, `ret 0Ch`. About 30 places call it. All pass `view+0x1B0` and
`view+0x380`, except two shadow calls that pass `view+0x240` and one that uses a local view.

| Buffer | Size | Content |
|---|---|---|
| VS slot 1 | `0x50` | `0x00` view-projection; `0x40` PreViewTranslation.xyz and ViewOrigin.w |
| PS slot 2 | `0x50` | `0x00` ScreenPositionScaleBias; `0x10` device depth to world depth (`view+0x4E0`); `0x20`, `0x30` (0,0,0,1); `0x40` a 1.0 or 0.0 flag |
| HS slot 4 | `0x20` | constants |
| DS slot 5 | `0x50` | view-projection, origin and PreViewTranslation |

The inverse matrices are not in these buffers. They are set as ordinary shader parameters:

- `+0x340` by `0x4E5380`, likely for deferred lights and shadows. (In the traces: `ScreenToTranslatedWorldMatrix`
  for lights and shadow projection, `ScreenToWorld` for fog and light shafts.)
- `+0x1F0` by `0x4E3DB0` and `0x5EC6E0`, and by the motion blur setters.
- `+0x300` for the camera directions of sprites and particles (`0x51E630`, `0x51ECD0`, `0x55C1A0`,
  `0x55C9D0`, `0x5608A0`).

## 5. Weapon and arms (foreground pass)

**No separate projection, FOV or depth range was found in the renderer.**

- Render loops over four depth groups and skips groups 0 and 3 in the main loop. Group 1 is the
  world and group 2 the foreground. The loop skips nothing for a separate matrix: each pass sets
  `view+0x1B0` (**confirmed**).
- The pre-pass (`0x4CE0A0`) handles the world group like this (**confirmed**): it draws group 2 first
  with a stencil state that always passes and writes `0x80`, then group 1 with a stencil test "not
  equal `0x80`". So the weapon covers the world through the stencil buffer, and its own real depth is
  in the shared depth buffer.
- The viewport calls in these passes use depth range 0 to 1.
- **The world's depth is wiped before the foreground group.** When the loop reaches group 2, its
  pre-pass calls `0x5B07A0`. That draws a large quad with depth write on, compare ALWAYS and the
  stencil test "not equal `0x80`" (**confirmed**), so every pixel that is not weapon gets a new
  depth, **likely** 1.0 (far). After this the depth buffer has only the weapon in it.

**DLSS and the motion vectors must therefore use depth from before `0x5B07A0`** (called at RVA `0x4CE14F`
and `0x4CE15B`). The traces show that the game has it already: after translucency, just before this quad, it
copies the depth buffer to an R32_FLOAT texture and does not write to that again in the frame. A hook here is
not needed.

This is good for DLSS: the weapon gets the same jitter and has usable depth. But camera motion
vectors are wrong for the weapon, because it follows the camera. Stencil bit `0x80` marks those pixels: it
is cleared after the pre-pass, but the base pass sets it again, and it then stays until post-processing.

A weapon FOV may still be applied through the object's own transform. No such code was found, but
the search was short.

## 6. ScreenPercentage

| What | RVA |
|---|---|
| `ScreenPercentage` (float) | `0x13191F0` |
| `UpscaleScreenPercentage` (int) | `0x13191F4` |
| A field that turns the scaling off when it is not 0 | `0x131929C` |
| Function that scales the rect | `0x36C5C0` |
| Function that gives the full rect back | `0x374480` |
| "Upscale is on" test | `0x365FC0` |

- It is read at runtime, in every CalcSceneView (**confirmed**).
- It scales the **view rect**, limited to 0..1 of the full size. The smaller rect is centred in the **game
  thread's** view only: the renderer's constructor subtracts the smallest position of all views
  (`0x4953A9`), so the picture is drawn from **0,0**, in the upper left corner. The targets keep their full
  size (**confirmed**). Values above 100 have no effect.
- With `UpscaleScreenPercentage` on, the last post-process step is sent to another target than the
  back buffer (`0x369B69` and similar places). At the end of Render, `0x4B6A90` runs for each view
  and draws the picture to the full rect through `0x489790` or `0x489D90` (**confirmed** that these
  ask for the full rect; **likely** that this is the whole upscale pass).
- The class `FUpscalePixelShader` is registered, but no other code refers to its type object. It
  looks unused.
- Draw uses the full rect for the canvas, so the HUD should keep its full size (**likely**).

So this setting can give DLSS a lower render resolution, with the upper left corner of a full-size target as
input. The plugin does not use it: it makes only the renderer's copy of the view smaller
([dlaa-upscaling.md](dlaa-upscaling.md)).

## 7. Depth

**Normal depth, not reversed; infinite far plane** (**confirmed**).

The projection builder is RVA `0x392F00`:

| Element | Value |
|---|---|
| `P[0][0]` | `1 / tan(horizontal FOV / 2)`, after the widening for the aspect ratio |
| `P[1][1]` | the same with the aspect ratio |
| `P[2][2]` | 0.999 |
| `P[2][3]` | 1 |
| `P[3][2]` | `-0.999 * near` |
| `P[3][3]` | 0 |

- Device depth is `0.999 * (1 - near/z)`: 0 at the near plane, towards 0.999 far away.
- There are no off-centre terms, so the jitter is the only thing in `P[2][0]` and `P[2][1]`.
- The near plane is 10 units by default (getter `0x392690`, hooked by `src/near_plane.c`).
  Read `view+0x4D0` for the value in use.
- The pre-pass clears depth to 1.0 and stencil to 0, then writes depth with compare value 1. The
  D3D11 code translates that to 4, which is `D3D11_COMPARISON_LESS_EQUAL`.
- The engine has a flag for inverted depth at RVA `0x13182EC`. No code that writes it was found, so
  it is likely always off.

For DLSS: do not set the inverted depth flag.

## 8. Camera cuts

InitViews (RVA `0x4C12F0`) decides itself whether the previous camera can be used (**confirmed**). It
sets `FViewInfo+0x10A0 |= 2` and makes the previous matrices equal to the current ones when:

- time went backwards, or the view was never rendered before,
- the view was not rendered for longer than a limit (engine object `+0x24C`),
- the camera turned more than a limit in degrees (`+0x244`), or
- the camera moved further than a limit (`+0x248`).

The engine object pointer is at RVA `0x131E1E4`.

No explicit camera cut input was seen in that function, and no name like `CameraCut` is in the
exe's strings.

The flag is set on the render thread, after the recommended hook. The plugin can either read the
flag after InitViews, or do the same test itself in the hook from the origin and view matrix. The
second is simpler. Also reset when the view rect changes and when State is another pointer.

## 9. Data from the previous frame

**Camera: yes** (**confirmed**). It is kept in FSceneViewState and copied to the view in InitViews.

| FViewInfo offset | Field |
|---|---|
| `+0x10A0` | Flags; bit 2 = previous camera reset |
| `+0x10B0` | Previous view-projection |
| `+0x10F0` | Previous translated view-projection |
| `+0x1130` | Previous view origin |

| State offset | Field |
|---|---|
| `+0xB0`, `+0xF0` | Projection: latest, previous |
| `+0x130`, `+0x170` | View: latest, previous |
| `+0x1B0`, `+0x1BC` | Origin: latest, previous |
| `+0x1C8` | Last render time |

The state gets its projection from the FViewInfo, so it holds the jittered one after the patch. The
difference is under a pixel. It reaches the game's motion blur, which reads `+0x10F0` and `+0x1130`
in seven shader setters (`0x2AD990`, `0x2AE4D0`, `0x2AF010`, `0x2AFB50`, `0x2B0690`, `0x2B11D0`,
`0x2B1D10`, chosen in `0x2EFAC0`). These setters use the current inverse matrix and the previous
camera, so the blur is made from depth and camera movement. **Likely** TMotionBlur shaders. No such pass
ran in the traces, not even with the camera turning.

**Objects and bones: none found.** What was searched: ASCII and UTF-16 strings for velocity,
previous and motion blur names, and all code that reads the previous-camera fields. The only
velocity name is `FRadialBlurVelocityPixelShader`, whose use was not studied. A previous transform
without a name could still exist, but nothing points to one.

Moving characters will therefore need another source of motion, or they will rely on DLSS alone.

## Original bytes

The five functions with the same start have a stack frame that aligns itself; check them by address.

| RVA | Function | First 16 bytes |
|---|---|---|
| `0x4951C0` | FSceneRenderer constructor (**recommended**) | `53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04` |
| `0x497AC0` | FViewInfo copy constructor | `55 8B EC 6A FF 68 [A7 17 27 01] 64 A1 00 00 00 00` |
| `0x495B60` | FSceneView constructor | `53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04` |
| `0x3E38E0` | CalcSceneView | `53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04` |
| `0x4A5480` | BeginRenderingViewFamily | `55 8B EC 6A FF 68 [84 23 27 01] 64 A1 00 00 00 00` |
| `0x4C12F0` | InitViews | `53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04` |
| `0x4CA120` | FSceneRenderer::Render | `55 8B EC 6A FF 68 [6E 3B 27 01] 64 A1 00 00 00 00` |
| `0x5B07A0` | Depth wipe before the foreground group | `53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04` |
| `0x652620` | RHISetViewParameters (D3D11) | `55 8B EC 83 E4 F0 81 EC D8 00 00 00 8B 45 10 56` |
| `0x392F00` | Projection builder | `55 8B EC 83 E4 F0 83 EC 48 56 8B F1 57 8B 06 8B` |
| `0x36C5C0` | ScreenPercentage rect | `51 F3 0F 10 05 [F0 91 71 01] F3 0F 10 0D [C4 D2 2F 01]` |

Bytes in brackets are absolute addresses. Windows changes them when the exe is loaded at another
base, so compare them after adding `g_base - 0x400000`, or skip them.

At `0x4951C0` the first three instructions are 6 bytes and have no relative addresses, so a 5-byte
jump fits.

## What the plugin does with it

`dlaa/game/camera.c` acts after the call at `0x4A54F6`, not with a jump in the constructor: one caller, four bytes. It
patches the seven matrices in the table of section 3, and takes the frame's view from RHISetViewParameters by address and
matrix bytes. The motion vectors use its own copies from before the patch. It reads the cut flag at that moment.

## To confirm at runtime

Checked with the traces of 2026-12-22 ([dlaa-frame.md](dlaa-frame.md)):

- [ ] 1. The FSceneRenderer constructor returns to `0x4A54FB` once per frame in play, with State not 0.
  Check menus, loading screens and cutscenes too. (The traces do not show calls in the exe.)
- [x] 2. VS slot 1 has the translated view-projection in all world passes, one matrix per frame, each
  register a row for row vectors. Still open: that it is `FViewInfo+0x1B0` and changes with the jitter.
- [x] 3. The weapon's draws use that same matrix and a viewport depth range of 0 to 1.
- [x] 4. Stencil bit `0x80` marks the weapon until post-processing (set again in the base pass), and the
  large quad runs in every frame. Still open: the depth it writes.
- [x] 5. Depth is cleared to 1.0 and the compare function is LESS_EQUAL. PS slot 2 has
  `(-19.98, 0.999, -0.05005, -0.05)` at `0x10`, which fits `P32, P22, 1/P32, P22/P32` with near plane 20.
- [ ] 6. `+0x10A0` bit 2 is set after a load, a teleport and a cutscene cut, and not in normal play.
- [ ] 7. `+0x10B0` equals the last frame's `+0x240`.
- [ ] 8. With `ScreenPercentage` under 100: the size and offset of the viewport, unchanged target size, and
  a HUD at full size.
- [ ] 9. Shadows, light shafts and lens flares are steady with jitter on. This also covers the missing
  answer about cascade fitting.
- [ ] 10. The optional interface at RVA `0x1320558`, which can change the matrices in CalcSceneView, is not
  active. The recommended hook comes after it in any case.
