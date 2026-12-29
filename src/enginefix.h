// Shared between the parts of the plugin. Set up in DllMain before any hook can run.
#pragma once

#include <windows.h>
#include <stdint.h>

extern uintptr_t g_base, g_end;   // BioShockInfinite.exe in memory
extern int g_build;               // index into k_builds, -1 = not recognised

void logf_(const char* fmt, ...);
void where_is(DWORD addr, char* out, size_t cap);   // takes the loader lock: worker thread only

// Redirects an ntdll system call stub. Returns a function that does the original call, NULL
// (and logs) when the stub is not the plain one.
void* hook_syscall(const char* name, void* hook);

// Points a vtable slot at hook when it still holds the function at RVA expect.
int patch_slot(const char* what, uintptr_t slot_rva, uintptr_t expect_rva, void* hook);

// voxophones.c: [subtitles] voxophones. Call after the build is known.
void voxophones_install(int rgb);

// ui_images.c: [fixes] ui_image_size. Call after the build is known.
void ui_images_install(void);

// prompt_icon.c: [fixes] prompt_icon. Call after the build is known.
void prompt_icon_install(void);

// near_plane.c: [fixes] distant_flicker. Call after the build is known. Keeps the ini path.
void near_plane_install(const char* ini);
void near_plane_tick(void);                    // worker thread

// driver_leak.c: [fixes] driver_leak
void driver_leak_install(void);
void driver_leak_tick(void);                   // worker thread

// texture_queue.c: [fixes] texture_load_mb. Call after the build is known.
void texture_queue_install(int limit_mb);
void texture_queue_tick(void);                 // worker thread

// quicksave.c: [quicksave]. Keys are virtual key codes. Call after the build is known.
void quicksave_install(int save_key, int load_key, int keep, const char* plugin_dir);

// thread_stacks.c: [fixes] thread_stacks
void thread_stacks_install(int stack_kb, int game_stack_kb);
void thread_stacks_tick(void);                 // worker thread

// memory_log.c: [diagnostics] memory_log
void memory_log_install(int mode);
void memory_log_tick(void);                    // worker thread
void memory_describe(char* out, size_t cap);   // one line about the address space, no heap use
