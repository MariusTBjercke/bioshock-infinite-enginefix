// [quicksave] enabled, save_key, load_key (docs/fixes/quick-save.md).
//
// The game only saves where a level script asks for it. This asks the same way, from a key: the
// engine's own "request a checkpoint" function, which the engine carries out at the start of its
// next tick. Loading is the game's own "restart from the last checkpoint".
//
// All offsets are for the build in k_builds; the caller checks that. Everything runs on the game
// thread, at the start of the engine's tick.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "enginefix.h"

// RVAs
#define SLOT_TICK        0x00FBC05Cu   // game engine: Tick(float)
#define FN_TICK          0x00865D60u
#define FN_REQUEST       0x00865A90u   // engine: ask for a checkpoint
#define FN_SLOT          0x0085F610u   // engine: the save slot in use
#define FN_HAS_SAVE      0x008611C0u   // engine: is there a checkpoint in this slot
#define FN_LAST_SAVE     0x00860450u   // engine: the newest checkpoint of this slot
#define FN_RESTART       0x00A5CC40u   // player controller: load the newest checkpoint
#define FN_GAME_INFO     0x00468B50u   // world: the running game's GameInfo
#define VAR_WORLD        0x01320558u
#define VAR_GAME_CLASS   0x013649E0u   // the GameInfo class level scripts require for a checkpoint

// Engine
#define ENG_PLAYERS      0x1B0         // array of local players
#define ENG_PENDING      0x3A7         // byte: 0 nothing, 1 load, 2 save
#define ENG_TRAVEL       0x3B4         // not 0 while a load with options is on its way
#define ENG_WRITER       0x508         // not NULL while a checkpoint is written to disk
// Local player, player controller, pawn
#define PLAYER_CONTROLLER 0x2C
#define CTRL_PAWN        0x1FC
#define CTRL_FLAGS       0x69C         // bit 22 blocks a checkpoint unless CTRL_SAVE_FLAGS has 0x2000
#define CTRL_SAVE_FLAGS  0x1F80        // 0x4000 blocks a checkpoint
#define PAWN_FLAGS       0x824         // bit 0 blocks a checkpoint
// Checkpoint entry
#define SAVE_NAME        0x0C          // FName, the first part of the file name
// Object and class
#define OBJ_CLASS        0x20
#define CLASS_INDEX      0xC0          // WORD; a subclass is inside [index, index + CLASS_CHILDREN]
#define CLASS_CHILDREN   0xC2

#define LOAD_HOLD_MS     500           // a slip of the finger must not throw progress away
#define KEEP_BACKUPS     20
#define AT(type, base, off) (*(type*)((char*)(base) + (off)))

typedef void (__fastcall *tick_t)(char* engine, void* edx, float dt);
typedef void (__fastcall *request_t)(char* engine, void* edx, int from_script, const DWORD* name,
                                     void* on_finished, int chapter, int keep, void* on_captured);
typedef int (__fastcall *slot_t)(char* engine, void* edx);
typedef int (__fastcall *has_save_t)(char* engine, void* edx, int slot);
typedef char* (__fastcall *last_save_t)(char* engine, void* edx, int slot);
typedef void (__fastcall *restart_t)(char* controller, void* edx);
typedef char* (__fastcall *game_info_t)(char* world, void* edx);

static tick_t g_tick;
static int g_saveKey, g_loadKey;
static char g_backupDir[MAX_PATH];
static int g_saveWas, g_loadDone, g_broken;
static DWORD g_loadSince, g_saveStarted;   // 0 = not held / no save of ours running

static int focused(void)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static void refuse(const char* what, const char* why)
{
    logf_("quicksave: %s refused: %s", what, why);
    MessageBeep(MB_ICONWARNING);
}

static char* controller_of(char* engine)
{
    char** players = AT(char**, engine, ENG_PLAYERS);
    char* controller;
    if (!players || AT(int, engine, ENG_PLAYERS + 4) < 1 || !players[0]) return NULL;
    controller = AT(char*, players[0], PLAYER_CONTROLLER);
    return controller && AT(char*, controller, CTRL_PAWN) ? controller : NULL;
}

