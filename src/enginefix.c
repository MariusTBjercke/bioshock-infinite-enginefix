// BioShock Infinite Engine Fix - an .asi plugin for BioShock Infinite: Legacy Edition (x86).
//
// An ASI loader in Binaries\Win32 loads it before the game starts its threads. It writes
// bioshock_infinite_enginefix.log next to itself, reads bioshock_infinite_enginefix.ini, and
// logs plus dumps unhandled crashes. Nothing on disk is changed.
//
// The exe has ASLR: write every game address as an RVA from g_base.
// What each part does and how it was verified: docs/fixes/README.md.

#define WIN32_LEAN_AND_MEAN
#define PSAPI_VERSION 2   // GetProcessMemoryInfo from kernel32 (K32...), no psapi.lib
#include <windows.h>
#include <psapi.h>
#include <dbghelp.h>      // MINIDUMP_* types only; MiniDumpWriteDump is resolved at run time
#include <intrin.h>
#include <share.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "version.h"
#include "enginefix.h"

#define GAME_EXE        "BioShockInfinite.exe"
#define FILE_STEM       "bioshock_infinite_enginefix"

// Known builds: PE TimeDateStamp and SizeOfImage of the exe, and Version.ini's Changelist.
typedef struct {
    const char* name;
    DWORD stamp;
    DWORD image_size;
    int change;
} known_build;

static const known_build k_builds[] = {
    { "Steam build 26635214, CL 29795 (2026-12-10)", 0x6AF67D46u, 0x014BB000u, 29795 },
};

static HMODULE   g_self;
uintptr_t        g_base;          // BioShockInfinite.exe in memory
uintptr_t        g_end;           // first byte after it
int              g_build = -1;    // index into k_builds, -1 = not recognised
static volatile LONG g_running;

static char g_dir[MAX_PATH];      // folder of this plugin
static char g_ini[MAX_PATH];
static char g_logPath[MAX_PATH];
static char g_prevLogPath[MAX_PATH];
static FILE* g_log;
static CRITICAL_SECTION g_logLock;

static int cfg_enabled = 1;         // [general] enabled
static int cfg_log = 1;             // [general] log
static int cfg_thread_stacks = 1;   // [fixes] thread_stacks
static int cfg_stack_kb = 1024;     // [fixes] thread_stack_kb
static int cfg_game_stack_kb = 2048;// [fixes] game_thread_stack_kb
static int cfg_ui_images = 1;       // [fixes] ui_image_size
static int cfg_prompt_icon = 1;     // [fixes] prompt_icon
static int cfg_driver_leak = 1;     // [fixes] driver_leak
static int cfg_texture_mb = 256;    // [fixes] texture_load_mb
static int cfg_voxophones = 1;      // [subtitles] voxophones
static int cfg_vox_colour;          // [subtitles] voxophone_color, RRGGBB
static int cfg_quicksave;           // [quicksave] enabled
static int cfg_save_key;            // [quicksave] save_key, virtual key code
static int cfg_load_key;            // [quicksave] load_key
static int cfg_keep_save = 1;       // [quicksave] keep
static int cfg_crash_dump = 1;      // [diagnostics] crash_dump: 0 off, 1 small dump, 2 full dump
static int cfg_memory_log = 1;      // [diagnostics] memory_log: 0 off, 1 address space, 2 + owners
// ---- logging ------------------------------------------------------------

void logf_(const char* fmt, ...)
{
    SYSTEMTIME st;
    va_list ap;
    if (!g_log || !cfg_log) return;
    GetLocalTime(&st);
    EnterCriticalSection(&g_logLock);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

// "BioShockInfinite.exe+0x123456" for an address inside a loaded image, "?" otherwise.
void where_is(DWORD addr, char* out, size_t cap)
{
    HMODULE mod = NULL;
    char path[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)(uintptr_t)addr, &mod) && mod &&
        GetModuleFileNameA(mod, path, MAX_PATH)) {
        const char* name = strrchr(path, '\\');
        sprintf_s(out, cap, "%s+0x%X", name ? name + 1 : path, addr - (DWORD)(uintptr_t)mod);
    } else {
        strcpy_s(out, cap, "?");
    }
}

