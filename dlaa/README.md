# DLAA / DLSS helper (experiment)

The game is a 32-bit process and NVIDIA's DLSS runtime is 64-bit only. This helper runs DLSS in a
64-bit process and shares textures and fences with the game. The game side (`game/`) can trace one frame
([Frame trace](#frame-trace)) and send every frame through the helper and back ([Round trip](#round-trip)).
The helper only copies the picture so far; there is no DLSS in the game yet.

**Origin.** Everything outside `game/` and `tools/`, apart from the stand-in game in `tests/`, comes from the `dlss5/` folder of
[xob0t/dsf-enhanced](https://github.com/xob0t/dsf-enhanced) at commit `47316b2` (MIT, see
`LICENSE.dsf-enhanced`). Changed here:

- Protocol version 3: the output may be larger than the input (DLSS Quality, Balanced,
  Performance), with a quality mode, and a flag for display-encoded (LDR) colour.
- `--copy-only` for the helper: no NVIDIA file needed, takes only frames with the bypass flag, works on
  every adapter.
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
folder while the game is closed. In the game, **Scroll Lock** writes a frame to `dlaa-trace\<time>` there
(`[trace] key`). The log `bioshock_infinite_dlaa.log` says when it is finished, or why it was refused.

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

With `[roundtrip] enabled=1` in the ini, every frame goes to the 64-bit helper and comes back unchanged. This
tests everything around DLSS: finding the place, the shared textures, the waiting, and what happens when
something goes wrong.

Install, with the game closed, in the plugin folder (`<game>\Binaries\Win32\scripts`):

| File | From |
|---|---|
| `bioshock_infinite_dlaa.asi`, `bioshock_infinite_dlaa.ini` | `dlaa\build\game` |
| `dlaa\dsf-dlss5-helper.exe` | `dlaa\build\x64` |

**One frame.** Right before the first draw with pixel shader `554103251cc8923d` ([why there](../docs/dlaa-frame.md),
[how it is hooked](../docs/dlaa-present-device.md)):

1. Copy scene colour (slot 0) and depth (slot 1) to shared textures, signal fence "in", flush.
2. Tell the helper over the pipe, and wait for its answer, at most `timeout_ms` (500 ms for the first frame).
3. The answer means that the helper's work is finished. Only then copy the result into the scene colour.

Only copies and fence calls are used, so the context's state stays as it was (a predicate is taken off and put
back). No reference to a texture of the game is held between frames.

**When it goes wrong**, the frame keeps the game's own picture, because the one copy in step 3 never happens. The
log says why, once for each reason.

| What | Then |
|---|---|
| Timeout, dead helper, error from the helper, fence trouble | The helper is stopped and everything shared is thrown away, so a late result reaches nobody. New try after `retry_seconds`, three times; then off |
| New size or new device | New session after half a second; does not count as a failure |
| No helper file, too little address space, the game's device lost, no shared fences, exception | Off |
| Textures at the insert point are not what we expect | That frame is left alone |

"Off" lasts until the key (Pause) is pressed. The key also switches the round trip off and on while playing; the helper
stays then, so that the two can be compared at once. The helper ends with the game: it watches the game's process,
the pipe closes, and it is in a job that Windows ends.

**Log.** `insert point: found`, `helper: started`, `roundtrip: ready`, `the first frame came back`, then a line after about
10 s and every minute with the median, 99% and worst wait. The trace key also compares the picture before and after,
and the depth, in the frame after the trace: `compare: picture before and after: 0 of 8294400 pixels differ`.

**The wait is more than the helper's work.** The game's thread waits until the graphics card has drawn the frame so
far, so the two no longer work side by side. When the card is the limit, expect waits much longer than the 2 to 3 ms
of the bench, and compare the frame rate with the key.

**Next** (`game/roundtrip.c`, `send_frame`): the motion texture is already shared; motion vectors, jitter and the reset
flag go where the comment is, and `--copy-only` and the bypass flag go away.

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
```

`rt-large` is 600 frames at 3840x2160 and prints the waits and the address space used.