// The kind of game the level scripts save in, so not the main menu.
static int in_story_game(void)
{
    char* world = AT(char*, g_base, VAR_WORLD);
    char* info = world ? ((game_info_t)(g_base + FN_GAME_INFO))(world, NULL) : NULL;
    char* want = AT(char*, g_base, VAR_GAME_CLASS);
    int index, first;
    if (!info || !want) return 0;
    index = AT(WORD, AT(char*, info, OBJ_CLASS), CLASS_INDEX);
    first = AT(WORD, want, CLASS_INDEX);
    return index >= first && index <= first + AT(WORD, want, CLASS_CHILDREN);
}

static const char* busy(char* engine)
{
    if (AT(BYTE, engine, ENG_PENDING)) return "the game is already saving or loading";
    if (AT(void*, engine, ENG_WRITER)) return "the last save is still being written";
    if (AT(DWORD, engine, ENG_TRAVEL)) return "a load is on its way";
    return NULL;
}

// The same conditions as the level scripts' own checkpoint action.
static const char* player_blocks(const char* controller)
{
    DWORD flags = AT(DWORD, controller, CTRL_SAVE_FLAGS);
    if (AT(DWORD, AT(char*, controller, CTRL_PAWN), PAWN_FLAGS) & 1) return "the game does not save in this player state";
    if (flags & 0x4000) return "the game has blocked checkpoints here";
    if (!(flags & 0x2000) && (AT(DWORD, controller, CTRL_FLAGS) >> 22 & 1)) return "the game does not save right now";
    return NULL;
}

// Copies every .sav that is not in the backup folder yet. The game keeps two and a save here
// replaces one of them. Returns how many of the game's saves are safe in the backup folder.
static int back_up(void)
{
    char steam[MAX_PATH], dir[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    DWORD size = sizeof steam, user = 0, n = sizeof user;
    WIN32_FIND_DATAA fd;
    HANDLE f;
    int safe = 0, found = 0;

    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath", RRF_RT_REG_SZ, NULL, steam, &size) ||
        RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam\\ActiveProcess", "ActiveUser", RRF_RT_REG_DWORD, NULL, &user, &n) ||
        !user) return 0;
    if (_snprintf_s(dir, sizeof dir, _TRUNCATE, "%s\\userdata\\%lu\\8870\\remote\\SaveData", steam, user) < 0) return 0;
    CreateDirectoryA(g_backupDir, NULL);
    if (_snprintf_s(from, sizeof from, _TRUNCATE, "%s\\*.sav", dir) < 0) return 0;
    f = FindFirstFileA(from, &fd);
    if (f == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        found++;
        if (_snprintf_s(from, sizeof from, _TRUNCATE, "%s\\%s", dir, fd.cFileName) < 0 ||
            _snprintf_s(to, sizeof to, _TRUNCATE, "%s\\%s", g_backupDir, fd.cFileName) < 0) continue;
        if (CopyFileA(from, to, TRUE)) { logf_("quicksave: backed up %s", fd.cFileName); safe++; }
        else if (GetLastError() == ERROR_FILE_EXISTS) safe++;
        else logf_("quicksave: cannot back up %s (%lu)", fd.cFileName, GetLastError());
    } while (FindNextFileA(f, &fd));
    FindClose(f);
    return safe == found ? safe : 0;
}

// Removes the oldest backups above KEEP_BACKUPS. The folder only holds copies made by back_up.
static void prune_backups(void)
{
    for (;;) {
        char path[MAX_PATH], oldest[MAX_PATH] = "";
        FILETIME when = { 0, 0 };
        WIN32_FIND_DATAA fd;
        HANDLE f;
        int count = 0;
        if (_snprintf_s(path, sizeof path, _TRUNCATE, "%s\\*.sav", g_backupDir) < 0) return;
        f = FindFirstFileA(path, &fd);
        if (f == INVALID_HANDLE_VALUE) return;
        do {
            if (!count++ || CompareFileTime(&fd.ftLastWriteTime, &when) < 0) {
                when = fd.ftLastWriteTime;
                strcpy_s(oldest, sizeof oldest, fd.cFileName);
            }
        } while (FindNextFileA(f, &fd));
        FindClose(f);
        if (count <= KEEP_BACKUPS) return;
        if (_snprintf_s(path, sizeof path, _TRUNCATE, "%s\\%s", g_backupDir, oldest) < 0 || !DeleteFileA(path)) return;
    }
}

