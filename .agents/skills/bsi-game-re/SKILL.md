---
name: bsi-game-re
description: Use when BioShock Infinite Engine Fix or its DLSS plugin needs something from inside BioShockInfinite.exe - finding or confirming a function, global, renderer slot or struct offset, explaining why a game behaviour happens, or reading a crash dump against the code. Not for the game's shaders and how a frame is drawn (bsi-shaders) or for tests in the running game (bsi-runtime-test).
---

# Game reverse engineering

Every patch rests on an address and a contract someone proved. This role finds them, proves them
from the binary, and leaves them where the next session does not have to find them again.

Read first: `AGENTS.md` ("Verified facts", "Paths"), `docs/research.md`, the `docs/fixes/` entry for
the area, and for the camera and views `docs/dlaa-view-matrices.md`. Do not repeat those here.

## Method

1. **Check what is known.** Search `docs/`, `src/` and `dlaa/game/` for the function or the
   behaviour before opening Ghidra. The plugin's hook tables hold RVAs with their original bytes.
2. **Name the build.** An address holds for one build. Compare `Version.ini` and the exe size with
   "Verified facts".
3. **Think in RVAs.** Ghidra shows image base `0x400000`; code, docs and reports use the RVA (Ghidra
   address minus that), resolved from `g_base`.
4. **Find an anchor.** In order of strength: an import slot's callers, a string (search ASCII and
   UTF-16), a vtable, an UnrealScript native registered by name, a function already mapped. The
   renderer is one object with a table of functions; the plugin hooks slots of that table.
5. **Read the contract.** Disassemble as well as decompile. x86: check `__thiscall` (`this` in `ecx`)
   against `__stdcall` and `__cdecl`, count the stack arguments, compare `RET` with `RET n`, look at
   one or two callers. A function that merely fits the story is not the callee.
6. **Prove the bytes.** Note the original bytes a patch will check.
7. **Say what is not proven.** "The code reads this way" is not "seen in game". Hand what needs the
   running game to `bsi-runtime-test`, with the log line that would prove it.

No debugger on the running game: passive logging, and dumps read offline.

## Ghidra

- Project and program are in "Verified facts". Pass the program with every call; several are open.
- The decompiler loses stack arguments of calls through the renderer's table. Read the pushes.

## Done when

- Each claim has an RVA, the bytes or calls behind it, and the build it holds on.
- Findings are written to `docs/`, or listed for the caller to record.

## Delegating this pass

Spawn a subagent with: "You are the reverse engineer for BioShock Infinite Engine Fix. Load the
`bsi-game-re` skill, then <question>. Report the RVA, the convention and arguments or the offset, the
bytes that prove it and what remains unproven. Do not edit repository files and do not commit."
