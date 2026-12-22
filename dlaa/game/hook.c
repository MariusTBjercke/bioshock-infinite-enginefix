#include "hook.h"
#include <string.h>

static int readable_slots(void** table)
{
    MEMORY_BASIC_INFORMATION mbi;
    char* at = (char*)table;
    char* end = at + SHADOW_SLOTS * sizeof(void*);
    while (at < end) {
        if (!VirtualQuery(at, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) break;
        at = (char*)mbi.BaseAddress + mbi.RegionSize;
    }
    if (at > end) at = end;
    return at <= (char*)table ? 0 : (int)((at - (char*)table) / sizeof(void*));
}

int shadow_install(shadow* s, void* object, int slots, const shadow_slot* hooks, int count)
{
    void** current = *(void***)object;
    unsigned char* thunks;
    DWORD old;
    int i, readable;

    // Still there from last time, maybe below somebody else's table.
    if (s->installed && s->object == object && current != s->original) return 1;
    if (s->installed && s->object != object) {
        logf_("hook: still in place on an earlier device - not hooking another one");
        return 0;
    }
    if (s->object != object || s->original != current) {
        // One page of "jmp [original + slot]" and one table per object. An earlier one is never
        // freed: a call may still be on its way through it. This happens once per device.
        readable = readable_slots(current);
        if (readable < slots) {
            logf_("hook: the function table has only %d readable slots", readable);
            return 0;
        }
        thunks = (unsigned char*)VirtualAlloc(NULL, 8192,
                                              MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!thunks) return 0;
        s->table = (void**)(thunks + 4096);
        s->expected = s->table + SHADOW_SLOTS;
        // [thunks: 2 KB, padded to a page of its own][our table: 1 KB][copy: 1 KB]
        for (i = 0; i < SHADOW_SLOTS; i++) {
            unsigned char* t = thunks + i * 8;
            t[0] = 0xFF; t[1] = 0x25;
            *(void***)(t + 2) = current + (i < readable ? i : 0);
            t[6] = t[7] = 0xCC;
            s->table[i] = t;
        }
        for (i = 0; i < count; i++) s->table[hooks[i].index] = hooks[i].hook;
        memcpy(s->expected, s->table, SHADOW_SLOTS * sizeof(void*));
        VirtualProtect(thunks, 4096, PAGE_EXECUTE_READ, &old);
        FlushInstructionCache(GetCurrentProcess(), thunks, 4096);
        s->object = object;
        s->original = current;
        s->slots = slots;
    }
    s->installed = InterlockedCompareExchangePointer((void**)object, s->table, current) == current;
    return s->installed;
}

int shadow_changed_slot(const shadow* s)
{
    int i;
    for (i = 0; i < SHADOW_SLOTS; i++)
        if (s->table[i] != s->expected[i]) return i;
    return -1;
}

int shadow_remove(shadow* s)
{
    if (!s->installed) return 1;
    // Somebody hooked on top of ours, in the table or by a table of their own. Going away would
    // take their hook too, so ours stays and only passes calls on.
    if (shadow_changed_slot(s) >= 0) return 0;
    if (InterlockedCompareExchangePointer((void**)s->object, s->original, s->table) != s->table)
        return 0;
    s->installed = 0;
    return 1;
}
