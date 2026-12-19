# Memory log

`[diagnostics] memory_log`, default 1. Diagnostics only: it frees nothing. Code: `src/memory_log.c`.

A `memory:` line has free address space, the largest free block (one allocation needs one block)
and what is committed or reserved. It is written every minute, and when free space falls under 2048,
1024, 512, 256, 128 and 64 MB. A crash logs the same figures.

## Owners (memory_log=2)

`NtAllocateVirtualMemory` is hooked the same way as in [thread-stacks.md](thread-stacks.md). For each
reserved block of 1 MB or more, the nearest caller outside ntdll, kernel32, kernelbase and the C
runtime is remembered, and the log sums the blocks that still exist per caller.

- It is a stack scan, not an unwind. Read a caller as a strong hint, not as proof.
- Logs up to 2026-12-20 name `BioShockInfinite.exe+0x600000`. That was the size of the block (0xFD0000), not a
  caller: they are segments of the process heap.
- "thread stacks" are blocks with a guard page. Stacks under 1 MB are not counted.
- "unknown" blocks were reserved before the plugin loaded or by another route, such as graphics
  memory mapped by the kernel.