// ---- ini ----------------------------------------------------------------

static void paths_init(void)
{
    char* slash;
    GetModuleFileNameA(g_self, g_dir, MAX_PATH);
    slash = strrchr(g_dir, '\\');
    if (slash) *slash = 0;
    sprintf_s(g_ini, MAX_PATH, "%s\\" FILE_STEM ".ini", g_dir);
    sprintf_s(g_logPath, MAX_PATH, "%s\\" FILE_STEM ".log", g_dir);
    sprintf_s(g_prevLogPath, MAX_PATH, "%s\\" FILE_STEM ".prev.log", g_dir);
}

static int ini_int(const char* sec, const char* key, int def)
{
    return (int)GetPrivateProfileIntA(sec, key, def, g_ini);
}

static int ini_hex(const char* sec, const char* key, int def)
{
    char text[32];
    char* end;
    long v;
    GetPrivateProfileStringA(sec, key, "", text, sizeof text, g_ini);
    v = strtol(text, &end, 16);
    return end == text || v < 0 || v > 0xFFFFFF ? def : (int)v;
}

// "F1" to "F24", or a virtual key code as a number. 0 when it is neither.
static int ini_key(const char* sec, const char* key, const char* def)
{
    char text[32];
    int f, v;
    GetPrivateProfileStringA(sec, key, def, text, sizeof text, g_ini);
    if (text[0] == 'F' || text[0] == 'f') {
        f = atoi(text + 1);
        return f >= 1 && f <= 24 ? VK_F1 + f - 1 : 0;
    }
    v = (int)strtol(text, NULL, 0);
    return v > 0 && v < 255 ? v : 0;
}

static void load_config(void)
{
    cfg_enabled = ini_int("general", "enabled", 1);
    cfg_log = ini_int("general", "log", 1);
    cfg_thread_stacks = ini_int("fixes", "thread_stacks", 1);
    cfg_stack_kb = ini_int("fixes", "thread_stack_kb", 1024);
    cfg_game_stack_kb = ini_int("fixes", "game_thread_stack_kb", 2048);
    cfg_ui_images = ini_int("fixes", "ui_image_size", 1);
    cfg_prompt_icon = ini_int("fixes", "prompt_icon", 1);
    cfg_driver_leak = ini_int("fixes", "driver_leak", 1);
    cfg_texture_mb = ini_int("fixes", "texture_load_mb", 256);
    cfg_voxophones = ini_int("subtitles", "voxophones", 1);
    cfg_vox_colour = ini_hex("subtitles", "voxophone_color", 0xB4C8FF);
    cfg_quicksave = ini_int("quicksave", "enabled", 0);
    cfg_save_key = ini_key("quicksave", "save_key", "F10");
    cfg_load_key = ini_key("quicksave", "load_key", "F11");
    cfg_keep_save = ini_int("quicksave", "keep", 1);
    cfg_crash_dump = ini_int("diagnostics", "crash_dump", 1);
    cfg_memory_log = ini_int("diagnostics", "memory_log", 1);
}

// ---- host and build -----------------------------------------------------

static int host_is_game(void)
{
    char exe[MAX_PATH];
    const char* name;
    if (!GetModuleFileNameA(NULL, exe, MAX_PATH)) return 0;
    name = strrchr(exe, '\\');
    return _stricmp(name ? name + 1 : exe, GAME_EXE) == 0;
}

static IMAGE_NT_HEADERS32* nt_headers(uintptr_t base)
{
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS32* nt;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    nt = (IMAGE_NT_HEADERS32*)(base + (uintptr_t)dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE ? nt : NULL;
}

static IMAGE_SECTION_HEADER* find_section(IMAGE_NT_HEADERS32* nt, const char* name)
{
    IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    WORD i;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, s++)
        if (strncmp((const char*)s->Name, name, IMAGE_SIZEOF_SHORT_NAME) == 0) return s;
    return NULL;
}

