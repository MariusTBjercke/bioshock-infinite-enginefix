# DLSS and DLAA

A plugin of its own, `bioshock_infinite_dlaa.asi`. Off by default: `[roundtrip] on=0`; `enabled=0` hooks nothing.

- **Symptom:** jagged and flickering edges; the game has only FXAA.
- **What is changed:** slots in the function table of the game's renderer (RVA `0xF6B7DC`) and in the scene renderer's
  code, all listed with their original bytes in [dlaa-present-device.md](../dlaa-present-device.md),
  [dlaa-view-matrices.md](../dlaa-view-matrices.md) and [dlaa-upscaling.md](../dlaa-upscaling.md). The build and the bytes are
  checked first. Nothing in `d3d11.dll` or `dxgi.dll` is touched.
- **How it works, settings, tests:** [dlaa/README.md](../../dlaa/README.md).
- **Verified:** in the game on 2026-12-22, RTX 5070 Ti, driver 621.40, 3840x2160, all four modes, with and without
  Advanced Configurator. The weapon's own motion too: about 310,000 pixels a frame got it in Quality, and the owner saw the
  blur on it go away. The second version of the sharpness only in the test program so far.
- **Known limit:** things that move without bones (doors, gondolas, buildings that float up and down) have the camera's motion
  only, so signs on them can shimmer.
  Numbers: [dlaa-game-2026-12-22.md](../validation/dlaa-game-2026-12-22.md).
