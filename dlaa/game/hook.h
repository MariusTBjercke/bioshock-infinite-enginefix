// A hook on the whole function table of one COM object, for a while: the object is pointed at a
// table of ours. Slots without a hook jump through the original table. It never takes a hook away
// from somebody else: only our own, untouched change is undone.
#pragma once
#include "plugin.h"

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