// Version.ini next to the exe: Changelist, or 0 when it cannot be read.
static int version_ini_change(void)
{
    char path[MAX_PATH];
    char* slash;
    GetModuleFileNameA(NULL, path, MAX_PATH);
    slash = strrchr(path, '\\');
    if (!slash) return 0;
    strcpy_s(slash + 1, MAX_PATH - (size_t)(slash + 1 - path), "Version.ini");
    return (int)GetPrivateProfileIntA("Version", "Changelist", 0, path);
}

static void build_detect(void)
{
    IMAGE_NT_HEADERS32* nt;
    IMAGE_SECTION_HEADER* tag;
    int change = version_ini_change();
    int i;

    g_base = (uintptr_t)GetModuleHandleA(NULL);
    nt = nt_headers(g_base);
    if (nt) g_end = g_base + nt->OptionalHeader.SizeOfImage;
    if (!nt) {
        logf_("build: no PE header at 0x%08X - no game addresses", (unsigned)g_base);
        return;
    }
    for (i = 0; i < (int)(sizeof k_builds / sizeof k_builds[0]); i++) {
        if (nt->FileHeader.TimeDateStamp == k_builds[i].stamp &&
            nt->OptionalHeader.SizeOfImage == k_builds[i].image_size) {
            g_build = i;
            break;
        }
    }
    logf_("build: %s at 0x%08X (TimeDateStamp %08lX, SizeOfImage %08lX, Version.ini Changelist %d)",
          g_build >= 0 ? k_builds[g_build].name : "NOT RECOGNISED", (unsigned)g_base,
          nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage, change);
    if (g_build >= 0 && change && change != k_builds[g_build].change)
        logf_("build: Version.ini says %d, the exe matches %d - check the install", change,
              k_builds[g_build].change);
    if (g_build < 0)
        logf_("build: unknown game build - fixes that need game addresses are off");

    // The .2k section holds a 2K build tag (research.md). Logged so a new build shows its tag.
    tag = find_section(nt, ".2k");
    if (tag) {
        char text[96];
        const char* p = (const char*)(g_base + tag->VirtualAddress);
        size_t n = 0;
        while (n < sizeof text - 1 && n < tag->Misc.VirtualSize && p[n] >= 0x20 && p[n] < 0x7F) {
            text[n] = p[n];
            n++;
        }
        text[n] = 0;
        logf_("build: .2k tag \"%s\"", text);
    }
}

// ---- crash capture ------------------------------------------------------
// A top-level filter (docs/fixes/crash-capture.md) that
// logs the exception, registers and code addresses on the stack, writes a minidump, then
// chains to whatever filter it displaced. The game or Steam may install their own filter after
// DllMain, so the worker takes the top slot back every tick.

#define CRASH_KEEP_DUMPS 5

typedef BOOL (WINAPI *MiniDumpWriteDump_t)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
    PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
    PMINIDUMP_CALLBACK_INFORMATION);

static LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter;
static MiniDumpWriteDump_t g_miniDumpWriteDump;
static volatile LONG g_inCrash;

// logf_ without waiting: the crashing thread may be the one holding the log lock.
static void crash_logf(const char* fmt, ...)
{
    SYSTEMTIME st;
    va_list ap;
    if (!g_log || !cfg_log) return;
    if (!TryEnterCriticalSection(&g_logLock)) return;
    GetLocalTime(&st);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

static int is_code(DWORD addr)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (addr < 0x10000 || !VirtualQuery((LPCVOID)(uintptr_t)addr, &mbi, sizeof mbi)) return 0;
    return mbi.State == MEM_COMMIT && mbi.Type == MEM_IMAGE &&
           (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                           PAGE_EXECUTE_WRITECOPY));
}

