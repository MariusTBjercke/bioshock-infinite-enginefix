// Stand-in for the game: the same stack sizes in its PE header (see build.bat) and threads
// created the ways the game and the driver create them. Exits 1 when a check fails.

#include <windows.h>
#include <process.h>
#include <stdio.h>

#define THREADS 60

static HANDLE g_go;
static volatile LONG g_ready, g_sum;
static int g_failed;

static unsigned free_mb(void)
{
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatusEx(&ms);
    return (unsigned)(ms.ullAvailVirtual >> 20);
}

#pragma warning(disable: 4717 6262)
static __declspec(noinline) int dig(int kb)   // uses about kb KB of stack
{
    volatile char page[1024];
    page[0] = (char)kb;
    return kb <= 1 ? page[0] : dig(kb - 1) + page[0];
}

static unsigned __stdcall body(void* kb)
{
    InterlockedExchangeAdd(&g_sum, dig((int)(INT_PTR)kb));
    InterlockedIncrement(&g_ready);
    WaitForSingleObject(g_go, INFINITE);
    return 0;
}

static unsigned run(const char* what, unsigned stack, unsigned flags, int kb)
{
    HANDLE h[THREADS];
    unsigned before = free_mb(), used;
    int i;
    g_ready = 0;
    ResetEvent(g_go);
    for (i = 0; i < THREADS; i++) h[i] = (HANDLE)_beginthreadex(NULL, stack, body, (void*)(INT_PTR)kb, flags, NULL);
    while (g_ready < THREADS) Sleep(5);
    used = before - free_mb();
    SetEvent(g_go);
    WaitForMultipleObjects(THREADS, h, TRUE, INFINITE);
    for (i = 0; i < THREADS; i++) CloseHandle(h[i]);
    printf("%-42s %4u MB for %d threads\n", what, used, THREADS);
    return used;
}

static void check(const char* what, int ok)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failed = 1;
}

int main(void)
{
    unsigned a, b, c, d, i;
    void* big[8];
    g_go = CreateEventA(NULL, TRUE, FALSE, NULL);
    a = run("without the plugin, default size", 0, 0, 64);
    if (!LoadLibraryA("build\\test\\bioshock_infinite_enginefix.asi")) { printf("cannot load the plugin\n"); return 1; }
    b = run("with it, default size, 900 KB used", 0, 0, 900);
    c = run("with it, 3 MB commit asked, 2900 KB used", 3 << 20, 0, 2900);
    d = run("with it, 256 KB reserve asked (floor 512)", 256 << 10, STACK_SIZE_PARAM_IS_A_RESERVATION, 64);
    check("default threads take 5 MB without the plugin", a >= THREADS * 5);
    check("game threads take 2 MB with it", b >= THREADS * 2 && b < THREADS * 3);
    check("an asked commit size still fits", c >= THREADS * 3 && c < THREADS * 5);
    check("a small asked reserve is honoured", d <= THREADS);
    for (i = 0; i < 8; i++) big[i] = VirtualAlloc(NULL, 8 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Sleep(6500);   // the worker's first lines
    for (i = 0; i < 8; i++) VirtualFree(big[i], 0, MEM_RELEASE);
    return g_failed;
}
