# DLSS Quality: a smaller scene, a full-size picture

How the game can draw its scene at 2560x1440 and still give a 3840x2160 picture with a sharp HUD. Read from
the code of Steam build 26635214 and from the frame traces in [dlaa-frame.md](dlaa-frame.md) ("row" = its
table of passes). Matrices and view offsets: [dlaa-view-matrices.md](dlaa-view-matrices.md). All addresses are
RVAs. Built in `dlaa/game` and tested in the stand-in; no frame of the real game has been drawn this way yet.

**Confirmed** = read in the code or in a trace; **likely** = one step is assumed; **not known** = to be tested.

## Summary and recommendation

**Leave `ScreenPercentage` at 100. Make only the renderer's own copy of the view smaller, and put it back at our
insert point.**

1. Game thread, where `camera.c` already adds the jitter (after the renderer's constructor): write the
   rectangle 0,0 2560x1440 into the renderer's view. Rows 1 to 19 then draw in the top left corner of the
   full-size targets.
2. Drawing thread, at the present insert point (before the first draw with `554103251cc8923d`): DLSS makes
   3840x2160 out of that corner, into the scene colour copy. The depth copy and the light shafts are stretched
   to full size.
3. Same place: write the full rectangle back into the view. Rows 20 to 27 read it after that point
   (**confirmed** for bloom, depth of field and tone mapping), so they work as they do today.
4. A texture bias of about -0.58 from the start of the scene to the insert point.

The game's own scaling is never "on", so the HUD, menus, picking, reflections and scene captures do not
change, the game's own upscale does not run, and no game setting or restart is needed.

The main risk is step 1: whether every pass before the insert point respects the rectangle. The game has the
same rectangle in its own `ScreenPercentage` feature, so it should (**likely**). Section 5 has a small test
without DLSS that shows it.

## 1. What `ScreenPercentage` does

| Fact | Where | |
|---|---|---|
| Size = size * percent / 100, cut to a whole number, at least 1. 66.67 gives 2560x1440; 66.66 gives 2559x1439 | `0x36C5C0` | confirmed |
| Position = half of what was cut off: 640,360 in the **game thread's** view | `0x36C5C0` | confirmed |
| The renderer subtracts the smallest position of all views, so its rectangle starts at **0,0** | `0x4953A9` to `0x4955B3` | confirmed |
| Only player views: one caller, in CalcSceneView. Reflections and scene captures make their view without it | `0x3E3F2D` | confirmed |
| Read again every frame, so a plugin could change it while playing. No code writes the value directly | `0x13191F0` | confirmed |
| Skipped while the setting at `0x131929C` is not 0 | `0x36C5C0` | confirmed |
| The HUD gets the full rectangle by the inverse sum | `0x374480`, called at `0x3EADC0` | confirmed |
| "The game's scaling is on": `UpscaleScreenPercentage`, under 100, `0x131929C` is 0. Turns on the upscale at the end | `0x365FC0`, `0x4B6A90` | confirmed |

**This corrects two documents:** section 6 of `dlaa-view-matrices.md` and section 11 of `dlaa-frame.md` say that
the smaller rectangle is centred. That is true for the game thread only.

### The view with 2560x1440

| View offset | What | Full | Small |
|---|---|---|---|
| `+0x34`, `+0x38` | X, Y (float) | 0, 0 | 0, 0 |
| `+0x3C`, `+0x40` | width, height (float) | 3840, 2160 | 2560, 1440 |
| `+0x54`, `+0x58` | X, Y (int) | 0, 0 | 0, 0 |
| `+0x5C`, `+0x60` | width, height (int) | 3840, 2160 | 2560, 1440 |
| `+0x4F0` | ScreenPositionScaleBias (4 floats) | 0.5, -0.5, 0.5, 0.5 | 0.3333, -0.3333, 0.3333, 0.3333 |

The renderer itself has the size of all its views at `+0xB0` and `+0xB4` (int). It is the rectangle for copies of
colour and depth before the insert point (`0x4CAD11`, `0x4CAF30`, `0x4CC9F5`, `0x4CD123`, `0x4CFB1C`). Give it
2560, 1440 too, so that everything is as the game's own feature makes it.

With W, H the rectangle and BW, BH the target: `+0x4F0` = W/BW/2, -H/BH/2, H/BH/2, W/BW/2. The bias the code adds
is 0 in Direct3D 11.

- **Projection and all matrices stay the same**: they do not hold the rectangle, and the shape is still 16:9
  (**confirmed**).
- **Jitter** in clip space becomes `2*dx/2560` and `2*dy/1440`.
- Texture streaming uses the game thread's view, which stays full size (**confirmed**; `0x4A189A` is streaming for scene
  captures). Meshes go by distance. Characters and shadow maps go by pixels, see section 2.

