// [diagnostics] memory_log (docs/fixes/memory-log.md): how full the 32-bit address space is.
// 1 logs it every minute and when it runs low. 2 also logs which code reserved the large
// blocks. Nothing here changes what the game does.

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "enginefix.h"

#define LARGE        (1u << 20)   // blocks from this size are attributed (memory_log=2)
#define MAX_OWNERS   48
#define SKIP_MODULES 6

typedef LONG (NTAPI *allocate_t)(HANDLE process, void** base, ULONG_PTR zero_bits, SIZE_T* size,
                                 ULONG type, ULONG protect);

static int g_on, g_owners;
static allocate_t g_allocate;
static DWORD g_owner[0x10000];     // caller per 64 KB address, written when a block is reserved
static struct { uintptr_t from, to; } g_skip[SKIP_MODULES];   // system code, never the owner
static int g_skips;

static unsigned avail_mb(void)
{
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof ms;
    return GlobalMemoryStatusEx(&ms) ? (unsigned)(ms.ullAvailVirtual >> 20) : 0;
}

// Walks the address space. "largest" matters as much as "free": one allocation needs one block.
// Uses no heap, so the crash filter can call it.
void memory_describe(char* out, size_t cap)
{
    MEMORY_BASIC_INFORMATION mbi;
    ULONGLONG priv = 0, mapped = 0, image = 0, reserved = 0, free_ = 0, largest = 0;
    uintptr_t at = 0;
    unsigned blocks = 0;
    while (VirtualQuery((LPCVOID)at, &mbi, sizeof mbi)) {
        uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            free_ += mbi.RegionSize;
            blocks++;
            if (mbi.RegionSize > largest) largest = mbi.RegionSize;
        } else if (mbi.State == MEM_RESERVE) reserved += mbi.RegionSize;
        else if (mbi.Type == MEM_PRIVATE) priv += mbi.RegionSize;
        else if (mbi.Type == MEM_MAPPED) mapped += mbi.RegionSize;
        else image += mbi.RegionSize;
        if (next <= at) break;   // end of the address space
        at = next;
    }
    sprintf_s(out, cap, "free %u MB (largest block %.1f MB, %u blocks), private %u, mapped %u, "
              "image %u, reserved %u MB", (unsigned)(free_ >> 20), largest / 1048576.0, blocks,
              (unsigned)(priv >> 20), (unsigned)(mapped >> 20), (unsigned)(image >> 20),
              (unsigned)(reserved >> 20));
}

// ---- owners of large blocks (memory_log=2) -------------------------------

static int skipped(uintptr_t a)
{
    int i;
    for (i = 0; i < g_skips; i++) if (a >= g_skip[i].from && a < g_skip[i].to) return 1;
    return 0;
}

