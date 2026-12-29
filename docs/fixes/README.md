# Fixes

One entry per runtime change: symptom, what is changed, how it was verified, how to turn it off.
Game addresses are RVAs (the exe has ASLR).

| Entry | What | Switch | Status |
|---|---|---|---|
| [thread-stacks.md](thread-stacks.md) | Every thread reserves 5 MB of the 4 GB address space | `[fixes] thread_stacks` | 704 MB freed at the main menu; crashed save loads (2026-12-19) |
| [texture-queue.md](texture-queue.md) | A load allocates memory for every texture at once | `[fixes] texture_load_mb` | five loads of the save that crashed, 1745 MB free at the lowest (2026-12-20) |
| [driver-leak.md](driver-leak.md) | NVIDIA's 32-bit driver leaks memory every frame | `[fixes] driver_leak` | no leak in a test program and a short session (2026-12-20) |
| [ui-images.md](ui-images.md) | Pictures from a texture pack are drawn too large | `[fixes] ui_image_size` | one loading screen and one objective picture confirmed in game 2026-12-19 |
| [prompt-icon.md](prompt-icon.md) | The picture of what Elizabeth offers stays on screen | `[fixes] prompt_icon` | no harm in about 70 minutes of play, the fault itself not provoked (2026-12-27) |
| [distant-flicker.md](distant-flicker.md) | Windows on distant buildings flicker | `[fixes] distant_flicker`, off by default | stops on the one building tested (2026-12-20) |
| [voxophone-subtitles.md](voxophone-subtitles.md) | Text for Voxophones while they play | `[subtitles] voxophones` | confirmed in play 2026-12-19 |
| [quick-save.md](quick-save.md) | Save anywhere and load from a key | `[quicksave] enabled`, off by default | save, load and restart tested in a quiet place 2026-12-19; the kept quick save loaded after an autosave 2026-12-22, not yet after a restart; the text on screen is not run in the game yet |
| [memory-log.md](memory-log.md) | Log the address space and who owns the large blocks | `[diagnostics] memory_log` | run in game 2026-12-19 |
| [crash-capture.md](crash-capture.md) | Log lines and minidump on an unhandled exception | `[diagnostics] crash_dump` | filter armed in game, no crash seen yet |
| [dlss.md](dlss.md) | NVIDIA DLSS and DLAA, a plugin of its own | `[roundtrip] on`, off by default | all modes run in game 2026-12-22 |