## 2. Passes after the insert point

"Rectangle" is the view's, read after our insert point in all cases marked confirmed.

| Row | Pass | Code | Reads | What it needs |
|---|---|---|---|---|
| 20 | Half-size picture for bloom | `0x4AE310` | whole colour and depth copy, **no rectangle** (confirmed) | full-size colour and depth |
| 21 | Depth of field | `0x2F0090` | whole textures by pixel number; sizes from the targets (confirmed in the traces, likely in the code) | full-size colour and depth |
| 22 | Bloom gather and blur | `0x2EFAC0`, `0x4B9850` | half-size picture; position and size of the rectangle / 4 (confirmed) | rectangle back to full |
| 23 | Tone mapping | `0x3698F0`, `0x36A500` | colour, bloom, light shafts; quad and texture positions from the rectangle (confirmed) | rectangle back; light shafts at full scale |
| 24, 26 | Bloom, SSGI, SMAA of Advanced Configurator | the mod | whole textures; SSGI also the depth copy | full-size colour and depth |
| 25 | FXAA | `0x2EEE80` (likely) | tone-mapped picture, rectangle | rectangle back |
| 27 | HUD | | nothing of this | nothing |

A third version of the post-process function, `0x2EF2C0`, reads the rectangle **before** its bloom source
(`0x2EF323`, its call of `0x4AE310` returns to `0x2EF379`). It is only named in a table at `0xF05ABC`. None of
its use is seen in the traces as far as is known; if it runs, the width of its bloom is wrong. The plugin looks
for that return address on the stack and then stops drawing small.

**Three things have to be full size before the first draw goes on:**

1. **Scene colour copy** (RGBA16F): the DLSS result.
2. **Depth copy** (R32F, 3840x2160): the corner stretched by nearest pixel. Never blend depth. The game writes it
   again every frame, so it can be overwritten (**confirmed**).
3. **Light shafts** (RGBA16, 960x540). `0x4CCAA0` draws them in rectangle / 4 = 640x360 (**confirmed**), but tone
   mapping reads the full 960x540 once the rectangle is back. Stretch 640x360 to 960x540, smoothly. Only when the
   bound texture is 960x540: without shafts it is 1x1. It is not bound yet at the insert point; it is known at the
   tone mapping draw (`4ab9826300c38429`, texture 4), so do it there.

Each is drawn to a texture of our own first, then copied over the game's.

**And the depth has to be small again after tone mapping** (confirmed in a trace of the real game in Quality). Advanced
Configurator's SSGI draws later, inside the anti-aliasing pass. Its constants hold both the small rectangle
(0,0 2560x1440, which it takes from the game) and the full one, so it reads the depth in the corner. With the stretched
depth there it saw everything 1.5 times too large and lit a faint ghost of it: two thin arcs of light in the air, the
sides of an archway. No draw of the game reads the depth after tone mapping in any of the traces, so the corner is kept before
the stretch and copied back at the tone mapping draw (`small_scene_depth_back`).

**Distortion needs its own shader** (found 2026-12-23 while looking for the fault of the sniper rifle's lens, below). The
game's last step, pixel shader `318c5000c6939479`, moves the scene by `(rg - ba) * 0.25` of the whole texture. With the
scene in a corner that is full / small times too far, 1.5 in Quality. `SceneColorRect` (0, 0, 0.667, 0.667 in Quality) only
limits where it reads. While the scene is small the plugin binds `distort` in `small_scene.hlsl` instead, the same with the
size of that rectangle in it. What is left: the shaders that collect the distortion test the depth at a place that is
still too far away by the same factor, which can only show at the edge of something in front.

**So do some 140 materials of the game.** The first that was seen is the lens of the sniper rifle (pixel shader
`a2a2c028b64e6537`): a quad in front of the camera that reads the scene at `normal * 0.08` of the whole texture beside its
place, so it bulged 1.5 times too much in Quality. A search of all 1396 packages (2026-12-23) found 192 different SM5
pixel shaders that read `SceneColorTexture` and use `ScreenPositionScaleBias`; 73 of them read `SceneDepthTexture` too.
All get their place from that constant, the first of `PSOffsetConstants`, and read with `sample` or `sample_l`.

Two of the game's 363 global shaders name the scene and that constant too, `d099161a8b92acee` (the light
shafts) and `56025b8a88cf380b`. They do not use the constant, their place comes from the vertex shader and is right already. The
first build changed the former as well, and the light shafts shone from the wrong place in the main menu. So a shader is only
changed when it is marked as using the constant.

