# DLAA / DLSS helper (experiment)

The game is a 32-bit process and NVIDIA's DLSS runtime is 64-bit only. This helper runs DLSS in a
64-bit process and shares textures and fences with the game. The game side (`game/`) only traces one
frame so far, see [Frame trace](#frame-trace).

**Origin.** Everything outside `game/`, `tools/` and `tests/game_standin.c` comes from the `dlss5/` folder of
[xob0t/dsf-enhanced](https://github.com/xob0t/dsf-enhanced) at commit `47316b2` (MIT, see
`LICENSE.dsf-enhanced`). Changed here:

- Protocol version 3: the output may be larger than the input (DLSS Quality, Balanced,
  Performance), with a quality mode, and a flag for display-encoded (LDR) colour.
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

This needs no DLSS SDK. Copy `bioshock_infinite_dlaa.asi` and `.ini` from `dlaa\build\game` to the plugin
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

The test draws with Windows' software renderer. `-Hardware` uses the graphics card; never while a game
is running, a faulty draw resets the driver for every program.

The stand-in has the game's function table and the start of its functions at the game's own addresses, so
the test loads the same `.asi` that is installed. Each scenario runs in a process of its own, among them
the loop with Steam's overlay: `old` shows that a hook in the Present slot still fills the stack, `overlay`
that the plugin now works with the same overlay.
