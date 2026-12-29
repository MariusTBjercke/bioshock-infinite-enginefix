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
| Fix: Elizabeth's picture stays on screen | `src/prompt_icon.c` |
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
- The plugin patches memory only; the exe, game data, and other mods are never changed. One exception, agreed
  with the owner on 2026-12-23: the DLSS plugin changes one number of Infinite Advanced Configurator in memory
  (`dlaa/game/configurator.c`), only for the version it knows, with a switch in the ini. Saves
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

## Specialist passes

Project skills live in `.agents/skills/` (read by Codex and other harnesses) and as identical copies in
`.claude/skills/` (read by Claude Code). Load the one that matches the work before starting it; when
delegating, name the skill in the subagent's prompt. Each skill ends with a ready delegation prompt.

| Skill | Load it when |
|---|---|
| `bsi-game-re` | finding or proving something inside `BioShockInfinite.exe` |
| `bsi-shaders` | a picture is wrong with DLSS, or work on the game's shaders, a trace or the small scene |
| `bsi-runtime-test` | card tests, installing a build, asking for a check in the game, reading logs |
| `bsi-review` | a change looks finished, or code should be searched for defects |
| `bsi-release` | preparing a version, the two zips and the GitHub release |
| `bsi-skill-set` | deciding where new knowledge goes, or changing these skills and agents |

Claude Code also has subagents in `.claude/agents/` that preload those skills: `bsi-re-analyst`,
`bsi-shader-analyst` and `bsi-reviewer`. They are read when a session starts.

- Edit skills in `.agents/skills/` only, then run `tools\sync-agent-skills.ps1` (`-Check` reports drift).
- A skill routes and reminds; facts belong in `docs/`, rules in this file.
- Subagents report; they do not commit.

## Language

English in the repo, Norwegian in chat with the owner. No AI attribution in git.
