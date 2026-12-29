// Stand-in for the game: the same stack sizes in its PE header (see build.bat) and threads
// created the ways the game and the driver create them. Exits 1 when a check fails.

#include <windows.h>
#include <wincrypt.h>
#include <process.h>
#include <stdio.h>
#include <string.h>
#include "captions.h"
#include "kept_save.h"

// The flicker fix on its own, with a piece of memory for the game.
uintptr_t g_base, g_end;
void logf_(const char* fmt, ...) { (void)fmt; }
#include "near_plane.c"
#include "prompt_icon.c"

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

// Every word in order and nothing twice, no caption too long, times rising from 0.
static int captions_ok(const wchar_t* t, int len)
{
    caption c[CAPTIONS_LIMIT];
    int n = captions_split(t, len, c, CAPTIONS_LIMIT), i, at = 0;
    for (i = 0; i < n; i++) {
        while (at < c[i].start) if (t[at] != L' ' && t[at] != L'\r') return 0; else at++;
        if (at != c[i].start || c[i].len <= 0 || c[i].len > CAPTION_MAX) return 0;
        if (i ? c[i].from <= c[i - 1].from || c[i].from >= 1 : c[i].from != 0) return 0;
        at += c[i].len;
    }
    while (at < len && (t[at] == L' ' || t[at] == L'\r')) at++;
    return at == len;
}

static void test_near(void)
{
    static BYTE controller[0x2000], camera[0x400], pawn[0x2000], gun[0x1000], vigor[0x1000], other[0x1000];
    typedef float (__fastcall *near_t)(const void*);
    const char* ini = ".\\build\\test\\near.ini";
    near_t ask;
    BYTE* p = (BYTE*)VirtualAlloc(NULL, 0x830000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!p) { check("memory for the flicker test", 0); return; }
    g_base = (uintptr_t)p;
    memcpy(p + RVA_NEAR_PLANE, k_old, sizeof k_old);
    memcpy(p + RVA_IS_ZOOMED, k_is_zoomed, sizeof k_is_zoomed);
    memcpy(p + RVA_IN_HANDS, k_in_hands, sizeof k_in_hands);
    WritePrivateProfileStringA("fixes", "distant_flicker", "3", ini);
    near_plane_install(ini);
    ask = (near_t)(void*)(p + RVA_NEAR_PLANE);
    *(float*)(camera + OVERRIDE_NEAR) = 10;
    *(void**)(controller + CAMERA_OVERRIDE) = camera;
    check("near limit: three times the game's, also without a pawn", ask(controller) == 30);
    *(void**)(controller + CONTROLLER_PAWN) = pawn;
    *(void**)(pawn + PAWN_RIGHT) = gun; *(void**)(gun + WEAPON_PAWN) = pawn;
    *(void**)(pawn + PAWN_LEFT) = vigor; *(void**)(vigor + WEAPON_PAWN) = pawn;
    *(DWORD*)(gun + WEAPON_FLAGS) = ~WEAPON_ZOOMED;
    check("near limit: the same with a weapon that is not aimed", ask(controller) == 30);
    *(DWORD*)(gun + WEAPON_FLAGS) = WEAPON_ZOOMED;
    check("near limit: the game's own while aiming", ask(controller) == 10);
    *(float*)(camera + OVERRIDE_NEAR) = 15;
    check("near limit: and the sniper rifle's", ask(controller) == 15);
    *(float*)(camera + OVERRIDE_NEAR) = 10;
    *(DWORD*)(gun + WEAPON_FLAGS) = 0;
    check("near limit: until the weapon is down", ask(controller) == 10);
    Sleep(LOWERING_MS + 100);
    check("near limit: then three times again", ask(controller) == 30);
    *(void**)(pawn + PAWN_RIGHT) = other; *(DWORD*)(other + WEAPON_FLAGS) = ~0u;
    check("near limit: something that is no weapon of this pawn does not count", ask(controller) == 30);
    *(void**)(pawn + PAWN_RIGHT) = (void*)16;
    check("near limit: a bad pointer does no harm", ask(controller) == 30);
    g_base = 0;
}

// The game's own code around both calls, with test functions behind them.
#define CONTROLLER ((void*)0x1234)
static BYTE g_widget[0x200];
static int g_did_complete, g_did_update, g_asked, g_menu, g_order;

