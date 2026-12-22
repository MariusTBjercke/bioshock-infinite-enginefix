# bioshock-infinite-enginefix - agent notes

Runtime fixes for **BioShock Infinite: Legacy Edition** (Steam appid 8870), as an `.asi` plugin
that an ASI loader in `Binaries\Win32` loads.

## Reading order for a fresh session

1. This file.
2. `docs/research.md` - binary facts, what fills the address space, open questions.
3. `docs/conventions.md`.
4. Mind Palace: `palace_brief` with project `bioshock-infinite-enginefix` (plan and handoff).

## Project at a glance

| What | Where |
|---|---|
| Core: log, ini, build check, crash capture, system call hook | `src/enginefix.c` |
| Fix: smaller thread stacks | `src/thread_stacks.c` |
| Address space log and owners of large blocks | `src/memory_log.c` |
| Fix: texture data read at once | `src/texture_queue.c` |
| Fix: leak in NVIDIA's nvppe.dll | `src/driver_leak.c` |
| Size of replaced menu pictures | `src/ui_images.c` |
| Less flicker far away | `src/near_plane.c` |
| Subtitles for Voxophones | `src/voxophones.c`, `src/captions.c` |
| Quick save and quick load keys | `src/quicksave.c` |
| Stand-in test program | `tests/standin.c` |
| DLSS/DLAA through a 64-bit helper, a plugin and download of its own | `dlaa/`, plan `infinite-dlaa` |
| Both release zips | `tools/package-release.ps1` |
| Fix write-ups / evidence / research | `docs/fixes/`, `docs/validation/`, `docs/research.md` |

## Verified facts (Steam build 26635214; re-verify before contradicting)

| Fact | Value |
|---|---|
| Exe | `<game>\Binaries\Win32\BioShockInfinite.exe`, 20 787 480 bytes |
| Build | `Version.ini`: `Changelist=29795`, built 2026-11-12; released 2026-12-10 |
| PE | x86, TimeDateStamp `6AF67D46`, SizeOfImage `0x14BB000`, image base `0x400000`, **ASLR on**, large-address-aware |
| Stack in the PE header | reserve and commit both 5,000,000 bytes |
| Packing | none visible; sections `.text .rdata .data .gfids .tls _RDATA .rsrc .reloc .2k` |
| Engine | Unreal Engine 3 (Irrational fork), Direct3D 11 |
| Imports that fit a proxy DLL | `dinput8`, `winmm`, `xinput1_3`, `d3d9` (from the Better Movement mod's notes) |
| Ghidra | Project `test`, program `/Bioshock Infinite/BioShockInfinite.exe` (addresses with base `0x400000`) |

Because of ASLR, write every address as an RVA and resolve it from `g_base`.

## Paths

| What | Where |
|---|---|
| Game install | `<game>` = e.g. `D:\SteamLibrary\steamapps\common\BioShock Infinite` |
| Plugin folder | `<game>\Binaries\Win32\scripts\` |
| User config | `Documents\My Games\BioShock Infinite\XGame\Config\` |
| MSVC x86 | `C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars32.bat` |

## Decisions so far

- **An `.asi` plugin, not a proxy DLL.** `dinput8.dll` is taken by BioShock Infinite Mod Loader
  (Ultimate ASI Loader) and by Advanced Configurator. A proxy for players without a loader can
  come later.
- The plugin patches memory only; the exe, game data, and other mods are never changed. Saves
  only through the game's own save function, and only with `[quicksave] enabled=1`.
- Fixes that work on Windows or the driver (thread stacks) run on every build. Fixes that need a
  game address check the build and the original bytes first.

## Build, run, release

- `.\build.bat` builds `build\bioshock_infinite_enginefix.asi` (x86, `/W4 /WX /MT`).
  `.\build.bat test` also runs the stand-in test.
- Install for a test: game closed, copy the `.asi` and (only when it changed) the ini from
  `dist-files\` to the plugin folder. The log is written there too (`.prev.log` is the session
  before).
- Before a commit: `powershell -ExecutionPolicy Bypass -File tools\check-repo.ps1`.
- No debugger attach on the running game: prefer passive logging, and read dumps offline.

## Language

English in the repo, Norwegian in chat with the owner. No AI attribution in git.
