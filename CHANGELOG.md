# Changelog

## 0.0.1 (unreleased)

Development build, not for players.

- Smaller stacks for threads that would get the game's 5 MB default (`[fixes] thread_stacks`).
- The game reads at most 256 MB of textures at once during a load (`[fixes] texture_load_mb`).
- NVIDIA's `nvppe.dll`, which leaks memory every frame, is kept out (`[fixes] driver_leak`).
- Loading and objective pictures from a texture pack keep their size (`[fixes] ui_image_size`).
- Less flicker on distant buildings, off by default (`[fixes] distant_flicker`).
- Subtitles for Voxophones while they play (`[subtitles] voxophones`).
- Quick save and quick load keys, off by default (`[quicksave]`). The quick save is kept: autosaves
  do not replace it. The text on screen says that it is a quick save.
- Address space log, with the owners of large blocks at level 2 (`[diagnostics] memory_log`).
- Crash capture: log lines and a minidump on an unhandled exception (`[diagnostics] crash_dump`).