`corner_shader.c` changes the bytecode of such a shader when it is first bound while the scene is small: the constant is
scaled up to full size in a new register, the shader works everything out as at full size, and only the place of each
read of colour or depth is scaled down and kept inside the corner. So distances that come from constants or textures,
and patterns that are looked up by the place on the screen, are right as well. The checksum is worked out again. If
anything is not as expected, the game's shader stays and the log says so. `[dlaa] materials=0` turns it off.

**Wider since the review of the same day.** Materials that do not read the scene can use the place on the screen too: for a
scrolling pattern, or for a reflection that was drawn from another place (the wash basin in the lighthouse, water in
Rapture at the end). In a corner that picture is 1.5 times too large and displaced. So the rule is now what a
shader does with the place, not which texture it names: if the constant goes straight into a read of a texture of the
screen's size, the shader is right and left alone; everything else is changed. The textures of the screen's size are listed in
`corner_shader.c`; one that is missing there would be read in the wrong place.

How it was checked: `dlaa/tests/material_compare.c` draws materials in software (WARP) with made-up inputs, with a full-size
scene and with the corner, and compares, also those that are left alone. Of 7883 SM5 materials of the game and its add-ons
that name the constant, 952 do not use it, 5803 are left alone and 1128 are changed; none differs by more than 0.3 %
(0.22 % at most, at the edge of the picture). In the game only the rifle's lens has been looked at.

**Light shafts need another vertex shader** (found 2026-12-23: in the main menu they were gone in Quality). The first pass,
vertex shader `7a03fde08a95596b` with pixel shader `d099161a8b92acee`, draws a quad in the corner of the quarter-size target
with the viewport of the whole target (`0x4CCAA0`), but takes the direction into the world (`ScreenToWorld`) from the
vertex's place in that target. In Quality the scene's right edge got the direction for 0.33 instead of 1. The pixel shader
masks by the distance between that point in the world and the light, so nearly everything was masked away. The plugin binds
`rays` in `small_scene.hlsl` instead, with the place in the scene. The blur passes are right: the game works out their
constants (`0x4E4250`) from the rectangle. From the code and in software; seen in the game on 2026-12-23.

**Shadow maps of characters and things** (found 2026-12-23 in two traces from the same spot): the game picks their size, and how
far away they fade, from the thing's size in pixels times `ShadowTexelsPerPixel` (`0x131921C`; four reads, at `0x59FB12`,
`0x5A0654`, `0x5A1122` and `0x5ACE32`). In Quality the same mesh got 128x128 instead of 256x128. `shadow_size.c` points the four
reads at a copy that is multiplied by full / small. The setting itself is not written, since the game saves its settings and it would
grow with every start. `[dlaa] shadows=0` turns it off (the file is `pixel_size.c` now, with the next one).

**Characters far away** (found 2026-12-23 in the code): `0x44F360` works out size in pixels / 320 for each character, and the game
decides from it how often one that stands still is animated (every third frame at 0.21 and below), whether the face moves
(0.06, 0.15) and blinks (0.45), and the level of detail (not on Ultra). In Quality all of it began at 2/3 of the distance. The one
instruction that reads the 320 (`0x44F3D2`, number at `0xF417E8`) is pointed at a copy, 320 * small / full. Not seen in
the game. `[dlaa] detail=0` turns it off.

**The small depth goes back after the tone mapping draw**, not before it: Advanced Configurator can replace that shader with one
that reads the depth (`CleanDepthOfField`). The game's second tone mapping shader, `4166f71cb97bbdc7`, is known now as well; it
is in none of the traces.

