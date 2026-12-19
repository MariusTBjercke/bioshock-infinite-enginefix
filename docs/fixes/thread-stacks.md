# Thread stacks

`[fixes] thread_stacks`, default 1. Code: `src/thread_stacks.c`.

## Symptom

"Ran out of virtual memory" on a level load (`docs/validation/crash-2026-12-19.md`). The process had
194 threads, and their stacks took close to 1 GB of address space.

## Cause

The PE header sets both stack reserve and stack commit to 5,000,000 bytes. Windows uses those for
every thread in the process that does not say otherwise, also for threads of the graphics driver,
Steam and audio. The large commit matters too: a thread that asks for a small reserve still gets
5 MB, because the committed part has to fit.

In the crash dump, 110 of the threads belonged to `nvwgf2um.dll`. The deepest stack of all 194 had
been used for 108 KB (lowest page with data; one moment, one scene).

## Change

`NtCreateThreadEx` is hooked in ntdll (the five byte `mov eax, number` at its start). For threads in
the game's own process:

| The creator asks for | Reserve becomes | Commit becomes |
|---|---|---|
| nothing | `thread_stack_kb` (1 MB), or `game_thread_stack_kb` (2 MB) when the start address is in the exe | 64 KB |
| a commit size | the same, or commit + 512 KB if that is larger | as asked |
| a reserve | as asked, at least 512 KB | 64 KB |
| both | not changed | not changed |

1 MB is the linker's normal default, which the driver and Steam get in most other games. The game's
own threads get twice that, because their needs are less known. If Windows refuses the smaller
stack, the original call is made. The main thread exists before the plugin loads and keeps its 5 MB.

Other programs that hook the same function first are left alone; the log then says "skipped".

## Risk

A thread that needs more than its new reserve dies with a stack overflow (exception `0xC00000FD`).
If a crash log shows that, raise the two sizes or set `thread_stacks=0`.

## Verification

- Stand-in with the same PE header (`build.bat test`): 60 threads went from 323 to 135 MB (game
  threads), and stacks filled to 900 KB and, with 3 MB asked, 2900 KB worked.
- Main menu, same setup, 2026-12-19: 1919 MB free became 2623 MB
  (`docs/validation/memory-2026-12-19.md`).
- The save that crashed loaded, then 16 minutes of play: lowest 1899 MB free, about 2400 to 2550 MB
  in play, no crash (2026-12-19).
- Not yet seen: later levels and sessions of several hours.