static void __fastcall fake_completed(BYTE* w) { if (w == g_widget) g_did_complete++; g_order = g_order * 10 + 1; }
static void __fastcall fake_update(BYTE* w) { if (w == g_widget) g_did_update++; g_order = g_order * 10 + 2; }
static int __fastcall fake_menu_open(void* controller) { if (controller == CONTROLLER) g_asked++; return g_menu; }

static void jump_to(BYTE* at, const void* f) { at[0] = 0xE9; *(DWORD*)(at + 1) = (DWORD)(uintptr_t)f - (DWORD)(uintptr_t)(at + 5); }

static void test_prompt(void)
{
    // The script callback: this in ECX, then the frame (its code pointer at +0x18) and the result.
    static const BYTE callback[] = {
        0x56, 0x8B, 0xF1, 0x8B, 0x4C, 0x24, 0x08, 0xFF, 0x41, 0x18, 0x8B, 0x41, 0x18, 0x80, 0x38, 0x41, 0x75, 0x10,
    };
    static const BYTE enter[] = { 0x53, 0x57, 0x8B, 0xD9, 0x8B, 0xC2 }, leave[] = { 0x5F, 0x5B, 0xC3 };
    typedef void (__fastcall *callback_t)(void* self, void* edx, void* frame, void* result);
    typedef void (__fastcall *hud_t)(void* controller, void* widget);
    static char code[] = "\x16\x16";
    static char* frame[8];
    static BYTE other[0x200];
    BYTE* p = (BYTE*)VirtualAlloc(NULL, 0xA10000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    callback_t done;
    hud_t hud;
    if (!p) { check("memory for the prompt test", 0); return; }
    g_base = (uintptr_t)p;
    memcpy(p + 0x66AFC0, callback, sizeof callback);
    memcpy(p + RVA_CALLED, k_called, sizeof k_called);
    memcpy(p + RVA_HUD_TICK - sizeof enter, enter, sizeof enter);
    memcpy(p + RVA_HUD_TICK, k_hud_tick, sizeof k_hud_tick);
    memcpy(p + RVA_HUD_TICK + sizeof k_hud_tick, leave, sizeof leave);
    jump_to(p + RVA_COMPLETED, (const void*)fake_completed);
    jump_to(p + RVA_MENU_OPEN, (const void*)fake_menu_open);
    jump_to(p + 0xA0F2C0, (const void*)fake_update);
    done = (callback_t)(void*)(p + 0x66AFC0);
    hud = (hud_t)(void*)(p + RVA_HUD_TICK - sizeof enter);
    frame[6] = code;

    p[RVA_CALLED + 8]++;
    prompt_icon_install();
    check("prompt: other code is left alone", p[RVA_CALLED + 3] == k_called[3] && p[RVA_HUD_TICK + 9] == k_hud_tick[9]);
    p[RVA_CALLED + 8]--;
    done(g_widget, NULL, frame, NULL); frame[6] = code;
    check("prompt: the game itself does the work at once", g_did_complete == 1);
    prompt_icon_install();

    hud(CONTROLLER, g_widget);
    check("prompt: the HUD's tick goes on as before", g_asked == 1 && g_did_update == 1 && g_did_complete == 1);
    done(g_widget, NULL, frame, NULL); frame[6] = code;
    check("prompt: not from inside the movie", g_did_complete == 1);
    g_order = 0;
    hud(CONTROLLER, g_widget);
    check("prompt: but in the next tick, before the update", g_did_complete == 2 && g_order == 12);
    hud(CONTROLLER, g_widget);
    check("prompt: and only once", g_did_complete == 2 && g_did_update == 3);
    g_menu = 1;
    done(g_widget, NULL, frame, NULL); frame[6] = code;
    hud(CONTROLLER, g_widget);
    check("prompt: also while the game skips the update", g_did_complete == 3 && g_did_update == 3);
    g_menu = 0;
    done(other, NULL, frame, NULL); frame[6] = code;
    g_order = 0;
    hud(CONTROLLER, g_widget);
    hud(CONTROLLER, NULL);
    check("prompt: a widget that is gone is forgotten", g_order == 2);
    Sleep(TICK_GONE_MS + 100);
    done(g_widget, NULL, frame, NULL); frame[6] = code;
    check("prompt: at once when the HUD does not tick", g_did_complete == 4);
    g_base = 0;
}

// "BioShockInfinite.exe <UTF-16 text file>": every line is a transcript.
static int check_file(const char* path)
{
    static wchar_t text[400000];
    wchar_t *line, *end;
    int lines = 0, bad = 0, n, i;
    caption c[CAPTIONS_LIMIT];
    FILE* f;
    if (fopen_s(&f, path, "rb")) return 1;
    text[fread(text, 2, sizeof text / 2 - 1, f)] = 0;
    fclose(f);
    for (line = text + (text[0] == 0xFEFF); (end = wcschr(line, L'\n')) != NULL; line = end + 1) {
        lines++;
        if (!captions_ok(line, (int)(end - line))) bad++;
        if (lines % 20 != 1) continue;
        n = captions_split(line, (int)(end - line), c, CAPTIONS_LIMIT);
        for (i = 0; i < n; i++) printf("  %3.0f%% %.*ls\n", c[i].from * 100, c[i].len, line + c[i].start);
        printf("\n");
    }
    printf("%d transcripts, %d wrong\n", lines, bad);
    return bad || !lines;
}

#define GAME_DIR "build\\test\\game_saves"
#define KEPT_DIR "build\\test\\kept_saves"

// A file in the form of the game's checkpoints: MD5 of the rest, start mark, content, end mark.
static void write_save(const char* path, char fill, int good)
{
    BYTE data[5000];
    DWORD n = 16, wrote;
    HCRYPTPROV prov;
    HCRYPTHASH hash;
    HANDLE f;
    memset(data, fill, sizeof data);
    memcpy(data + 16, "\xDB\x60\x48\xC2", 4);
    memcpy(data + sizeof data - 4, "\xB2\x81\x25\xC1", 4);
    CryptAcquireContextA(&prov, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT);
    CryptCreateHash(prov, CALG_MD5, 0, 0, &hash);
    CryptHashData(hash, data + 16, sizeof data - 16, 0);
    CryptGetHashParam(hash, HP_HASHVAL, data, &n, 0);
    CryptDestroyHash(hash);
    CryptReleaseContext(prov, 0);
    if (!good) data[2500] ^= 1;
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, data, sizeof data, &wrote, NULL);
    CloseHandle(f);
}