**The static of tears** (all modes, `tear_static.c`). The game multiplies the colour of a thing from a tear by
`(texture(place * 5 + a jump) - 0.5) * 2 + 1`, new in every frame, and DLSS smooths that away. All 480 shaders that do so are known by
that piece of code; no other of the 7883 materials has it. Such a draw into the scene gets a copy of its shader with the 2 set
to 0, so DLSS sees a clean surface. The same draw goes twice more into a texture of the plugin's own, with the static added and
without it subtracted, only where the depth is equal. What is left is what the static does, however strong the game's constants make
it, and is added to the picture after DLSS and sharpening. In software: in DLAA the finished picture is the game's own to 0.001; in
Quality 86 % of the contrast is left. It is off until a frame has come by the insert point, or the static would be lost. The texture
is 66 MB on the card at 3840x2160, from the first tear on. Fog or
smoke in front of the thing does not weaken its static. `[dlaa] tears=0` turns it off.
Seen in the game by the owner on 2026-12-23, in Quality.

**Translucent ones** (the same file, 2026-12-29). A tear that is not open yet, what is seen in it and the beam have the same static as
`noise(place * 5 + a jump) * A + B`, with A from 1.4 to 3.8, and are mixed with the scene by their alpha. The clean shader gets 0 for A and
B + A / 2 for B. The two draws into the plugin's texture are weighed with the alpha, so what is left is again just what the static
does. They keep the game's own depth test, because such a draw leaves no depth to compare with. When there is static in the
texture already, one more draw before them weakens it by the alpha, as the game's draw does with the picture. Without it two layers on
top of each other had 142 % of the static.

- **Which shaders:** 45 of 15652 in 19 materials, among them `TearHintB_MAT` (72 packages), `Unsubstantiated_mat` (68), `UnsubstantiatedFocused_mat`,
  `TearBeam_MAT`, the large and quest tears, and a few others with the same static, such as `InterrogationJitter_MAT`. The code follows
  what the static reaches: if that is the alpha or a decision, the shader is left alone.
- **Left alone:** `Tear_Unstable_mat` (80 packages), whose alpha has the static too. What it does then depends on what is behind.
- **In software** (`dlaa-hint`, `dlaa-hint-quality`, `dlaa-hint-twice`, `dlaa-hint-unstable`): exact in DLAA, 85 % of the contrast in Quality; the same on the card.
- In the game (2026-12-29, 38 minutes, by the owner): nothing looked wrong, the frame time stayed the same. By the log
  `UnsubstantiatedFocused_mat` was drawn this way. `TearHintB_MAT` and the beam were not met, and DLSS on and off were not compared on a tear.

**The dust in light shafts** (all modes, `shaft_dust.c`). It is no particles. The shaft is a mesh, added to the scene (blend 1, 1)
without writing depth. Its shader adds a mist and two layers of a 128 x 128 picture of dust, tiled 30 x 55 and 20 x 32 times, which
slide at their own speeds. Without depth its pixels have the motion of the wall behind, and two layers cannot share one vector.

A test on the card (2026-12-29, model K, exposure scale 0.1, a made-up wall, grains as large and bright as in a trace of the game, 0.3 and
1 pixel a frame; the real speed is not known) shows how much of the grains' contrast is left:

| | DLAA | Quality |
|---|---|---|
| As it was, with the motion of the wall | 41 to 44 % | 27 to 32 % |
| With the right vectors | 92 to 101 %, but a tail and up to 1.5 times the light | 85 to 96 %, a longer tail |
| Kept out of DLSS and added after it | 95 %, no tail | 82 %, no tail |

So the game's draw gets a copy of its shader without the dust, and DLSS sees the mist alone. The same draw goes once more, with the dust
alone, into a texture of the plugin's own, which is added after DLSS and sharpening. That draw covers the full size in every mode,
shifted back by the jitter and without the texture bias, so the dust is as with DLSS off; the last line of the table was at the
small size, with jitter. It has no depth buffer, but the shader reads the scene's depth and fades to nothing before it reaches it.

- **Which shaders:** `add D, D, E`, `mul D, D, constant`, and `mad X, mist, mist, D` at most 8 instructions later. That is so in 3 of 15652
  shaders with parameters in the packages: `c6fd7cc9649560d3` (`MasterAdditiveTemplate_MAT`, in 104 packages), `c869013269754151` and
  `d35661d2d65a1afd` (one level each). The three other shaders of that material have the mist alone. The `mad` becomes a `mul` or a `mov`.
  A colour is added after it, in both parts then. It is 0 in the traces of the first shader; for the third it is not known.
