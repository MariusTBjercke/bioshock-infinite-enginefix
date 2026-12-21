# DLAA / DLSS helper (experiment)

The game is a 32-bit process and NVIDIA's DLSS runtime is 64-bit only. This helper runs DLSS in a
64-bit process and shares textures and fences with the game. The game side does not exist yet.

**Origin.** Everything here comes from the `dlss5/` folder of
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