static void crash_write_dump(EXCEPTION_POINTERS* ep)
{
    char path[MAX_PATH];
    SYSTEMTIME st;
    HANDLE h;
    MINIDUMP_EXCEPTION_INFORMATION mei;
    MINIDUMP_TYPE type;

    if (!g_miniDumpWriteDump) { crash_logf("crash: no dump (dbghelp MiniDumpWriteDump not found)"); return; }
    GetLocalTime(&st);
    sprintf_s(path, MAX_PATH, "%s\\" FILE_STEM "_crash_%04d-%02d-%02d_%02d-%02d-%02d.dmp",
              g_dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { crash_logf("crash: cannot create %s (%lu)", path, GetLastError()); return; }
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = ep;
    mei.ClientPointers = FALSE;
    type = cfg_crash_dump >= 2
        ? (MINIDUMP_TYPE)(MiniDumpWithFullMemory | MiniDumpWithHandleData |
                          MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules)
        : (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData |
                          MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
    if (g_miniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h, type, &mei, NULL, NULL)) {
        LARGE_INTEGER size;
        size.QuadPart = 0;
        GetFileSizeEx(h, &size);
        crash_logf("crash: dump written: %s (%.1f MB)", path, size.QuadPart / 1048576.0);
    } else {
        crash_logf("crash: MiniDumpWriteDump failed (0x%08lX)", GetLastError());
    }
    CloseHandle(h);
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep)
{
    // A second crashing thread, or a filter that chains back to us: let the next one run.
    if (InterlockedExchange(&g_inCrash, 1)) return EXCEPTION_CONTINUE_SEARCH;

    if (ep && ep->ExceptionRecord && ep->ContextRecord) {
        EXCEPTION_RECORD* er = ep->ExceptionRecord;
        CONTEXT* c = ep->ContextRecord;
        char where[MAX_PATH + 16];
        PROCESS_MEMORY_COUNTERS_EX pmc;

        where_is((DWORD)(uintptr_t)er->ExceptionAddress, where, sizeof where);
        crash_logf("crash: unhandled exception 0x%08lX at 0x%08X (%s), thread %lu",
                   er->ExceptionCode, (unsigned)(uintptr_t)er->ExceptionAddress, where,
                   GetCurrentThreadId());
        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
            ULONG_PTR op = er->ExceptionInformation[0];
            crash_logf("crash: access violation %s 0x%08X",
                       op == 0 ? "reading" : op == 1 ? "writing" : op == 8 ? "executing" : "at",
                       (unsigned)er->ExceptionInformation[1]);
        }
        crash_logf("crash: eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX",
                   c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
        crash_logf("crash: eip=%08lX esp=%08lX ebp=%08lX", c->Eip, c->Esp, c->Ebp);

        // Raw stack scan: code addresses on the stack, newest first. Most are return
        // addresses, some are stale; the dump has the real unwind.
        {
            DWORD sp = c->Esp & ~3u, top = (DWORD)__readfsdword(4);   // TEB StackBase
            int found = 0;
            if (sp && top > sp) {
                if (top - sp > 0x10000) top = sp + 0x10000;
                for (; sp < top && found < 24; sp += 4) {
                    DWORD v = *(DWORD*)(uintptr_t)sp;
                    if (!is_code(v)) continue;
                    where_is(v, where, sizeof where);
                    crash_logf("crash:   [esp+%04X] %08lX %s", sp - (c->Esp & ~3u), v, where);
                    found++;
                }
            }
        }

        pmc.cb = sizeof pmc;
        if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof pmc))
            crash_logf("crash: memory private=%lu MB working set=%lu MB",
                       (unsigned long)(pmc.PrivateUsage >> 20), (unsigned long)(pmc.WorkingSetSize >> 20));
        {
            char mem[256];
            memory_describe(mem, sizeof mem);
            crash_logf("crash: address space: %s", mem);
        }
        crash_write_dump(ep);
    } else {
        crash_logf("crash: unhandled exception without exception pointers");
    }

    if (g_prevFilter) {
        crash_logf("crash: passing on to the previous filter at 0x%08X",
                   (unsigned)(uintptr_t)g_prevFilter);
        return g_prevFilter(ep);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// Takes the top-level filter slot back. Called from DllMain and every worker tick.
static void crash_tick(void)
{
    static int logged;
    LPTOP_LEVEL_EXCEPTION_FILTER prev;
    if (!cfg_crash_dump || g_inCrash) return;
    prev = SetUnhandledExceptionFilter(crash_filter);
    if (prev != crash_filter) {
        char where[MAX_PATH + 16];
        g_prevFilter = prev;
        if (logged++ < 5) {   // a module that keeps re-installing its own would flood the log
            where_is((DWORD)(uintptr_t)prev, where, sizeof where);
            logf_("crash: filter armed, chaining to 0x%08X (%s)", (unsigned)(uintptr_t)prev,
                  prev ? where : "none");
        }
    }
}

// Keeps the newest CRASH_KEEP_DUMPS dumps; the names sort by time.
static void crash_prune_dumps(void)
{
    char pattern[MAX_PATH], names[64][64], path[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE f;
    int n = 0, i, j;

    sprintf_s(pattern, MAX_PATH, "%s\\" FILE_STEM "_crash_*.dmp", g_dir);
    f = FindFirstFileA(pattern, &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (n < 64 && strlen(fd.cFileName) < sizeof names[0]) strcpy_s(names[n++], sizeof names[0], fd.cFileName);
    } while (FindNextFileA(f, &fd));
    FindClose(f);
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; j--) {
            char t[64];
            strcpy_s(t, sizeof t, names[j]);
            strcpy_s(names[j], sizeof names[j], names[j - 1]);
            strcpy_s(names[j - 1], sizeof names[j - 1], t);
        }
    for (i = 0; i < n - CRASH_KEEP_DUMPS; i++) {
        sprintf_s(path, MAX_PATH, "%s\\%s", g_dir, names[i]);
        if (DeleteFileA(path)) logf_("crash: removed old dump %s", names[i]);
    }
}

static void crash_init(void)
{
    HMODULE dbg;
    if (!cfg_crash_dump) return;
    // The game imports dbghelp itself, so this normally finds the loaded copy.
    dbg = GetModuleHandleA("dbghelp.dll");
    if (!dbg) dbg = LoadLibraryA("dbghelp.dll");
    if (dbg) g_miniDumpWriteDump = (MiniDumpWriteDump_t)(void*)GetProcAddress(dbg, "MiniDumpWriteDump");
    if (!g_miniDumpWriteDump) logf_("crash: MiniDumpWriteDump not found - crashes are logged without a dump");
    crash_prune_dumps();
    crash_tick();
}

// ---- hooking ntdll system call stubs ------------------------------------
// A 32-bit stub starts with "mov eax, <number>" (B8 imm32, five bytes), so a five byte jump
// replaces exactly one instruction. Anything else there means another program hooked it first:
// leave it alone.

void* hook_syscall(const char* name, void* hook)
{
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    unsigned char* at = ntdll ? (unsigned char*)(void*)GetProcAddress(ntdll, name) : NULL;
    unsigned char* tramp;
    LONG64 was, now;
    DWORD old;

    if (!at || at[0] != 0xB8) {
        logf_("hook: %s does not start with mov eax (%02X) - skipped", name, at ? at[0] : 0);
        return NULL;
    }
    tramp = (unsigned char*)VirtualAlloc(NULL, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return NULL;
    memcpy(tramp, at, 5);
    tramp[5] = 0xE9;
    *(int*)(tramp + 6) = (int)(at + 5 - (tramp + 10));
    if (!VirtualProtect(at, 8, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("hook: VirtualProtect on %s failed (%lu) - skipped", name, GetLastError());
        return NULL;
    }
    // One eight byte write, so a thread running through the stub sees the old or the new code.
    was = *(volatile LONG64*)at;
    now = was;
    ((unsigned char*)&now)[0] = 0xE9;
    *(int*)((unsigned char*)&now + 1) = (int)((unsigned char*)hook - (at + 5));
    if (_InterlockedCompareExchange64((volatile LONG64*)at, now, was) != was) {
        VirtualProtect(at, 8, old, &old);
        logf_("hook: %s changed while it was being hooked - skipped", name);
        return NULL;
    }
    VirtualProtect(at, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 8);
    return tramp;
}

// ---- code patches -------------------------------------------------------

int patch_slot(const char* what, uintptr_t slot_rva, uintptr_t expect_rva, void* hook)
{
    void** slot = (void**)(g_base + slot_rva);
    DWORD old;
    if (*slot != (void*)(g_base + expect_rva)) {
        logf_("%s: vtable slot at RVA 0x%X holds 0x%p - skipped", what, (unsigned)slot_rva, *slot);
        return 0;
    }
    if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) {
        logf_("%s: VirtualProtect failed (%lu) - skipped", what, GetLastError());
        return 0;
    }
    *slot = hook;
    VirtualProtect(slot, sizeof *slot, old, &old);
    logf_("%s: hooked at RVA 0x%X", what, (unsigned)slot_rva);
    return 1;
}

// ---- worker -------------------------------------------------------------

static DWORD WINAPI worker(LPVOID param)
{
    (void)param;
    Sleep(1500);   // let the loader finish; never touch loader APIs during DllMain
    crash_init();
    while (g_running) {
        crash_tick();
        thread_stacks_tick();
        driver_leak_tick();
        texture_queue_tick();
        near_plane_tick();
        memory_log_tick();
        Sleep(250);
    }
    return 0;
}

// ---- entry --------------------------------------------------------------

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        char self[MAX_PATH];
        HANDLE h;
        DisableThreadLibraryCalls(inst);
        if (!host_is_game()) return TRUE;
        g_self = inst;
        InitializeCriticalSection(&g_logLock);
        paths_init();
        load_config();
        if (cfg_log) {
            // Keep the last session's log: after a crash the game is usually restarted before
            // anyone looks. _SH_DENYWR so the log can be read while the game runs.
            MoveFileExA(g_logPath, g_prevLogPath, MOVEFILE_REPLACE_EXISTING);
            g_log = _fsopen(g_logPath, "w", _SH_DENYWR);
        }
        GetModuleFileNameA(inst, self, MAX_PATH);
        logf_(FILE_STEM " %s loaded from %s", ENGINEFIX_VERSION, self);
        build_detect();
        logf_("config: enabled=%d thread_stacks=%d thread_stack_kb=%d game_thread_stack_kb=%d "
              "driver_leak=%d texture_load_mb=%d ui_image_size=%d prompt_icon=%d voxophones=%d voxophone_color=%06X quicksave=%d save_key=0x%02X load_key=0x%02X keep=%d "
              "crash_dump=%d memory_log=%d", cfg_enabled, cfg_thread_stacks, cfg_stack_kb,
              cfg_game_stack_kb, cfg_driver_leak, cfg_texture_mb, cfg_ui_images, cfg_prompt_icon, cfg_voxophones, cfg_vox_colour, cfg_quicksave, cfg_save_key,
              cfg_load_key, cfg_keep_save, cfg_crash_dump, cfg_memory_log);
        if (!cfg_enabled) {
            logf_("general: enabled=0 - nothing is changed");
            return TRUE;
        }
        if (cfg_crash_dump) g_prevFilter = SetUnhandledExceptionFilter(crash_filter);
        if (cfg_thread_stacks) thread_stacks_install(cfg_stack_kb, cfg_game_stack_kb);
        if (cfg_driver_leak) driver_leak_install();
        if (cfg_texture_mb > 0 && g_build >= 0) texture_queue_install(cfg_texture_mb);
        if (cfg_ui_images && g_build >= 0) ui_images_install();
        if (cfg_prompt_icon && g_build >= 0) prompt_icon_install();
        if (g_build >= 0) near_plane_install(g_ini);
        if (cfg_voxophones) voxophones_install(cfg_vox_colour);
        if (cfg_quicksave) quicksave_install(cfg_save_key, cfg_load_key, cfg_keep_save, g_dir);
        if (cfg_memory_log) memory_log_install(cfg_memory_log);
        g_running = 1;
        h = CreateThread(NULL, 0, worker, NULL, 0, NULL);
        if (h) CloseHandle(h); else logf_("worker: CreateThread failed");
    } else if (reason == DLL_PROCESS_DETACH && g_self) {
        g_running = 0;
        // On process exit (reserved != NULL) every other thread is already gone, maybe one
        // holding the log lock: only try it, never wait.
        if (g_log && (!reserved || TryEnterCriticalSection(&g_logLock))) {
            logf_("unloaded");
            fclose(g_log);
            g_log = NULL;
            if (reserved) LeaveCriticalSection(&g_logLock);
        }
    }
    return TRUE;
}