- **In software** (`dlaa-dust`, `dlaa-dust-quality`): the finished picture is the game's own dust at full size to the precision of the
  texture (R11G11B10, 33 MB on the card at 3840x2160), and there is none where something stands in front. The same on the card.
- **Not covered:** smoke, glass or fog drawn after the shaft no longer weakens its dust. The game keeps its shafts off the weapon by the
  stencil; here only the depth does, so faint dust may show on it inside a shaft.
- Seen in the game by the owner on 2026-12-29, in Quality: the dust looks right. 7878 shafts in a minute at a steady 71 frames a second.
- `[dlaa] dust=0` turns it off.

**The game's own ambient occlusion**, for players without Advanced Configurator's VBAO. HDAO (compute shaders `f16641f4b22e2d04`
and `51d074f41d0be508`, Very High and Ultra) works out where a pixel is in the view with `place * 2 - 1` for the whole target, so
in a corner the middle of the view was in the wrong place. The plugin replaces the 2 with 2 * full / small (`corner_shader.c`) and
binds that shader when the game runs it (renderer slot `+0x44`, `0x646C10`). In software, with a made-up room, 3 % of the pixels
were off by more than 0.05 before and none after, against a target of the scene's own size. `[dlaa] occlusion=0` turns it
off. Not seen in the game.

**How far ambient occlusion looks.** The player saw wider and darker corners in Quality than with DLSS off, with VBAO and with the game's own.
That comparison above could not show it: its reference was a small target, where the same number of pixels is looked at. Against a
picture of the full size, cells of 24 x 24 pixels averaged, 1920x1080 and 1280x720, in software with a made-up room:

| Darkening, full size = 100 % | The game's shader in the corner | Changed |
|---|---|---|
| HDAO, two shaders | 174 and 171 % (Performance 235 and 229 %) | 96 % (Performance 91 %) |
| SSAO `a04b6537435551d5` (High and lower) | 123 % (Performance 135 %) | 97 % |

- HDAO looks 2 to 10 *pixels* away, `sine * a whole number`, 19 and 21 times in the two shaders. The numbers become smaller by small / full,
  plus half of what the cut to whole pixels takes away.
- SSAO looks away by parts of the whole texture, in directions `noise * 2 - 1`. Those become shorter; the depth it compares with stays.
  At the right and bottom edge it can still read outside the corner (one cell of 3354 was off by 0.25).
- **VBAO of Advanced Configurator** has the same fault. It looks 60 units away, but at most 10 % of the height of the depth *texture*
  (`aoParams.w`; version 0.1.38, code at `0x5E7A0` to `0x5E7BC`, the 0.1 at `0x19A614`). In Quality that is 216 pixels of 1440 instead of 144. The limit
  counts for all that is nearer than about 600 units, so most of what one stands beside. The view's height instead of the texture's would be right.
  `configurator.c` makes the 0.1 smaller by small / full while the scene is small. Shown by reading the mod's shader and code and by a
  stand-in for the mod. The owner compared DLSS on and off in the game on 2026-12-23 and found no difference left, with VBAO and with the
  game's own, which was SSAO there (by the log). HDAO has not been seen in the game. Its contact shadows are drawn in the same step and were not looked at.

**Looked at and right** (review of 2026-12-23): level of detail and draw distance of static meshes, decals and particles go by
distance, not pixels. Texture streaming uses the game thread's full-size view; `0x4A189A` is streaming for scene captures. Lights and
distortion that fade by size do so too early, but only below Very High and only when tiny.

## 3. Choices

| | (a) `ScreenPercentage` 66.67, rectangle restored at the insert point | (b) DLSS after tone mapping, instead of `0x4B6A90` | **(c) Only the renderer's view** |
|---|---|---|---|
| Input for DLSS | linear HDR | 8 bits, graded | linear HDR |
| Bloom, depth of field | from the finished picture | from the picture with jitter and noise | from the finished picture |
| Game's own upscale | on; must be stopped or it stretches a full picture again | replaced | never on |
| Where tone mapping draws | a texture, not the back buffer path (`0x365FC0` is true) | same | as today |
| HUD, picking | through the game's inverse sum | same | untouched |
| Switching | a value the game thread reads in several places in one frame | same | one place per frame, ours |
| New hooks | one or more | one, and finding depth and motion again | none for the picture; the bias needs a small patch |