static void save(char* engine)
{
    char* controller = controller_of(engine);
    const char* why = busy(engine);
    int slot = ((slot_t)(g_base + FN_SLOT))(engine, NULL) & 0xFF;
    DWORD name[2];

    if (!why && (!controller || !in_story_game())) why = "not in a game";
    if (!why) why = player_blocks(controller);
    if (!why && !((has_save_t)(g_base + FN_HAS_SAVE))(engine, NULL, slot)) why = "no checkpoint yet in this game";
    if (!why && !back_up()) why = "the current saves could not be backed up";
    if (why) { refuse("save", why); return; }
    prune_backups();

    // The name of the last checkpoint: the game looks up the chapter by it when it loads.
    memcpy(name, ((last_save_t)(g_base + FN_LAST_SAVE))(engine, NULL, slot) + SAVE_NAME, sizeof name);
    if (!name[0]) { refuse("save", "the last checkpoint has no name"); return; }
    ((request_t)(g_base + FN_REQUEST))(engine, NULL, 0, name, NULL, 0, 1, NULL);
    if (AT(BYTE, engine, ENG_PENDING) != 2) { refuse("save", "the game did not take the request"); return; }
    g_saveStarted = GetTickCount() | 1;
    logf_("quicksave: save requested, slot %d", slot);
}

static void load(char* engine)
{
    char* controller = controller_of(engine);
    const char* why = busy(engine);
    int slot = ((slot_t)(g_base + FN_SLOT))(engine, NULL) & 0xFF;

    if (!why && (!controller || !in_story_game())) why = "not in a game";
    if (!why && !((has_save_t)(g_base + FN_HAS_SAVE))(engine, NULL, slot)) why = "no checkpoint in this game";
    if (why) { refuse("load", why); return; }
    logf_("quicksave: loading the newest checkpoint, slot %d", slot);
    ((restart_t)(g_base + FN_RESTART))(controller, NULL);
}

static void before_tick(char* engine)
{
    int front = focused();
    int saveDown = front && (GetAsyncKeyState(g_saveKey) & 0x8000);
    int loadDown = front && (GetAsyncKeyState(g_loadKey) & 0x8000);

    if (g_saveStarted && !busy(engine)) {
        logf_("quicksave: save finished after %lu ms", GetTickCount() - g_saveStarted);
        g_saveStarted = 0;
    }
    if (saveDown && !g_saveWas) save(engine);
    g_saveWas = saveDown;

    if (!loadDown) { g_loadSince = 0; g_loadDone = 0; }
    else if (!g_loadSince) g_loadSince = GetTickCount() | 1;
    else if (!g_loadDone && GetTickCount() - g_loadSince >= LOAD_HOLD_MS) { g_loadDone = 1; load(engine); }
}

static void __fastcall hk_tick(char* engine, void* edx, float dt)
{
    if (!g_broken) {
        __try {
            before_tick(engine);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_broken = 1;
            logf_("quicksave: exception 0x%08lX - the keys are off until restart", GetExceptionCode());
        }
    }
    g_tick(engine, edx, dt);
}

void quicksave_install(int save_key, int load_key, const char* plugin_dir)
{
    static const unsigned char request[] = { 0x51, 0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x0D };
    static const unsigned char restart[] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 };
    if (g_build < 0) {
        logf_("quicksave: unknown game build - the keys are off");
        return;
    }
    if (!save_key || !load_key || save_key == load_key) {
        logf_("quicksave: save_key and load_key must be two different keys - the keys are off");
        return;
    }
    if (memcmp((void*)(g_base + FN_REQUEST), request, sizeof request) ||
        memcmp((void*)(g_base + FN_RESTART), restart, sizeof restart)) {
        logf_("quicksave: game code differs - the keys are off");
        return;
    }
    g_saveKey = save_key;
    g_loadKey = load_key;
    if (_snprintf_s(g_backupDir, sizeof g_backupDir, _TRUNCATE, "%s\\quicksave_backup", plugin_dir) < 0) return;
    g_tick = (tick_t)(g_base + FN_TICK);
    patch_slot("quicksave: engine tick", SLOT_TICK, FN_TICK, (void*)hk_tick);
}
