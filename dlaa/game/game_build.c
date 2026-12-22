#include "game_build.h"
#include <string.h>

// Steam build 26635214, CL 29795 (2026-12-10)
#define BUILD_STAMP 0x6AF67D46u
#define BUILD_IMAGE 0x014BB000u

uintptr_t g_base;

int game_build_known(void)
{
    const IMAGE_DOS_HEADER* dos;
    const IMAGE_NT_HEADERS* nt;
    g_base = (uintptr_t)GetModuleHandleA(NULL);
    dos = (const IMAGE_DOS_HEADER*)g_base;
    nt = (const IMAGE_NT_HEADERS*)(g_base + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp == BUILD_STAMP && nt->OptionalHeader.SizeOfImage == BUILD_IMAGE) {
        logf_("build: Steam build 26635214 at 0x%08X", (unsigned)g_base);
        return 1;
    }
    logf_("build: unknown game build (TimeDateStamp %08lX, SizeOfImage %08lX) - nothing is hooked",
          nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
    return 0;
}

int game_slots_patch(const game_slot* list, int count)
{
    DWORD old;
    int i;
    for (i = 0; i < count; i++) {
        const void* function = (const void*)(g_base + list[i].function);
        const void* now = *(void**)(g_base + list[i].slot);
        const unsigned char* b = (const unsigned char*)function;
        if (now != function) {
            logf_("hook: %s: the slot at RVA 0x%X holds 0x%p - nothing is hooked", list[i].name, list[i].slot, now);
            return 0;
        }
        if (memcmp(function, list[i].start, (size_t)list[i].length)) {
            logf_("hook: %s: RVA 0x%X starts with %02X %02X %02X %02X %02X - nothing is hooked", list[i].name,
                  list[i].function, b[0], b[1], b[2], b[3], b[4]);
            return 0;
        }
    }
    for (i = 0; i < count; i++) {
        void** slot = (void**)(g_base + list[i].slot);
        *list[i].original = *slot;   // before the hook is there: another thread may take it at once
        if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) {
            logf_("hook: %s: VirtualProtect failed (%lu)", list[i].name, GetLastError());
            while (i-- > 0) {        // all or none
                slot = (void**)(g_base + list[i].slot);
                if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) continue;
                InterlockedCompareExchangePointer(slot, *list[i].original, list[i].hook);
                VirtualProtect(slot, sizeof *slot, old, &old);
            }
            return 0;
        }
        InterlockedExchangePointer(slot, list[i].hook);
        VirtualProtect(slot, sizeof *slot, old, &old);
    }
    for (i = 0; i < count; i++) logf_("hook: %s, slot at RVA 0x%X", list[i].name, list[i].slot);
    return 1;
}

int game_call_known(const game_call* c)
{
    const unsigned char* at = (const unsigned char*)(g_base + c->place);
    const unsigned char* call = at + c->length;
    int distance;
    memcpy(&distance, call + 1, 4);
    if (!memcmp(at, c->before, (size_t)c->length) && call[0] == 0xE8 && (uintptr_t)(call + 5) + distance == g_base + c->function &&
        !memcmp((const void*)(g_base + c->function), c->start, sizeof c->start)) return 1;
    logf_("hook: %s: the call at RVA 0x%X is not the known one - nothing is hooked", c->name, c->place + c->length);
    return 0;
}

int game_call_patch(const game_call* c)
{
    unsigned char* call = (unsigned char*)(g_base + c->place + c->length);
    int distance = (int)((uintptr_t)c->hook - (uintptr_t)(call + 5));
    DWORD old;
    if (!game_call_known(c)) return 0;
    *c->original = (void*)(g_base + c->function);
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("hook: %s: VirtualProtect failed (%lu)", c->name, GetLastError());
        return 0;
    }
    memcpy(call + 1, &distance, 4);
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    logf_("hook: %s, call at RVA 0x%X", c->name, c->place + c->length);
    return 1;
}
