// Three ways to hook, without Direct3D knowledge. None of them ever takes a hook away from
// somebody else: what was there is called, and only our own, untouched change is undone.
#pragma once
#include "plugin.h"

// An exported function, by a jump at its start. "original" gets what to call instead of it.
// Returns 0 when the start is not something this can move; the function is then left alone.
int hook_export(void* function, void* hook, void** original, const char* name);

// One slot in the function table of a COM object, for every object that shares the table.
// The change is permanent.
typedef struct {
    void* hook;
    const char* name;
    struct { void** table; void* original; } entry[8];
    volatile LONG count;
} slot_hook;
int slot_patch(slot_hook* h, void* object, int index);
void* slot_original(const slot_hook* h, void* object);

// The whole function table of one object, for a while: the object is pointed at a table of ours.
// Slots without a hook jump through the original table.
#define SHADOW_SLOTS 256
typedef struct { int index; void* hook; } shadow_slot;
typedef struct {
    void* object;
    void** original;       // the live table; read it at every call
    int installed;
    int slots;
    void** table;          // ours: SHADOW_SLOTS pointers
    void** expected;       // copy of ours, to see changes by somebody else
} shadow;
int shadow_install(shadow* s, void* object, int slots, const shadow_slot* hooks, int count);
int shadow_remove(shadow* s);   // 0 when it had to stay
int shadow_changed_slot(const shadow* s);   // first slot somebody changed, or -1