static void empty_dir(const char* dir)
{
    char path[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE f;
    CreateDirectoryA(dir, NULL);
    sprintf_s(path, sizeof path, "%s\\*", dir);
    f = FindFirstFileA(path, &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        sprintf_s(path, sizeof path, "%s\\%s", dir, fd.cFileName);
        DeleteFileA(path);
    } while (FindNextFileA(f, &fd));
    FindClose(f);
}

static int kept_is(int slot, const char* want)
{
    char file[KEPT_NAME_MAX] = "", path[MAX_PATH];
    if (kept_find(KEPT_DIR, slot, file) != 1 || strcmp(file, want)) return 0;
    sprintf_s(path, sizeof path, KEPT_DIR "\\%s", file);
    return kept_check(path);
}

static void test_kept(void)
{
    static const char ours[] = "BW_Vending-0_12_22_2026_0_58_35_166.sav";
    static const char autosave[] = "BW_Vending-0_12_22_2026_1_4_6_167.sav";
    static const char next[] = "BW_PostAmbush-0_12_31_2026_23_59_59_168.sav";
    static const char newer[] = "BW-0_1_1_2027_0_0_0_9.sav";
    static const char dlc[] = "DLCB_Start-2_12_22_2026_2_0_0_170.sav";
    char file[KEPT_NAME_MAX];
    HANDLE f;

    check("kept: slot from the name", kept_slot(ours) == 0 && kept_slot(dlc) == 2);
    check("kept: other names are refused", kept_slot("BW-0_12_21_2026_1_39_15_156.bkm") < 0 && kept_slot("a.sav") < 0 &&
          kept_slot("BW-0_12_22_2026_1_4_6.sav") < 0 && kept_slot("..\\BW-0_12_22_2026_1_4_6_1.sav") < 0 && kept_slot("BW-0_12_22_2026_1_4_6_1.sav.x") < 0);
    empty_dir(GAME_DIR);
    empty_dir(KEPT_DIR);
    check("kept: nothing yet", kept_find(KEPT_DIR, 0, file) == 0 && kept_find(KEPT_DIR "\\none", 0, file) == 0);

    write_save(GAME_DIR "\\BW_Vending-0_12_22_2026_0_58_35_166.sav", 'a', 1);
    write_save(GAME_DIR "\\BW_Vending-0_12_22_2026_1_4_6_167.sav", 'b', 1);
    check("kept: our file, not the autosave after it", !kept_store(GAME_DIR, ours, KEPT_DIR) && kept_is(0, ours));
    DeleteFileA(GAME_DIR "\\BW_Vending-0_12_22_2026_0_58_35_166.sav");
    check("kept: stays when the game deletes its file", kept_is(0, ours));
    check("kept: a missing file changes nothing", kept_store(GAME_DIR, ours, KEPT_DIR) && kept_is(0, ours));
    write_save(GAME_DIR "\\BW_PostAmbush-0_12_31_2026_23_59_59_168.sav", 'c', 0);
    check("kept: a damaged file changes nothing", kept_store(GAME_DIR, next, KEPT_DIR) && kept_is(0, ours));

    write_save(GAME_DIR "\\DLCB_Start-2_12_22_2026_2_0_0_170.sav", 'd', 1);
    check("kept: one per slot", !kept_store(GAME_DIR, dlc, KEPT_DIR) && kept_is(2, dlc) && kept_is(0, ours) && kept_find(KEPT_DIR, 1, file) == 0);
    write_save(GAME_DIR "\\BW_PostAmbush-0_12_31_2026_23_59_59_168.sav", 'c', 1);
    check("kept: the next one replaces it", !kept_store(GAME_DIR, next, KEPT_DIR) && kept_is(0, next) &&
          GetFileAttributesA(KEPT_DIR "\\BW_Vending-0_12_22_2026_0_58_35_166.sav") == INVALID_FILE_ATTRIBUTES &&
          GetFileAttributesA(KEPT_DIR "\\new.tmp") == INVALID_FILE_ATTRIBUTES && kept_is(2, dlc));
    f = CreateFileA(KEPT_DIR "\\BW_PostAmbush-0_12_31_2026_23_59_59_168.sav", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    write_save(GAME_DIR "\\BW-0_1_1_2027_0_0_0_9.sav", 'e', 1);
    check("kept: newest wins when the old one cannot go", !kept_store(GAME_DIR, newer, KEPT_DIR) && kept_is(0, newer));
    CloseHandle(f);
    f = CreateFileA(KEPT_DIR "\\new.tmp", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    check("kept: a copy that cannot be written changes nothing", kept_store(GAME_DIR, autosave, KEPT_DIR) && kept_is(0, newer));
    CloseHandle(f);
    write_save(KEPT_DIR "\\BW-0_1_1_2027_0_0_0_9.sav", 'e', 0);
    check("kept: damage is found, no other file is taken", kept_find(KEPT_DIR, 0, file) == 1 && !strcmp(file, newer) && !kept_is(0, newer));
}

int main(int argc, char** argv)
{
    unsigned a, b, c, d, i;
    void* big[8];
    char from[MAX_PATH];
    static wchar_t longText[700];
    if (argc > 1) return check_file(argv[1]);
    for (i = 0; i < 699; i++) longText[i] = i % 7 == 6 ? L' ' : L'a';
    check("captions: empty", captions_ok(L"", 0));
    check("captions: short", captions_ok(L"One line.", 9));
    check("captions: 699 characters without punctuation", captions_ok(longText, 699));
    for (i = 0; i < 699; i++) longText[i] = L'a';
    check("captions: one endless word", captions_ok(longText, 699));
    test_kept();
    test_near();
    test_prompt();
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
    GetSystemDirectoryA(from, MAX_PATH);
    strcat_s(from, MAX_PATH, "\\version.dll");
    CopyFileA(from, "build\\test\\nvppe.dll", FALSE);
    CopyFileA(from, "build\\test\\other.dll", FALSE);
    check("nvppe.dll is refused", !LoadLibraryA("build\\test\\nvppe.dll"));
    check("another file still loads", LoadLibraryA("build\\test\\other.dll") != NULL);
    for (i = 0; i < 8; i++) big[i] = VirtualAlloc(NULL, 8 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Sleep(6500);   // the worker's first lines
    for (i = 0; i < 8; i++) VirtualFree(big[i], 0, MEM_RELEASE);
    return g_failed;
}
