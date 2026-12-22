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
