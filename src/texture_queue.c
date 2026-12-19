// Limits how much texture data the game reads at once.
//
// The texture streamer allocates the memory for every texture it wants and then queues the disk
// reads. Its own limit for this (10 MB) counts the size a texture has now, not the size it will
// get, so after a load, when every texture is small, it asks for everything at once: 1.4 GB with
// a texture pack, in an address space of 4 GB. The streamer calls one function to start a size
// change, and that function has a way out for "not now": the texture keeps its mark and comes
// back in a later round, most important first. The hook takes that way out while too much is
// under way. It never waits: the rendering thread frees the memory. docs/fixes/texture-queue.md

#include "enginefix.h"

#define RVA_START_CHANGE 0x3A2F10   // thiscall (texture, mips, budget, force), returns "under way"
static const DWORD k_calls[] = { 0x3A3E6D, 0x3A3F47, 0x3A40BC };   // its three callers

#define LOW_FREE_MB  1024           // under this much free address space
#define LOW_LIMIT_MB 64             // the limit is this

// The streamer: how often it ran, and its list of textures.
#define S_ROUND 0x000C
#define S_LIST  0x18FC
#define S_COUNT 0x1900

// One entry in the list.
#define T_SIZE      0x78
#define T_TEXTURE   0x10
#define T_BYTES     0x14            // size in bytes by number of mips
#define T_RESIDENT  0x6D            // mips now, asked for, wanted
#define T_REQUESTED 0x6E
#define T_WANTED    0x6F
#define T_FLAGS     0x76            // 4: a change is under way
#define UNDER_WAY   4

typedef unsigned (__fastcall *start_change_t)(BYTE* streamer, int edx, BYTE* t, int mips,
                                              void* budget, int force);

static start_change_t g_start;
static DWORD g_limit, g_round, g_allowed, g_now;   // game thread only
static volatile LONG g_peak, g_waits;

static DWORD growth(const BYTE* t, int from, int to)
{
    const DWORD* bytes = (const DWORD*)(t + T_BYTES);
    return to > from && bytes[to] > bytes[from] ? bytes[to] - bytes[from] : 0;
}

static void new_round(const BYTE* streamer)
{
    const BYTE* t = *(const BYTE* const*)(streamer + S_LIST);
    int n = *(const int*)(streamer + S_COUNT);
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof ms;
    g_allowed = g_limit;
    if (GlobalMemoryStatusEx(&ms) && ms.ullAvailVirtual < (ULONGLONG)LOW_FREE_MB << 20 &&
        g_allowed > LOW_LIMIT_MB << 20) g_allowed = LOW_LIMIT_MB << 20;
    g_now = 0;
    for (; n > 0; n--, t += T_SIZE)
        if (*(const DWORD*)(t + T_TEXTURE) && (*(const WORD*)(t + T_FLAGS) & UNDER_WAY))
            g_now += growth(t, (signed char)t[T_RESIDENT], (signed char)t[T_REQUESTED]);
}

static unsigned __fastcall hk_start_change(BYTE* streamer, int edx, BYTE* t, int mips,
                                           void* budget, int force)
{
    WORD flags = *(WORD*)(t + T_FLAGS);
    DWORD more = growth(t, (signed char)t[T_RESIDENT], mips);
    unsigned result;
    if (!more || (flags & UNDER_WAY)) return g_start(streamer, edx, t, mips, budget, force);
    if (*(DWORD*)(streamer + S_ROUND) != g_round) {
        g_round = *(DWORD*)(streamer + S_ROUND);
        new_round(streamer);
    }
    if (g_now && g_now + more > g_allowed) {
        t[T_WANTED] = (BYTE)mips;   // as the function does before its own way out
        InterlockedIncrement(&g_waits);
        return 0;
    }
    result = g_start(streamer, edx, t, mips, budget, force);
    if (result) {
        g_now += more;
        if ((LONG)g_now > g_peak) g_peak = (LONG)g_now;
    }
    return result;
}

void texture_queue_install(int limit_mb)
{
    const int calls = sizeof k_calls / sizeof k_calls[0];
    int i;
    DWORD old;
    if (limit_mb < LOW_LIMIT_MB) limit_mb = LOW_LIMIT_MB;
    if (limit_mb > 2000) limit_mb = 2000;
    g_limit = (DWORD)limit_mb << 20;
    g_start = (start_change_t)(g_base + RVA_START_CHANGE);
    for (i = 0; i < calls; i++) {
        const BYTE* at = (const BYTE*)(g_base + k_calls[i]);
        if (at[0] != 0xE8 || *(const DWORD*)(at + 1) != RVA_START_CHANGE - (k_calls[i] + 5)) {
            logf_("fix: texture queue: the code at RVA 0x%X is not as expected, left alone", k_calls[i]);
            return;
        }
    }
    for (i = 0; i < calls; i++) {
        BYTE* at = (BYTE*)(g_base + k_calls[i]);
        if (!VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old)) {
            logf_("fix: texture queue: cannot write (%lu), %d of %d calls hooked", GetLastError(), i, calls);
            return;
        }
        *(DWORD*)(at + 1) = (DWORD)(uintptr_t)hk_start_change - (DWORD)(uintptr_t)(at + 5);
        VirtualProtect(at, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, 5);
    }
    logf_("fix: texture queue: at most %d MB at once, %d MB under %d MB free", limit_mb,
          LOW_LIMIT_MB, LOW_FREE_MB);
}

// One line after a burst: how much was under way at most and how many starts had to wait.
void texture_queue_tick(void)
{
    static LONG seen;
    static int quiet;
    LONG waits = g_waits;
    if (waits != seen) { seen = waits; quiet = 0; return; }
    if (!waits || ++quiet < 8) return;   // two seconds without a wait
    logf_("fix: texture queue: %ld starts waited, at most %ld MB at once", waits, g_peak >> 20);
    InterlockedExchangeAdd(&g_waits, -waits);
    InterlockedExchange(&g_peak, 0);
    seen = g_waits;
    quiet = 0;
}