**(c) is recommended.** (a) with one change is not enough: the test at `0x365FC0` also decides the path in
post-processing and the last copy. (b) stays as the way out if passes before the insert point turn out fine
and bloom or depth of field do not.

### Risks of (c)

| Risk | How likely | What to do |
|---|---|---|
| A pass before the insert point ignores the rectangle | low; most read it or `+0xB0` | first small step, section 5 |
| **A frame without a DLSS result** (time limit, helper gone, unknown camera) would be a small picture in a corner | certain to happen now and then | always have a plain stretch of colour ready; it must not need the helper |
| The insert point is missed, for example with bloom off | not known | shrink only after a frame that reached it; stop after one miss. The view is **not** written at the end of the frame, because the renderer is probably deleted by then |
| VBAO of Advanced Configurator assumes a full-size picture | only for how far it looks at most, see the end of section 2 | |
| SSGI, SMAA, FXAA | SSGI was wrong, see the end of section 2 | off is still best, as for DLAA |
| Pixels just outside the corner are old and can be blended in at its right and bottom edge | low | look at those edges |
| More than one view, or a view that does not start at 0,0 | not seen | refuse, as `camera.c` does now |

## 4. Texture bias

2560/3840 needs log2(2/3) = **-0.585**. Without it textures are as soft as at 1440p.

- The game's Direct3D 11 renderer has **a global bias**: a float at `0x131E168`, added in the four functions
  that set a texture with its sampler. It is there for screenshots made of tiles and is 0 otherwise (**confirmed**).
- Table slot `+0x168`, `0x651CA0`, sets a texture for the pixel shader. In the code searched all 203 direct calls
  of the renderer come through this one of the four (**confirmed**).
- `0x6493A0` makes the sampler. When the bias is 0 it looks it up by its whole description and keeps it for the next
  time. When it is not 0, the bias **replaces** the sampler's own, and the lookup is **left out**: it calls
  CreateSamplerState every time (`0x649476`, **confirmed**). That is once for each texture of each draw.
- **Do not write to `0x131E168`.** The game thread sets it to 0 in every frame (`0x3A64FE`), while the other thread
  draws.

**Way to do it** (`texture_bias.c`): not through the game's bias, but through slot `+0x168` of the table. No code is
changed. Our function copies the sampler's description (fourth argument; 8 bytes, then a D3D11_SAMPLER_DESC),
adds the bias to the copy, and passes the copy on. The game's own lookup then finds it from the second time on, and
the sampler keeps the bias it had. The slot is only hooked when the scene is first drawn small.

The bias is set on the drawing thread only: log2(render/output), -0.585 for Quality, when the main view is first
bound, 0 at the insert point and at the end of the frame. Post-processing, the HUD and scene captures drawn before the view then keep 0. Textures with one level
(shadow maps, screen pictures) do not change with a bias. `[dlaa] texture_bias` is added to it: some prefer a
little more or less.

**Cube maps get no bias** (**confirmed**). 99 of the 378 pixel shaders in the traces read the reflection probe
(`CubeMapProbeTexture`) with `sample_l`, at a level worked out from how shiny the material is. Direct3D adds the
sampler's bias to that level too: level 2 became 1.4 in Quality, so reflections were sharper and metal brighter. In two
screenshots of a door in 0.1.0 its brass plates were 18 to 31% brighter with DLSS, painted wood and floor 0 to 2%; the player
saw it in Quality and not in DLAA. The other `sample_l` in the traces ask for level 0 of a flat texture. A
texture of the game starts with its shader resource view (`0x651CA0` passes its address to PSSetShaderResources), and
the view says whether it is a cube map.

Not known: whether any world texture goes another way (slot `+0x144` sets one without bias). NVIDIA's guide advises a stronger bias than this for DLSS (from memory, to be
checked); start with -0.585.

## 5. Our own parts

Built: `[dlaa] mode=DLAA`, `Quality`, `Balanced` or `Performance`, also a line in the menu.

