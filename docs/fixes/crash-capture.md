# Crash capture

`[diagnostics] crash_dump`, default 1; 2 writes a full dump. Code: `src/enginefix.c`.

A top-level exception filter logs the exception, registers, code addresses on the stack and the
address space, writes a minidump next to the plugin and passes the crash on to the filter it
replaced. The game and Steam install their own after start-up, so the worker takes the slot back.
The newest five dumps are kept.

The minidump can fail when the address space is full; the log lines come first for that reason.

Status: armed in game 2026-12-19. No crash has gone through it yet.
