# Research notes

Steam build 26635214, Changelist 29795. Addresses are RVAs unless noted.

## What filled the address space at the crash (dump of 2026-12-19)

4056 of 4096 MB in use, 40 MB free in pieces of 8 MB or less. Committed private memory 3179 MB.

| What | MB | Note |
|---|---|---|
| Thread stacks, 194 threads | about 960 | fixed, see `fixes/thread-stacks.md` |
| 129 private blocks of exactly 8 MB | 1032 | texture read buffers, see `fixes/texture-queue.md` |
| 166 of 2 MB, 42 of 4 MB, 190 of 512 KB, 5 of 16 MB | 675 | the same |

The buffers are empty because the disk had not delivered the data yet (found in the dump of 2026-12-20).

## Who owns memory at the main menu (memory_log=2)

- `BSIModLoader.asi+0x57A6B` (BioShock Infinite Mod Loader 1.2): about 310 MB in 21 blocks, with the HD
  texture project, its fix and Fast Menu installed. Not known how much of it is needed after loading.
- "unknown": about 260 to 300 MB.

## Open questions

1. Can the mod loader's 310 MB be released or mapped from disk? Report to its author rather than
   patching another mod.
2. Are the texture pool settings (`PoolSize=400` in `XEngine.ini`) honoured in this build?