| Part | With DLAA | With Quality |
|---|---|---|
| `camera.c` | demands view size = back buffer | keep that test for the game's values; then write the small rectangle, `+0x4F0`, `+0xB0`/`+0xB4`; jitter and `width`/`height` in render pixels |
| Jitter | 16 positions | 8 * 1.5 * 1.5 = **18** |
| `insert_point.c` | colour and depth must be back buffer size | still true: the targets are full size |
| `configure()` | one size for four textures | colour, depth, motion 2560x1440; output 3840x2160; `output_width`, `output_height`, `quality` = 2. The protocol (version 3) has them, and the bench has run it |
| Copies in | CopyResource | CopySubresourceRegion with the box 0,0 to 2560,1440. No offset, since the corner is 0,0 |
| `motion.hlsl`, `characters.c` | `Size` = view | the same code with 2560x1440; the viewport follows `Size`. Reads depth and stencil by pixel, which fits |
| Motion scale | 1, 1 | 1, 1 (render pixels) |
| Exposure | from the game | the same |
| New | | stretch for colour (way out), depth and light shafts; restore of the rectangle; texture bias |
| Switching DLAA / Quality | | a new session of the helper and no history; the views become small when it is ready |

| Mode | Part of width and height | 3840x2160 from | Jitter positions | Texture bias |
|---|---|---|---:|---:|
| Quality | 2/3 | 2560x1440 | 18 | -0.585 |
| Balanced | 0.58 | 2240x1260 | 24 | -0.778 |
| Performance | 1/2 | 1920x1080 | 32 | -1 |

Sizes have **exactly the shape of the screen**, in multiples of four pixels where one is close enough, because the game
divides them by four for light shafts and bloom. Rounding width and height one by one is wrong: with 480x272 for
960x540 the DLSS picture lay beside its place more and more towards the sides (error 2.53, with 480x270 0.34).

**A small view without a result** (time limit, helper gone, starting, a matrix nobody knows) is stretched, with its
jitter taken out. A full-size view that arrives in a small session is left alone. When the scene cannot be drawn small
(section 3), DLAA takes over until somebody presses `*` or chooses a mode.

GPU memory for the shared textures falls: about 125 MB instead of 199 MB, plus some 100 MB for our own full-size
textures if the plain stretch keeps one of each.

**Order inside the insert point:** copy the corner; motion; helper; wait; result to the colour copy (or the plain
stretch); depth stretch; restore the rectangle; bias to 0. The rectangle must be restored **on every way out**.

### First small step, without DLSS

The test setting `[dlaa] small_scene=1` (`camera.c`, `insert_point.c`, `small_scene.c`):

1. shrinks the renderer's view (section 1),
2. at the insert point stretches colour (smooth) and depth (nearest), then restores the rectangle,
3. stretches the light shafts at the tone mapping draw,
4. no jitter, no helper, no bias.

It switches itself off, with one line `small scene: off, ...` in the log, when the view or the targets are not
full size, the insert point is missed, the textures there are of another kind, the view is not where it was, or
the third post-process function runs. The key `*` tries again.

It is right when the picture is whole, only softer, with a sharp HUD and correct bloom and blur. This answers
nearly all open questions, and the stretch is needed later anyway.

**Trace for it:** one press of Scroll Lock with `frames=1`, `pictures=1`, `pictures_max=200`, **outdoors
looking towards the sun** (light shafts, water or glass, a character), weapon in hand. A second press aiming the
weapon shows depth of field. No trace is needed before the step is built.

Look for: viewports 2560x1440 in rows 2 to 17, 640x360 in row 15 and full size from row 20; colour and depth copies
that hold the whole corner; shadows and lights that fit the objects.

Then `small_scene=0` and `mode=Quality`.

## Open questions

1. Do all passes before the insert point respect the rectangle, above all light volumes, shadow projection,
   distortion, VBAO and the wipe in row 16?
2. Which of the three post-process functions runs, and does any setting choose `0x2EF2C0`?
3. Does a scene without bloom reach the insert point?
4. ~~Does the size of the scene targets follow `+0xB0`?~~ **No** (**confirmed**). The size (`0x11952A4`) is set by
   `0x4D45E0`, called only with the viewport's size (`0x345310`) and from places that take the larger of the old
   size and the family's render target (`0x4A3360`, `0x4CA120`, `0x4B57D0`, `0x4C9CE8`).
5. Does the bias reach all world textures (look at a floor far away)?
6. Cost: the scene should need less than half of the pixels, but shadows and the passes from row 20 cost the same.
