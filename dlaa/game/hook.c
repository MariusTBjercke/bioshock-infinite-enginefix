#include "hook.h"
#include <intrin.h>
#include <string.h>

static SRWLOCK g_lock = SRWLOCK_INIT;

// ---- exports ------------------------------------------------------------

int hook_export(void* function, void* hook, void** original, const char* name)
{
    static const unsigned char prologue[5] = { 0x8B, 0xFF, 0x55, 0x8B, 0xEC };
    unsigned char* at = (unsigned char*)function;
    unsigned char* tramp;
    LONG64 was, now;
    DWORD old;
    int jump;

    if (!at) return 0;
    // Windows' own functions start with five bytes made to be replaced. A jump there means that
    // somebody hooked first: then our "original" is the target of that jump.
    jump = at[0] == 0xE9;
    if (!jump && memcmp(at, prologue, sizeof prologue)) {
        logf_("hook: %s starts with %02X %02X %02X - left alone", name, at[0], at[1], at[2]);
        return 0;
    }
    tramp = (unsigned char*)VirtualAlloc(NULL, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;
    was = *(volatile LONG64*)at;
    if (jump) {
        tramp[0] = 0xE9;
        *(int*)(tramp + 1) = (int)(at + 5 + *(int*)(at + 1) - (tramp + 5));
    } else {
        memcpy(tramp, at, 5);
        tramp[5] = 0xE9;
        *(int*)(tramp + 6) = (int)(at + 5 - (tramp + 10));
    }
    if (!VirtualProtect(at, 8, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("hook: VirtualProtect on %s failed (%lu)", name, GetLastError());
        return 0;
    }
    // Known before the jump is there: another thread may take it at once.
    *original = tramp;
    // One eight byte write, so a thread running through sees the old or the new code.
    now = was;
    ((unsigned char*)&now)[0] = 0xE9;
    *(int*)((unsigned char*)&now + 1) = (int)((unsigned char*)hook - (at + 5));
    jump = _InterlockedCompareExchange64((volatile LONG64*)at, now, was) == was;
    VirtualProtect(at, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 8);
    if (!jump) {
        logf_("hook: %s changed while it was being hooked - left alone", name);
        return 0;
    }
    logf_("hook: %s", name);
    return 1;
}

// ---- one slot -----------------------------------------------------------

int slot_patch(slot_hook* h, void* object, int index)
{
    void** table = *(void***)object;
    void** slot = table + index;
    DWORD old;
    LONG i;
    int ok = 0;

    AcquireSRWLockExclusive(&g_lock);
    // Once per table. The slot may hold somebody else's hook by now, and that one calls ours:
    // patching again would make a circle.
    for (i = 0; i < h->count; i++)
        if (h->entry[i].table == table) { ok = 1; goto done; }
    if (*slot == h->hook) { ok = 1; goto done; }   // a copy of a table that has our hook
    if (h->count >= (LONG)(sizeof h->entry / sizeof h->entry[0])) goto done;
    if (!VirtualProtect(slot, sizeof *slot, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("hook: %s: table is not writable (%lu)", h->name, GetLastError());
        goto done;
    }
    // The entry first: another thread may come through the slot at once.
    h->entry[h->count].table = table;
    h->entry[h->count].original = *slot;
    MemoryBarrier();
    h->count++;
    InterlockedExchangePointer(slot, h->hook);
    VirtualProtect(slot, sizeof *slot, old, &old);
    logf_("hook: %s (table 0x%p slot %d, before: 0x%p)", h->name, (void*)table, index,
          h->entry[h->count - 1].original);
    ok = 1;
done:
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

void* slot_original(const slot_hook* h, void* object)
{
    void** table = *(void***)object;
    LONG i, n = h->count;
    for (i = 0; i < n; i++)
        if (h->entry[i].table == table) return h->entry[i].original;
    return h->entry[0].original;   // the object has a copy of a patched table
}

// ---- a whole table ------------------------------------------------------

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
