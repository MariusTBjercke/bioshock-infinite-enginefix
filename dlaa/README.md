# DLSS and DLAA

The game is a 32-bit process and NVIDIA's DLSS runtime is 64-bit only. This helper runs DLSS in a
64-bit process and shares textures and fences with the game. The game side (`game/`) can trace one frame
([Frame trace](#frame-trace)), send every frame through the helper and back ([Round trip](#round-trip)), and run
DLAA on it ([DLAA in the game](#dlaa-in-the-game)).

**Origin.** Everything outside `game/` and `tools/`, apart from the stand-in game in `tests/`, comes from the `dlss5/` folder of
[xob0t/dsf-enhanced](https://github.com/xob0t/dsf-enhanced) at commit `47316b2` (MIT, see
`LICENSE.dsf-enhanced`). Changed here:

- Protocol version 3: the output may be larger than the input (DLSS Quality, Balanced,
  Performance), with a quality mode, and a flag for display-encoded (LDR) colour.
- `--copy-only` for the helper: no NVIDIA file needed, takes only frames with the bypass flag, works on
  every adapter.
- `tools/game_shaders.py` (new): extracts the game's shaders that use a given texture or constant.
- `tests/material_compare.c` (new): draws the materials that read the scene, with and without the plugin's change, in
  software and compares them (`build-game.ps1 -Materials <folder>`).
- `tests/bench_client.cpp` (new): a 32-bit stand-in that measures time and address space, and
  with `--check` compares the picture with a supersampled reference.

The DLSS 5 neural rendering parts are still here but not used.

## Build and test

```powershell
powershell -ExecutionPolicy Bypass -File dlaa\build.ps1
```

`fetch-sdk.ps1` downloads the DLSS SDK headers and loader from NVIDIA/DLSS at a fixed commit and
checks each SHA-256. `nvngx_dlss.dll` 310.9.16 comes from
[NVIDIA/DLSS](https://github.com/NVIDIA/DLSS/tree/v310.9.16/lib/Windows_x86_64/rel); put it in a
folder outside the repo and pass that folder as `--runtime`. No NVIDIA file is ever committed.

```powershell
dlaa\build\x86\bench.exe --helper dlaa\build\x64\dsf-dlss5-helper.exe --runtime <folder> --out <folder> --render 2560 1440 --output 3840 2160 --quality 2
```

Quality numbers: 0 Performance, 1 Balanced, 2 Quality. Equal sizes mean DLAA.
Results: [docs/validation/dlaa-helper-2026-12-22.md](../docs/validation/dlaa-helper-2026-12-22.md).

## Frame trace

`bioshock_infinite_dlaa.asi` is a plugin of its own (x86), next to the engine fix. It writes down what the
game draws in one frame, to find scene colour, depth, the matrices and the start of the HUD.

```powershell
powershell -ExecutionPolicy Bypass -File dlaa\build-game.ps1 -Test
```

The plugin needs no DLSS SDK; `-Test` also needs the helper from `dlaa\build.ps1`. Copy `bioshock_infinite_dlaa.asi` and `.ini` from `dlaa\build\game` to the plugin
folder while the game is closed. In the game, the key `[trace] key` writes a frame to
`dlaa-trace\<time>` there; it is off by default, `0x91` is Scroll Lock. The log `bioshock_infinite_dlaa.log` says when it is finished, or why it was refused.

| File | What |
|---|---|
| `summary.txt` | One line per pass (until other render targets are bound), then hints. Start here. |
| `frame.txt` | One line per event, same `#` numbers |
| `resources.txt`, `shaders.txt` | Textures and buffers; shaders by hash, input layouts |
| `constants.txt` | Constant buffers as they were at the draw, with names if the shader has them |
| `shaders\` | Bytecode and listing of every shader used in the frame |
| `pictures\` | With `pictures=1`: large targets and depth after each pass. `python dlaa\tools\trace_pictures.py <folder>` makes PNG |

`by=` marks calls that came from another module than the game, such as Advanced Configurator's own passes.
Shader bytecode is kept in a temporary file that Windows deletes when the game ends.

It hooks only the function table of the game's own renderer, in the exe's data, and only in the known build
(Steam build 26635214). Nothing in `dxgi.dll` or `d3d11.dll` is changed. During a trace the drawing context
is hooked as well, but never while Present runs. The first version hooked Present, and Steam's overlay made
that an endless loop at the start of the game. Why, and what is where in the exe:
[docs/dlaa-present-device.md](../docs/dlaa-present-device.md) and the comment at the top of
`game/d3d_hooks.c`.

## Round trip

With `[roundtrip] enabled=1` (the default) and DLSS switched on (`on=1`, off by default), every frame goes to the 64-bit helper and comes back: unchanged with
`bypass=1`, with DLAA with `bypass=0` (next section). The first tests everything around DLSS: finding the place, the shared textures, the waiting, and what happens when
something goes wrong.

Install, with the game closed, in the plugin folder (`<game>\Binaries\Win32\scripts`):

| File | From |
|---|---|
| `bioshock_infinite_dlaa.asi`, `bioshock_infinite_dlaa.ini` | `dlaa\build\game` |
| `dlaa\dsf-dlss5-helper.exe` | `dlaa\build\x64` |

**One frame.** Right before the first draw with pixel shader `554103251cc8923d` ([why there](../docs/dlaa-frame.md),
[how it is hooked](../docs/dlaa-present-device.md)):

1. Copy scene colour (slot 0) and depth (slot 1) to shared textures, signal fence "in", flush.
2. Tell the helper over the pipe, and wait for its answer, at most `timeout_ms` (1000 ms for the first frame).
3. The answer means that the helper's work is finished. Only then copy the result into the scene colour.

With `bypass=1` only copies and fence calls are used, so the context's state stays as it was (a predicate is taken off and put
back). No reference to a texture of the game is held between frames.

**When it goes wrong**, the frame keeps the game's own picture, because the one copy in step 3 never happens. The
log says why, once for each reason.

| What | Then |
|---|---|
| Timeout, dead helper, error from the helper, fence trouble | The helper is stopped and everything shared is thrown away, so a late result reaches nobody. New try after `retry_seconds`, three times; then off, with a text on screen. After 600 good frames earlier failures are forgotten |
| New size or new device | New session after half a second; does not count as a failure |
| No helper file, no `nvngx_dlss.dll` or one that is refused (`bypass=0`), too little address space, the game's device lost, no shared fences, exception | Off |
| Textures at the insert point are not what we expect | That frame is left alone |

"Off" lasts until the key (`*` on the number pad) is pressed. The key also switches the round trip off and on while playing; the helper
stays then, so that the two can be compared at once. The helper ends with the game: it watches the game's process,
the pipe closes, and it is in a job that Windows ends.

**Log.** `insert point: found`, `helper: started`, `roundtrip: ready`, `the first frame came back`, then a line after about
10 s and every minute with the median, 99% and worst wait. `frame time: on` and `frame time: off` give whole frames with
the round trip and switched off, so one session with some minutes of each shows what it costs. The trace key also compares the picture before and after,
and the depth, in the frame after the trace: `compare: picture before and after: 0 of 8294400 pixels differ`.

**The wait is more than the helper's work.** The game's thread waits until the graphics card has drawn the frame so
far, so the two no longer work side by side. When the card is the limit, expect waits much longer than the 2 to 3 ms
of the bench, and compare the frame rate with the key.

Not waiting on the CPU at all (the game's context waits for the helper's fence on the card) is not done: if the
helper froze or died, nobody would signal that fence, and Windows would reset the device. It would need a second
owner of the fence in the game's process that signals it when the helper is late, and a way to keep a half-written
result off the screen.

## DLAA in the game

DLSS is **off** until the player switches it on, in the menu or with `*`; the choice is saved as `[roundtrip] on=`. While it
is off no helper runs. It needs `nvngx_dlss.dll` in the `dlaa` folder next to the helper. Players get it with
`install-dlss.cmd` (`dlaa/dist-files/`), which downloads it from NVIDIA's GitHub at a fixed commit after a question, and
keeps it only when the SHA-256 and NVIDIA's signature are right. For a developer: `dlaa\external\ngx`, not in git. Turn off the game's own anti-aliasing and Advanced Configurator's SMAA and SSGI, and keep
ScreenPercentage at 100.

1. **Jitter** (`game/camera.c`). On the game thread, right after the scene renderer has been made, its copy of the
   camera is moved by less than a pixel, another way in each of 16 frames. The game's own camera is not touched, so
   the HUD and aiming do not see it. Only while pictures come back: when one does not, or the key switches DLAA off,
   the next views are made without. Views that had jitter by then still go through the helper.
2. **The right frame.** The game thread may be ahead of the drawing thread. Nothing is counted: a frame belongs to the
   view whose address and 64 matrix bytes the game hands to the shaders. When none fits, the frame is left alone and
   counted (`frames without a known camera` in the log); after too many in a row of play it is switched off.
3. **Motion vectors** (`game/motion.hlsl`) from depth and the matrices of this picture and the last one that came
   back. The weapon and the arms (stencil `0x80`) follow the camera, so they get none here; their own sway is drawn over it with the characters. This pass changes the context's state
   and puts it back.
4. **Characters** (`game/characters.c`, `characters=1`). After each of the game's own draws of a character its bones and
   matrix are copied from the renderer's memory; nothing is drawn or changed there. At the insert point all of them are
   drawn over the camera's vectors in one go, with the bones of this picture and of the last one that came back. A pixel
   counts only when its depth is the one in the finished picture, so the order of the game's passes does not matter.
   The same character is the nearest one with the same mesh buffers and index range, at most 100 units away and clearly
   nearer than the next. New, unclear, instanced, unknown shader or any error: the camera's motion.
   **Rigid things that move** (`game/things.c`, `things=1`): floating buildings and their signs, doors, gondolas. After
   each draw of a rigid thing only its matrix is compared with the one of the last picture. The few that moved are drawn
   again at the insert point, with the game's own shader and constants, into a stencil where their depth is the finished
   one. One pass over the screen then gives those pixels the motion of their thing. At most 200 units and 30 degrees in
   a frame; unclear ones keep the camera's motion.
5. **The history is dropped** for the first picture, after a pause of 0.3 s, on the game's own camera cut flag, on another
   view, and on a jump of 1500 units, 60 degrees, or a zoom of 3 times from one frame to the next. The log says why, 8 times for each reason.
6. **Exposure.** DLSS dims small, very bright lamps, and bloom then gets less light from them. `exposure` (default 0.1)
   is given to DLSS as its exposure scale, on top of its automatic exposure. Lower keeps more light, but moving
   pictures get a little less exact. `-` on the number pad switches between the value and 1 (DLSS's own choice).
   0.1 was chosen in the game on 2026-12-22, by eye, as closest to the picture with DLAA off, with the "modern bloom" of
   Advanced Configurator and with the game's own bloom, and without visible ghosting so far. The price in the test scene: with
   sideways movement 0.1 was slightly worse than no anti-aliasing (error 0.804 against 0.771). So watch for blur
   and flicker in motion, and try 0.25 if there is any.
   Numbers: [docs/validation/dlaa-game-2026-12-22.md](../docs/validation/dlaa-game-2026-12-22.md).

**Sharpness** (`[dlaa] sharpness=`, 0 to 1, or the menu; default 0). DLSS has no sharpening of its own any more, so the plugin does it
after DLSS, before bloom and tone mapping (`sharpen` in `game/small_scene.hlsl`). It raises detail one and two pixels wide, in
brightness only, and a pixel may leave the range of its neighbours by a quarter at most. Nothing gets more than a quarter
brighter than what is around it. A first version worked on the nearest pixels only and could not be seen at 3840x2160.
Quality with real DLSS, still test camera: detail 97% of the reference without it, 120% with 0.3, 142% with 0.6, 166% with 1;
the error grows from 0.257 to 0.506, 0.827 and 1.194.

**Quality, Balanced, Performance.** `[dlaa] mode=`, or the line "Mode" in the menu. The game draws its scene with 2/3, 0.58
or 1/2 of the width and height in the corner of its own full-size textures, and DLSS makes the full picture of it
before bloom and depth of field. The HUD keeps its full size, and `ScreenPercentage` stays at 100. How, and what has to
be put right around it: [docs/dlaa-upscaling.md](../docs/dlaa-upscaling.md). The default is DLAA, and then none of this
runs. Shadows, bloom and depth of field cost the same as before. When DLSS has no result, the small picture is
stretched; when the game does something unexpected, DLAA takes over, and the menu and the log say why
(`small scene: off, ...`).

**On the screen** (`game/panel.c`, `game/screen_text.c`, `[screen]` in the ini). A key that switches something shows the
new state for three seconds. `+` on the number pad opens a small menu with the frame rate and the wait: the
arrow keys, or 8, 2, 4 and 6 on the number pad, choose a line and change it. The game sees these keys too. Everything is saved in the ini. The
model "Auto" (the default) is NVIDIA's recommendation: K for DLAA, Quality and Balanced, M for Performance. Another
mode or model starts a new session of the helper, which takes some seconds. The text is drawn into the back buffer just before
the game's end-of-frame function, so no graphics overlay is involved, and nothing is drawn when there is no text.

**Release.** NVIDIA's licence (`LICENSE.txt` in the SDK) allows its files inside an application that does more than the SDK,
not on their own, and under terms: credit with NVIDIA's marks, terms at least as protective, a notice to NVIDIA before a
commercial release. The helper contains NVIDIA's loader library, so the terms are for the helper too, also when the DLL
is downloaded by the player. The helper's base, dsf-enhanced, is MIT and must be credited.

**Tears** (`game/tear_static.c`, `tears=1`). The TV static on things from Elizabeth's tears, and on tears that are not open yet, is kept out of DLSS and put on the finished
picture. [How](../docs/dlaa-upscaling.md)

**Dust in light shafts** (`game/shaft_dust.c`, `dust=1`). The dust is a picture that slides over the shaft, without motion vectors, so
DLSS washed it out. It is kept out of DLSS, drawn at full size and added to the finished picture. [How](../docs/dlaa-upscaling.md)

**Infinite Advanced Configurator** (`game/configurator.c`, `[compatibility] advanced_configurator=1`). A patch for that mod's VBAO, which
looks too far when the scene is drawn small: one number in the mod's memory follows the size of the scene and gets its own value
back afterwards. Only for version 0.1.38, known by its header, the code and the numbers. Without the mod nothing is done or
logged; for another version there is one line in the log.

**Not solved:** leaves and water have only the camera's motion, so they may smear. So do the shadows of characters and
moving things, things that turn more than 30 degrees in a frame, and what is seen through something translucent. Advanced
Configurator's ambient occlusion does not know the jitter and may shimmer. How the shadow cascades are fitted with
jitter has not been seen.

**Finding faults** (`[dlaa]` in the ini), in this order:

| Setting | What it should look like |
|---|---|
| `debug_jitter_x=40`, `debug_jitter_y=-25` (with `bypass=1`) | Everything in the world and the weapon is 40 pixels to the right and 25 up, light, shadows and decals with it. HUD and crosshair stay. |
| `debug_motion=1` (with `bypass=1`) | Even grey when still. Turning right makes everything more red, looking down more green. The weapon is nearly grey: only its own sway shows. People who move have another colour than what is behind them; compare with `characters=0`. |
| `debug_copy=1` (with `bypass=0`) | The normal picture, shaking by less than a pixel |
| `small_scene=1` | The whole picture, softer, with a sharp HUD, and bloom, light shafts and blur where they belong. No helper is used. [What it does](../docs/dlaa-upscaling.md) |
| all 0 (with `bypass=0`) | DLAA |

`no_jitter=1` and `no_motion=1` leave one of the two out.

## Tests of the game plugin

The test draws with Windows' software renderer. `-Hardware` uses the graphics card; never while a game
is running, a faulty draw resets the driver for every program.

The stand-in has the game's function table and the start of its functions at the game's own addresses, so
the test loads the same `.asi` that is installed. Each scenario runs in a process of its own, among them
the loop with Steam's overlay: `old` shows that a hook in the Present slot still fills the stack, `overlay`
that the plugin now works with the same overlay.

The `rt` scenarios use the real helper, with `--copy-only`, on the software renderer. They freeze it, kill it and
end the game under it. Not covered there: the graphics card and its driver, Steam's own overlay, Advanced
Configurator, and the time things take. With the game closed, run on the card, in this order:

```powershell
dlaa\build\game-test\BioShockInfinite.exe rt hardware
dlaa\build\game-test\BioShockInfinite.exe rt-large hardware
dlaa\build\game-test\BioShockInfinite.exe dlaa-motion hardware
powershell -ExecutionPolicy Bypass -File dlaa\build-game.ps1 -Dlaa
```

`rt-large` is 600 frames at 3840x2160 and prints the waits and the address space used.

The `dlaa` scenarios check the jittered matrices, every motion vector against the true one (turning, walking,
aiming), frames in the right order when the game thread is ahead, resets, the key, and state. The helper only copies there.
The `dlaa-characters` ones draw skinned meshes as the game does, in front of a moving camera, and compare every vector:
error 0.002 pixels at most in 102,000 pixels, leaving out edges and places where two surfaces cross. Also: a new
one, a jump, away for a frame, two of a kind side by side, shadows, instances, other shaders, too few bones, unreadable
memory, off and on, state and references.

`dlaa-small` draws the way the game does with a smaller rectangle: poison outside the corner, two views on their
way when something changes. It checks colour, depth, light shafts, the view, the HUD's part and the context after
every frame, and each reason to stop. `dlaa-quality` does the same with the helper: jitter, sampler bias, a helper that is late
or dies, the key. `dlaa-quality-motion` checks every motion vector at the small size, `dlaa-modes` changes the mode 20 times
from the menu and counts references, handles and memory. The helper only copies there, so that DLSS writes the full
picture into the game's texture is only shown by the run on the card:

```powershell
dlaa\build\game-test\BioShockInfinite.exe real quality hardware
```

It compares DLAA, Quality, Balanced, Performance and Quality's small picture without DLSS with the reference, with all six
cameras (36 runs, a few minutes). `real 1 13` (only stretched) also runs in software; it gives 1.050 on the still camera.

`-Dlaa` (five minutes, RTX card, needs `dlaa\external\ngx\nvngx_dlss.dll`) runs DLSS itself on a small ray-traced street
and compares the 64th picture with 64 samples a pixel. Faults are made on purpose, so that the numbers show what
one would look like. Mean error in steps of 255, preset K, 960x540, `exposure=1` (the default then), 2026-12-22:

| | Still | Slow turn | Turning | Sideways |
|---|---|---|---|---|
| **DLAA** | **0.199** | **0.476** | **0.501** | **0.662** |
| No anti-aliasing | 0.782 | 0.784 | 0.796 | 0.771 |
| Without jitter | 0.702 | 0.489 | 0.453 | 0.655 |
| Without motion vectors | 0.199 | 1.168 | 1.588 | 1.432 |
| Fault: motion reversed | 0.199 | 1.194 | 1.603 | 1.260 |
| Fault: jitter reversed | 0.439 | 0.794 | 1.019 | 1.079 |
| Fault: jitter of the frame before | 0.359 | 0.706 | 0.911 | 1.011 |
| Fault: jitter upside down | 0.310 | 0.541 | 0.550 | 0.693 |

Preset L gives 0.602 and M 0.689 on the still camera. On a fast camera jitter does not help: probably because the movement
itself already shows the points between the pixels. `real 2 hardware` runs one camera; pictures are left in
`dlaa\build\game-test\real-*.bmp`.

Two more runs have somebody who walks by, two boxes with a bone each, with a still camera (`real 5`) and one that goes
sideways (`real 6`). Error on the walker, and in the 24 pixels behind:

| | Still camera | Sideways |
|---|---|---|
| **DLAA, characters with their own motion** | **4.54**, 3.47 | **3.54**, 1.45 |
| `characters=0` | 11.97, 4.67 | 6.72, 2.16 |
| No anti-aliasing | 6.72, 5.88 | 5.74, 1.93 |

So with the camera's motion a walking person looks worse than without any anti-aliasing.

The motion pass was also run outside the game on trace `02-02-17` (frame 1 moved to frame 2 by its vectors): mean
difference of the pictures 0.048 before and 0.018 after, 0.057 with reversed vectors, and worse with a shift of one pixel in any direction.
In the two traces with a pistol in view the stencil marks 9.2% and 6.3% of the picture, all with zero motion.
