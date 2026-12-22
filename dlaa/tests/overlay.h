// Other programs' hooks, for the stand-in.
#pragma once
#include <windows.h>
#include <stdio.h>
#include <string.h>

// Length of an instruction as they stand at the start of functions; 0 when it is not one of those.
static int instruction_length(const unsigned char* p)
{
    int n;
    switch (p[0]) {
    case 0x6A: return 2;
    case 0x68: case 0xA1: return 5;
    case 0x64: return p[1] == 0xA1 ? 6 : 0;
    case 0x8B: case 0x89: case 0x33: case 0x31: case 0x85: case 0x3B: case 0x8D: case 0xFF: n = 2; break;
    case 0x83: case 0x80: n = 3; break;
    case 0x81: n = 6; break;
    default: return p[0] >= 0x50 && p[0] <= 0x5F ? 1 : 0;
    }
    if (p[0] == 0xFF && (p[1] & 0x38) != 0x30) return 0;   // only push
    if ((p[1] & 0xC7) == 0x05) return n + 4;
    if ((p[1] & 0xC0) != 0xC0 && (p[1] & 7) == 4) n++;
    return n + ((p[1] & 0xC0) == 0x40 ? 1 : (p[1] & 0xC0) == 0x80 ? 4 : 0);
}

// A jump at the start of a function. Returns what to call instead of the function.
static void* jump_hook(void* function, void* hook)
{
    unsigned char* at = (unsigned char*)function;
    unsigned char* tramp = (unsigned char*)VirtualAlloc(NULL, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    DWORD old;
    int n = 0, k;
    while (n < 5) {
        k = instruction_length(at + n);
        if (!k) { printf("  FAIL  cannot hook a function that starts with %02X %02X %02X %02X\n", at[0], at[1], at[2], at[3]); ExitProcess(1); }
        n += k;
    }
    memcpy(tramp, at, (size_t)n);
    tramp[n] = 0xE9;
    *(int*)(tramp + n + 1) = (int)(at + n - (tramp + n + 5));
    VirtualProtect(at, 16, PAGE_EXECUTE_READWRITE, &old);
    at[0] = 0xE9;
    *(int*)(at + 1) = (int)((unsigned char*)hook - (at + 5));
    VirtualProtect(at, 16, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 16);
    return tramp;
}

static void* swap_slot(void* object, int index, void* hook)
{
    void** slot = *(void***)object + index;
    void* was = *slot;
    DWORD old;
    VirtualProtect(slot, sizeof *slot, PAGE_EXECUTE_READWRITE, &old);
    *slot = hook;
    VirtualProtect(slot, sizeof *slot, old, &old);
    return was;
}

// The way Steam's overlay does it (read from a crash dump of the game): the real function and
// whatever is in the slot both get a jump to the same hook, and there is one "original", that of
// the last. With somebody's function in the slot this is a circle.
static void hook_like_steam(void* real, void* in_slot, void* hook, void** original)
{
    *original = jump_hook(real, hook);
    if (in_slot != real) *original = jump_hook(in_slot, hook);
}
