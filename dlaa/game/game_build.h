// The one build of the game this plugin knows, and changes to function tables in the exe.
#pragma once
#include "plugin.h"

extern uintptr_t g_base;       // BioShockInfinite.exe in memory

int game_build_known(void);    // logs the build; 0 when it is another one

// One slot in a table in the exe's own data. "start" is how the function in it begins.
typedef struct {
    const char* name;
    UINT slot, function;       // RVAs
    int length;
    unsigned char start[8];
    void* hook;
    void** original;
} game_slot;
int game_slots_patch(const game_slot* list, int count);   // all of them or none

// One call instruction (E8) in the exe's code. "before" is the code in front of it, "start" how the
// called function begins.
typedef struct {
    const char* name;
    UINT place;                // RVA of "before"
    int length;                // of "before"; the call follows at once
    UINT function;             // RVA
    unsigned char before[4], start[8];
    void* hook;
    void** original;
} game_call;
int game_call_known(const game_call* c);
int game_call_patch(const game_call* c);   // only while the plugin is loaded: nobody runs that code yet
