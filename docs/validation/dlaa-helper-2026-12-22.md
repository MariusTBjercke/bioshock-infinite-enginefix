# DLSS helper outside the game, 2026-12-22

Can a 32-bit D3D11 process use DLSS at 4K through a 64-bit helper on this PC, and at what cost?
Synthetic scene, no game code involved. RTX 5070 Ti, driver 621.40, `nvngx_dlss.dll` 310.9.16.0
(SHA-256 `d00b5b0a…6123e`, valid NVIDIA signature), preset K.

**The game was running during every test** (GPU about 80 % busy), so the times are too high and
noisy. The cost was measured again with the game closed; see below.

## Works

- 32-bit client, client-created and helper-created textures: every frame evaluated.
- 13 of 13 failure checks passed (missing signal, bad frame number, reconfigure, old protocol),
  before and after the change to protocol version 3.
- Jitter sign test: `+x +y`, 1x scale is the best variant, as the protocol says.

## Cost at 3840x2160 output

300 frames each (the first 30 left out). Round trip: copy in, helper, wait for its answer, queue
the copy back.

| Mode | Render size | Evaluate, median (p95) | Round trip, median (p95) |
|---|---|---:|---:|
| DLAA | 3840x2160 | 1.86 (5.39) ms | 4.64 (8.73) ms |
| Quality | 2560x1440 | 1.80 (5.34) ms | 4.31 (8.59) ms |
| Balanced | 2227x1253 | 1.91 (5.48) ms | 4.13 (7.55) ms |
| Performance | 1920x1080 | 1.74 (5.45) ms | 3.36 (8.24) ms |
| DLAA, textures made by the helper | 3840x2160 | 1.84 (5.41) ms | 4.51 (8.74) ms |

DLSS itself costs about the same in every mode, so upscaling saves what the game saves by
rendering fewer pixels.

### Again with the game closed

Same day, same build, 300 frames each, 0 bad. **Use these figures as the budget.**

| Mode | Evaluate, median (p95) | Round trip, median (p95) |
|---|---:|---:|
| DLAA | 1.60 (1.83) ms | 2.21 (2.78) ms |
| Quality | 1.54 (1.87) ms | 2.03 (2.57) ms |
| Balanced | 1.53 (1.84) ms | 2.00 (2.54) ms |
| Performance | 1.51 (1.75) ms | 1.96 (2.32) ms |
| DLAA, one frame every 16 ms | 2.20 (2.71) ms | 3.07 (3.73) ms |

## Address space

327 MB used in the 32-bit client before and after connecting and running at 4K: no measurable
growth. The shared textures are not mapped into the process.

## Picture, still camera

Output 1280x720, mean error against a 32-sample reference (0-255):

| Picture | Error |
|---|---:|
| No anti-aliasing, native | 0.612 |
| DLAA, HDR input | 0.161 |
| DLAA, LDR input | 0.532 |
| Quality, from 854x480 | 0.385 |
| Performance, from 640x360 | 0.301 |
| Plain upscale from 854x480 / 640x360 | 0.950 / 1.237 |

LDR input looks clean by eye, but it averages after tone mapping, so its error against a linear
reference is higher. HDR input is the better goal. Movement was only tested in the sign test.
