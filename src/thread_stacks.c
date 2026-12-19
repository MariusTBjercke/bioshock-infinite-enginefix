// [fixes] thread_stacks (docs/fixes/thread-stacks.md).
//
// The exe's PE header asks for 5,000,000 bytes of stack, reserved and committed, for every
// thread that does not name a size. The graphics driver starts over a hundred threads in the
// game, so close to 1 GB of the 4 GB address space goes to stacks that are hardly used.
// Threads that leave the reserve to that default get a smaller one here, and threads that name
// a size get about that size.

#include <windows.h>
#include "enginefix.h"

#define DEFAULT_RESERVE  (5u * 1024 * 1024)   // what the header's 5,000,000 becomes
#define LOW_RESERVE      (512u * 1024)
#define COMMIT           (64u * 1024)         // first part; the rest is committed as it is used

typedef LONG (NTAPI *create_thread_t)(PHANDLE out, ACCESS_MASK access, void* attributes,
    HANDLE process, void* start, void* arg, ULONG flags, SIZE_T zero_bits, SIZE_T commit,
    SIZE_T reserve, void* list);

static create_thread_t g_create;
static SIZE_T g_stack, g_gameStack;
static volatile LONG g_shrunk, g_savedKb, g_kept, g_failed;

static SIZE_T round_up(SIZE_T n, SIZE_T to) { return (n + to - 1) / to * to; }

static LONG NTAPI hk_create(PHANDLE out, ACCESS_MASK access, void* attributes, HANDLE process,
    void* start, void* arg, ULONG flags, SIZE_T zero_bits, SIZE_T commit, SIZE_T reserve, void* list)
{
    SIZE_T r, c;
    LONG status;
    if (process != GetCurrentProcess() || (reserve && commit)) {
        InterlockedIncrement(&g_kept);
        return g_create(out, access, attributes, process, start, arg, flags, zero_bits, commit, reserve, list);
    }
    c = commit ? commit : COMMIT;
    r = (uintptr_t)start >= g_base && (uintptr_t)start < g_end ? g_gameStack : g_stack;
    // A named reserve is raised to the header's 5 MB as well, because the header also commits
    // 5 MB. Give the thread what it asked for, within reason.
    if (reserve) r = reserve < LOW_RESERVE ? LOW_RESERVE : round_up(reserve, 64 * 1024);
    // A named commit size is what the thread said it needs: leave room on top of it.
    if (commit && r < commit + 512 * 1024) r = round_up(commit + 512 * 1024, 64 * 1024);
    if (r >= DEFAULT_RESERVE) {
        InterlockedIncrement(&g_kept);
        return g_create(out, access, attributes, process, start, arg, flags, zero_bits, commit, reserve, list);
    }
    status = g_create(out, access, attributes, process, start, arg, flags, zero_bits, c, r, list);
    if (status < 0) {
        InterlockedIncrement(&g_failed);
        return g_create(out, access, attributes, process, start, arg, flags, zero_bits, commit, reserve, list);
    }
    InterlockedIncrement(&g_shrunk);
    InterlockedExchangeAdd(&g_savedKb, (LONG)((DEFAULT_RESERVE - r) >> 10));
    return status;
}

// Logs when the count has settled, not once per thread.
void thread_stacks_tick(void)
{
    static LONG seen, logged;
    static DWORD changed;
    LONG n = g_shrunk;
    if (!g_create) return;
    if (n != seen) { seen = n; changed = GetTickCount(); return; }
    if (n == logged || GetTickCount() - changed < 3000) return;
    logged = n;
    logf_("fix: thread stacks: %ld threads started with a smaller stack so far, %ld MB less reserved "
          "in all (ended threads included); %ld kept their size, %ld refused the smaller one",
          n, g_savedKb >> 10, g_kept, g_failed);
}

static SIZE_T clamp_kb(int kb, int low)
{
    if (kb < low) kb = low;
    if (kb > 5120) kb = 5120;
    return round_up((SIZE_T)kb * 1024, 64 * 1024);
}

void thread_stacks_install(int stack_kb, int game_stack_kb)
{
    g_stack = clamp_kb(stack_kb, 512);
    g_gameStack = clamp_kb(game_stack_kb, 1024);
    g_create = (create_thread_t)hook_syscall("NtCreateThreadEx", (void*)hk_create);
    logf_("fix: thread stacks %s (%lu KB, the game's own threads %lu KB, was 5120 KB)",
          g_create ? "on" : "NOT installed", (unsigned long)(g_stack >> 10), (unsigned long)(g_gameStack >> 10));
}