static int is_return_address(uintptr_t a)
{
    MEMORY_BASIC_INFORMATION mbi;
    const unsigned char* p = (const unsigned char*)a;
    if (a < 0x10000 || skipped(a) || !VirtualQuery((LPCVOID)(a - 6), &mbi, sizeof mbi)) return 0;
    if (mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE ||
        !(mbi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return 0;
    return p[-5] == 0xE8 || p[-2] == 0xFF || p[-3] == 0xFF || p[-6] == 0xFF;   // after a call
}

// The nearest caller outside the system's own memory code. A stack scan, not an unwind: a stale
// value can win, so read the owner lines as a strong hint.
static LONG NTAPI hk_allocate(HANDLE process, void** base, ULONG_PTR zero_bits, SIZE_T* size,
                              ULONG type, ULONG protect)
{
    LONG status = g_allocate(process, base, zero_bits, size, type, protect);
    if (status >= 0 && (type & MEM_RESERVE) && process == GetCurrentProcess() && *size >= LARGE) {
        const DWORD* sp = (const DWORD*)(void*)&process;
        const DWORD* top = (const DWORD*)(uintptr_t)__readfsdword(4);
        DWORD owner = 0;
        int i;
        for (i = 0; i < 384 && sp + i < top; i++)
            if (sp[i] != *size && is_return_address(sp[i])) { owner = sp[i]; break; }
        g_owner[(uintptr_t)*base >> 16] = owner;
    }
    return status;
}

static void log_owners(void)
{
    static struct { DWORD owner; unsigned count; ULONGLONG bytes; } o[MAX_OWNERS];
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t at = 0, block = 0;
    ULONGLONG size = 0;
    int n = 0, i, j, guard = 0, more = 1;
    while (more) {
        more = VirtualQuery((LPCVOID)at, &mbi, sizeof mbi) != 0;
        if (!more || mbi.State == MEM_FREE || (uintptr_t)mbi.AllocationBase != block) {
            if (block && size >= LARGE) {
                DWORD who = guard ? 1 : g_owner[block >> 16];   // a guard page marks a stack
                for (i = 0; i < n && o[i].owner != who; i++) {}
                if (i == n && n < MAX_OWNERS) { o[n].owner = who; o[n].count = 0; o[n].bytes = 0; n++; }
                if (i < n) { o[i].count++; o[i].bytes += size; }
            }
            block = more && mbi.State != MEM_FREE && mbi.Type == MEM_PRIVATE ? (uintptr_t)mbi.AllocationBase : 0;
            size = 0;
            guard = 0;
        }
        if (more) {
            uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
            if (block) {
                size += mbi.RegionSize;
                if (mbi.State == MEM_COMMIT && (mbi.Protect & PAGE_GUARD)) guard = 1;
            }
            if (next <= at) more = 0;
            at = next;
        }
    }
    for (i = 0; i < n && i < 12; i++) {
        char who[MAX_PATH + 16];
        int best = i;
        for (j = i + 1; j < n; j++) if (o[j].bytes > o[best].bytes) best = j;
        if (best != i) {
            DWORD ow = o[i].owner; unsigned c = o[i].count; ULONGLONG b = o[i].bytes;
            o[i] = o[best];
            o[best].owner = ow; o[best].count = c; o[best].bytes = b;
        }
        if (o[i].bytes < 8ull << 20) break;
        if (o[i].owner == 1) strcpy_s(who, sizeof who, "thread stacks");
        else if (!o[i].owner) strcpy_s(who, sizeof who, "unknown (before the hook, or not through NtAllocateVirtualMemory)");
        else where_is(o[i].owner, who, sizeof who);
        logf_("memory:   %4u MB in %3u blocks: %s", (unsigned)(o[i].bytes >> 20), o[i].count, who);
    }
}

static void log_memory(const char* when)
{
    char text[256];
    memory_describe(text, sizeof text);
    logf_("memory: %s: %s", when, text);
    if (g_owners) log_owners();
}

// ---- worker --------------------------------------------------------------

// Every 250 ms from the worker. The full walk runs only when a line is written.
void memory_log_tick(void)
{
    static const unsigned limits[] = { 2048, 1024, 512, 256, 128, 64 };
    static DWORD lastLine;
    static unsigned lowest = 0xFFFFFFFFu;
    static int level;
    DWORD now = GetTickCount();
    unsigned mb;
    char when[64];
    int l;
    if (!g_on) return;
    mb = avail_mb();
    if (mb < lowest) lowest = mb;
    for (l = 0; l < (int)(sizeof limits / sizeof limits[0]) && mb < limits[l]; l++) {}
    if (l > level) {
        sprintf_s(when, sizeof when, "under %u MB free", limits[l - 1]);
        log_memory(when);
        lastLine = now;
    }
    if (l > level || (level && mb > limits[level - 1] + 64)) level = l;   // 64 MB: no flapping
    if (!lastLine || now - lastLine >= 60000) {
        sprintf_s(when, sizeof when, "lowest so far %u MB", lowest);
        log_memory(when);
        lastLine = now;
    }
}

void memory_log_install(int mode)
{
    static const char* const names[SKIP_MODULES] = { "ntdll.dll", "kernelbase.dll", "kernel32.dll",
                                                     "ucrtbase.dll", "msvcrt.dll", NULL };
    int i;
    g_on = 1;
    if (mode < 2) return;
    for (i = 0; i < SKIP_MODULES; i++) {
        MEMORY_BASIC_INFORMATION mbi;
        // The last entry is this plugin itself.
        HMODULE m = NULL;
        if (names[i]) m = GetModuleHandleA(names[i]);
        else if (VirtualQuery((LPCVOID)(uintptr_t)&memory_log_install, &mbi, sizeof mbi)) m = (HMODULE)mbi.AllocationBase;
        if (m) {
            IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)m;
            IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)((char*)m + dos->e_lfanew);
            g_skip[g_skips].from = (uintptr_t)m;
            g_skip[g_skips++].to = (uintptr_t)m + nt->OptionalHeader.SizeOfImage;
        }
    }
    g_allocate = (allocate_t)hook_syscall("NtAllocateVirtualMemory", (void*)hk_allocate);
    g_owners = g_allocate != NULL;
    logf_("memory: owners of large blocks %s", g_owners ? "on" : "NOT installed");
}
