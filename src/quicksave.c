// [quicksave] enabled, save_key, load_key, keep (docs/fixes/quick-save.md).
//
// The game only saves where a level script asks for it. This asks the same way, from a key: the
// engine's own "request a checkpoint" function, which the engine carries out at the start of its
// next tick. The finished file is copied to a folder of our own, because the game keeps only two.
// Loading goes the way of the game's own "restart from the last checkpoint", with an entry for
// the kept file; when the game's reader thread asks for that file it gets the copy.
//
// All offsets are for the build in k_builds; the caller checks that. Everything runs on the game
// thread, at the start of the engine's tick, except hk_reader.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "enginefix.h"
#include "kept_save.h"

// RVAs
#define SLOT_TICK        0x00FBC05Cu   // game engine: Tick(float)
#define FN_TICK          0x00865D60u
#define FN_REQUEST       0x00865A90u   // engine: ask for a checkpoint
#define FN_SLOT          0x0085F610u   // engine: the save slot in use
#define FN_HAS_SAVE      0x008611C0u   // engine: is there a checkpoint in this slot
#define FN_LAST_SAVE     0x00860450u   // engine: the newest checkpoint of this slot
#define FN_RESTART       0x00A5CC40u   // player controller: load the newest checkpoint
#define FN_GAME_INFO     0x00468B50u   // world: the running game's GameInfo
#define FN_PARSE_ENTRY   0x0085E980u   // checkpoint entry: fill in the rest from its file name
#define FN_LOAD_TEXT     0x009801D0u   // picks the loading screen for an entry
#define FN_LOAD_ENTRY    0x0086A3B0u   // loader: load this entry
#define FN_FREE          0x002A5C90u   // the engine's free
#define FN_DISK_READER   0x0026B450u   // opens a file on disk as an engine archive
#define SLOT_READER      0x00FBCE3Cu   // checkpoint reader thread: Run
#define FN_READER        0x008648A0u
#define SLOT_INDICATOR   0x00FD81FCu   // the save text on screen: Update(float)
#define FN_INDICATOR     0x008DA480u
#define SLOT_IND_DELETE  0x00FD8150u   // the same object: its destructor
#define FN_IND_DELETE    0x008D8480u
#define FN_IND_SHOW      0x008DB100u   // the same object: show it, with the game's text for a kind
#define FN_IND_REFRESH   0x008DB1D0u   // the same object: show or hide it, by what the game is doing
#define FN_FIND_CHILD    0x008DD560u   // UI object: its child with this name
#define FN_LABEL_GAME    0x008DE550u   // text field: show a text from the language files
#define FN_LABEL_TEXT    0x008DE790u   // text field: show this text
#define VAR_LABEL_NAME   0x0136B048u   // FName of the text field in the indicator
#define VAR_LABEL_CLASS  0x0136AD98u   // the indicator's class, its section in the language files
#define VAR_LANGUAGE     0x011909F0u   // wide text, "INT", "FRA"
#define VAR_ERROR        0x01190C64u   // the error device the game's reader passes on
#define VAR_WORLD        0x01320558u
#define VAR_GAME_CLASS   0x013649E0u   // the GameInfo class level scripts require for a checkpoint

// Engine
#define ENG_PLAYERS      0x1B0         // array of local players
#define ENG_LOADER       0x1BC         // the object that changes level
#define ENG_PENDING      0x3A7         // byte: 0 nothing, 1 load, 2 save
#define ENG_TRAVEL       0x3B4         // not 0 while a load with options is on its way
#define ENG_NAME         0x4F0         // FName of the checkpoint last saved or loaded
#define ENG_WRITER       0x508         // not NULL while a checkpoint is written to disk
// Local player, player controller, pawn
#define PLAYER_CONTROLLER 0x2C
#define CTRL_PAWN        0x1FC
#define CTRL_FLAGS       0x69C         // bit 22 blocks a checkpoint unless CTRL_SAVE_FLAGS has 0x2000
#define CTRL_SAVE_FLAGS  0x1F80        // 0x4000 blocks a checkpoint
#define PAWN_FLAGS       0x824         // bit 0 blocks a checkpoint
#define PAWN_LOAD_INFO   0x2F8         // virtual function, its result goes to FN_LOAD_TEXT
// Checkpoint entry
#define ENTRY_SIZE       0x2C          // starts with the file name, an engine_string
#define SAVE_NAME        0x0C          // FName, the first part of the file name
#define SAVE_TYPE        0x1C          // byte: 0 .sav, 1 .bkm
#define SAVE_SLOT        0x1D          // byte
// Writer and reader threads' objects
#define WRITER_FILE      0x04          // engine_string: the file being written
#define READER_FILE      0x04          // engine_string: the file to read
#define READER_ARCHIVE   0x10          // result
#define READER_DONE      0x14
// Save text on screen ("AUTOSAVING...")
#define IND_FLAGS        0xBC          // bit 0: wanted on screen
#define IND_SAVING       0xF4          // bit 1 here or in IND_SAVING2: a checkpoint is being saved
#define IND_SAVING2      0x114
#define IND_SHOWN_SINCE  0xC4          // double, new each time the game sets the text
#define IND_FILE         0xD8          // engine_string: the checkpoint file last saved
#define IND_KIND         0x148         // byte: 0 saving, 1 loading, 2 saving the profile
#define FIELD_FLAGS      0x74          // bit 0: the text field, or the indicator, is ready
// Object and class
#define OBJ_CLASS        0x20
#define CLASS_INDEX      0xC0          // WORD; a subclass is inside [index, index + CLASS_CHILDREN]
#define CLASS_CHILDREN   0xC2

#define LOAD_HOLD_MS     500           // a slip of the finger must not throw progress away
#define KEEP_BACKUPS     20
#define COPY_WAIT_MS     10000         // for Steam to have the finished file on disk
#define COPY_RETRY_MS    250
#define NOTICE_MS        3000
#define AT(type, base, off) (*(type*)((char*)(base) + (off)))

typedef void (__fastcall *tick_t)(char* engine, void* edx, float dt);
typedef void (__fastcall *request_t)(char* engine, void* edx, int from_script, const DWORD* name,
                                     void* on_finished, int chapter, int keep, void* on_captured);
typedef int (__fastcall *slot_t)(char* engine, void* edx);
typedef int (__fastcall *has_save_t)(char* engine, void* edx, int slot);
typedef char* (__fastcall *last_save_t)(char* engine, void* edx, int slot);
typedef void (__fastcall *restart_t)(char* controller, void* edx);
typedef char* (__fastcall *game_info_t)(char* world, void* edx);
typedef struct { wchar_t* text; int count, room; } engine_string;   // count includes the final 0
typedef void (__fastcall *parse_entry_t)(char* entry, void* edx);
typedef void* (__fastcall *load_info_t)(char* pawn, void* edx);
typedef void (__cdecl *load_text_t)(char* entry, void* info, engine_string* text, void** extra);
typedef void (__fastcall *load_entry_t)(char* loader, void* edx, char* entry, engine_string* text, void* extra);
typedef void (__cdecl *free_t)(void* p);
typedef void* (__stdcall *disk_reader_t)(const wchar_t* path, int flags, void* error);
typedef DWORD (__fastcall *reader_t)(char* reader, void* edx);
typedef void (__fastcall *indicator_t)(char* indicator, void* edx, float dt);
typedef void* (__fastcall *ind_delete_t)(char* indicator, void* edx, unsigned flags);
typedef void (__fastcall *ind_show_t)(char* indicator, void* edx, int kind);
typedef void (__fastcall *ind_refresh_t)(char* indicator, void* edx);
typedef char* (__fastcall *find_child_t)(char* object, void* edx, const DWORD* name);
typedef void (__fastcall *label_game_t)(char* field, void* edx, void* cls, const wchar_t* key, int index);
typedef void (__fastcall *label_text_t)(char* field, void* edx, const engine_string* text);

static tick_t g_tick;
static int g_saveKey, g_loadKey;
static char g_backupDir[MAX_PATH];
static int g_saveWas, g_loadDone, g_broken;
static DWORD g_loadSince, g_saveStarted;   // 0 = not held / no save of ours running
static int g_saveSlot;

static int g_keep;                         // [quicksave] keep
static reader_t g_reader;
static char g_keptDir[MAX_PATH];           // a folder per Steam user below it
static char g_saveFile[KEPT_NAME_MAX];     // the file our save is written to, "" = not known yet
static DWORD g_copySince, g_copyNext;      // g_copySince 0 = no finished save waits to be copied
static int g_copyFailed;                   // the last quick save is not the kept one
static BYTE g_keptNow[256];                // slots with a save kept by this session

static indicator_t g_indicator;
static char* g_engine;
static char* g_labelField;                 // the text field with our text, NULL = the game's text
static const wchar_t* g_labelText;         // which of ours it is
static ULONGLONG g_labelSince;             // IND_SHOWN_SINCE when it was set
static int g_labelBroken;
static ind_delete_t g_indDelete;           // NULL = no notices
static char* g_ind;                        // the indicator last updated, NULL once it is deleted
static const wchar_t* g_notice;            // our notice in the text field, NULL = none
static DWORD g_noticeSince;                // 0 = not on screen, or on its way out
static wchar_t g_serveName[KEPT_NAME_MAX], g_servePath[MAX_PATH];   // for hk_reader

static int focused(void)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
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

// The game's save folder of the Steam user who is logged in.
static int saves_dir(char dir[MAX_PATH], DWORD* user)
{
    char steam[MAX_PATH];
    DWORD size = sizeof steam, n = sizeof *user;
    *user = 0;
    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath", RRF_RT_REG_SZ, NULL, steam, &size) ||
        RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam\\ActiveProcess", "ActiveUser", RRF_RT_REG_DWORD, NULL, user, &n) ||
        !*user) return 0;
    return _snprintf_s(dir, MAX_PATH, _TRUNCATE, "%s\\userdata\\%lu\\8870\\remote\\SaveData", steam, *user) > 0;
}

// The folder of this user's kept saves.
static int kept_dir(char dir[MAX_PATH], DWORD user)
{
    return _snprintf_s(dir, MAX_PATH, _TRUNCATE, "%s\\%lu", g_keptDir, user) > 0;
}

// Copies every .sav that is not in the backup folder yet. The game keeps two and a save here
// replaces one of them. Returns how many saves the game has, -1 when not all are safe in the
// backup folder.
static int back_up(void)
{
    char dir[MAX_PATH], from[MAX_PATH], to[MAX_PATH];
    DWORD user;
    WIN32_FIND_DATAA fd;
    HANDLE f;
    int safe = 0, found = 0;

    if (!saves_dir(dir, &user)) return -1;
    CreateDirectoryA(g_backupDir, NULL);
    if (_snprintf_s(from, sizeof from, _TRUNCATE, "%s\\*.sav", dir) < 0) return -1;
    f = FindFirstFileA(from, &fd);
    if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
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
    return safe == found ? found : -1;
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

// 0 when there is none, or it cannot be a checkpoint's.
static int file_name(const engine_string* name, char file[KEPT_NAME_MAX])
{
    return name->text && name->count > 1 && name->count <= KEPT_NAME_MAX &&
           WideCharToMultiByte(CP_ACP, 0, name->text, name->count, file, KEPT_NAME_MAX, NULL, NULL) == name->count;
}

static int writer_file(char* writer, char file[KEPT_NAME_MAX])
{
    return file_name((const engine_string*)(writer + WRITER_FILE), file);
}

// Our request blocks every other one until the writer exists, so the first writer seen after it
// is ours. An autosave can follow right behind: a writer with another name means ours is done.
static int save_done(char* engine)
{
    char now[KEPT_NAME_MAX];
    char* writer = AT(char*, engine, ENG_WRITER);
    if (!g_saveFile[0]) {
        if (!writer) return !AT(BYTE, engine, ENG_PENDING);
        if (!writer_file(writer, g_saveFile)) g_saveFile[0] = 0;
        return 0;
    }
    return !writer || !writer_file(writer, now) || strcmp(now, g_saveFile);
}

enum { TEXT_SAVING, TEXT_NO_SAVE, TEXT_NO_LOAD, TEXT_NOT_KEPT, TEXTS };

static const wchar_t* label_text(int which)
{
    static const struct { wchar_t code[4]; const wchar_t* text[TEXTS]; } k_text[] = {
        { L"DEU", { L"SCHNELLSPEICHERN...", L"SPEICHERN NICHT M\u00D6GLICH", L"LADEN NICHT M\u00D6GLICH", L"SPEICHERN FEHLGESCHLAGEN" } },
        { L"ESN", { L"GUARDADO R\u00C1PIDO...", L"NO SE PUEDE GUARDAR", L"NO SE PUEDE CARGAR", L"ERROR AL GUARDAR" } },
        { L"FRA", { L"SAUVEGARDE RAPIDE...", L"SAUVEGARDE IMPOSSIBLE", L"CHARGEMENT IMPOSSIBLE", L"\u00C9CHEC DE LA SAUVEGARDE" } },
        { L"ITA", { L"SALVATAGGIO RAPIDO...", L"IMPOSSIBILE SALVARE", L"IMPOSSIBILE CARICARE", L"SALVATAGGIO FALLITO" } },
        { L"POL", { L"SZYBKI ZAPIS...", L"NIE MO\u017BNA ZAPISA\u0106", L"NIE MO\u017BNA WCZYTA\u0106", L"ZAPIS NIEUDANY" } },
        { L"INT", { L"QUICK SAVING...", L"CANNOT SAVE NOW", L"CANNOT LOAD NOW", L"QUICK SAVE FAILED" } },
    };
    int i, last = (int)(sizeof k_text / sizeof k_text[0]) - 1;
    for (i = 0; i < last; i++)
        if (!_wcsnicmp((const wchar_t*)(g_base + VAR_LANGUAGE), k_text[i].code, 4)) break;
    return k_text[i].text[which];
}

// The game sets the text when the indicator appears, not when a second save follows while it is
// still on screen. So this puts ours there for our file, and the game's back for any other.
static void label(char* indicator)
{
    char file[KEPT_NAME_MAX], *field, *writer;
    ULONGLONG since = AT(ULONGLONG, indicator, IND_SHOWN_SINCE);
    int saving = AT(BYTE, indicator, IND_KIND) == 0, ours, set;
    const wchar_t* want = NULL;

    if (g_saveStarted && !g_saveFile[0]) {   // the first writer after our request, see save_done
        writer = AT(char*, g_engine, ENG_WRITER);
        if (!writer || !writer_file(writer, g_saveFile)) { g_saveFile[0] = 0; return; }
    }
    ours = saving && g_saveFile[0] && file_name((const engine_string*)(indicator + IND_FILE), file) && !strcmp(file, g_saveFile);
    // A notice stays in the field until the game needs it, also while it fades out.
    if (g_notice && indicator == g_ind) {
        if (saving && !((AT(BYTE, indicator, IND_SAVING) | AT(BYTE, indicator, IND_SAVING2)) & 2)) want = g_notice;
        else { g_notice = NULL; g_noticeSince = 0; }
    }
    if (!want && ours) want = label_text(TEXT_SAVING);
    if (!want && !g_labelField) return;
    field = ((find_child_t)(g_base + FN_FIND_CHILD))(indicator, NULL, (const DWORD*)(g_base + VAR_LABEL_NAME));
    if (!field || !(AT(BYTE, field, FIELD_FLAGS) & 1)) { g_labelField = NULL; return; }
    set = field == g_labelField && since == g_labelSince;
    if (want && (!set || want != g_labelText)) {
        engine_string text;
        text.text = (wchar_t*)want;
        text.count = text.room = (int)wcslen(text.text) + 1;
        ((label_text_t)(g_base + FN_LABEL_TEXT))(field, NULL, &text);
        if (field != g_labelField || want != g_labelText) logf_("quicksave: text on screen set");
        g_labelField = field;
        g_labelText = want;
        g_labelSince = since;
    } else if (!want) {
        if (set && saving)
            ((label_game_t)(g_base + FN_LABEL_GAME))(field, NULL, AT(void*, g_base, VAR_LABEL_CLASS), L"AutoSaveLabel", 0);
        g_labelField = NULL;
    }
}

static void label_broke(DWORD code)
{
    g_labelBroken = 1;
    g_notice = NULL;
    logf_("quicksave: exception 0x%08lX - the text on screen is the game's until restart", code);
}

static void __fastcall hk_indicator(char* indicator, void* edx, float dt)
{
    g_indicator(indicator, edx, dt);
    if (g_labelBroken || !g_engine) return;
    g_ind = indicator;
    __try {
        label(indicator);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        label_broke(GetExceptionCode());
    }
}

// A level change deletes the indicator and makes a new one.
static void* __fastcall hk_ind_delete(char* indicator, void* edx, unsigned flags)
{
    if (indicator == g_ind) {
        g_ind = NULL;
        g_notice = NULL;
        g_noticeSince = 0;
        g_labelField = NULL;
    }
    return g_indDelete(indicator, edx, flags);
}

// Shows one of our texts where the game shows "AUTOSAVING...". Not over a text of the game.
static void notice(int which)
{
    if (!g_indDelete || g_labelBroken) return;
    if (!g_ind) { logf_("quicksave: no place on screen for the notice yet"); return; }
    __try {
        if (!(AT(BYTE, g_ind, FIELD_FLAGS) & 1) || ((AT(BYTE, g_ind, IND_FLAGS) & 1) && !g_noticeSince)) return;
        ((ind_show_t)(g_base + FN_IND_SHOW))(g_ind, NULL, 0);
        g_notice = label_text(which);
        g_noticeSince = GetTickCount() | 1;
        label(g_ind);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        label_broke(GetExceptionCode());
    }
}

// The game's own function decides what comes after the notice: nothing, or its text for a save.
static void notice_tick(void)
{
    if (!g_noticeSince || GetTickCount() - g_noticeSince < NOTICE_MS) return;
    g_noticeSince = 0;
    if (!g_ind || g_labelBroken) return;
    __try {
        ((ind_refresh_t)(g_base + FN_IND_REFRESH))(g_ind, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        label_broke(GetExceptionCode());
    }
}

static void refuse(int which, const char* what, const char* why)
{
    logf_("quicksave: %s refused: %s", what, why);
    MessageBeep(MB_ICONWARNING);
    notice(which);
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
    if (!why && g_copySince) why = "the last quick save is still being copied";
    if (!why && back_up() <= 0) why = "the current saves could not be backed up";
    if (why) { refuse(TEXT_NO_SAVE, "save", why); return; }
    prune_backups();

    // The name of the last checkpoint: the game looks up the chapter by it when it loads. After an
    // older save was loaded, the newest file can be from a later chapter.
    memcpy(name, engine + ENG_NAME, sizeof name);
    if (!name[0]) memcpy(name, ((last_save_t)(g_base + FN_LAST_SAVE))(engine, NULL, slot) + SAVE_NAME, sizeof name);
    if (!name[0]) { refuse(TEXT_NO_SAVE, "save", "the last checkpoint has no name"); return; }
    ((request_t)(g_base + FN_REQUEST))(engine, NULL, 0, name, NULL, 0, 1, NULL);
    if (AT(BYTE, engine, ENG_PENDING) != 2) { refuse(TEXT_NO_SAVE, "save", "the game did not take the request"); return; }
    g_saveStarted = GetTickCount() | 1;
    g_saveSlot = slot;
    g_saveFile[0] = 0;
    logf_("quicksave: save requested, slot %d", slot);
}

// Copies the finished save to the folder for kept saves.
static void copy_tick(void)
{
    char from[MAX_PATH], dir[MAX_PATH];
    const char* why;
    DWORD user, now = GetTickCount();
    if (!g_copySince || (int)(now - g_copyNext) < 0) return;
    g_copyNext = now + COPY_RETRY_MS;
    if (!g_saveFile[0]) why = "the game wrote no file";
    else if (kept_slot(g_saveFile) != g_saveSlot) why = "the file is for another slot";
    else if (!saves_dir(from, &user) || !kept_dir(dir, user)) why = "Steam's save folder was not found";
    else {
        CreateDirectoryA(g_keptDir, NULL);
        CreateDirectoryA(dir, NULL);
        why = kept_store(from, g_saveFile, dir);
        if (!why) {
            logf_("quicksave: kept %s", g_saveFile);
            g_keptNow[g_saveSlot] = 1;
            g_copyFailed = 0;
            g_copySince = 0;
            return;
        }
        if (now - g_copySince < COPY_WAIT_MS) return;
    }
    g_copySince = 0;
    g_copyFailed = 1;
    logf_("quicksave: the save was not kept: %s", why);
    MessageBeep(MB_ICONWARNING);
    notice(TEXT_NOT_KEPT);
}

// Runs in the game's CheckpointReaderThread. The name has date, time and a running number in it,
// so a file with the same name is the same save.
static DWORD __fastcall hk_reader(char* reader, void* edx)
{
    const engine_string* name = (const engine_string*)(reader + READER_FILE);
    __try {
        if (g_serveName[0] && name->text && name->count > 1 && !_wcsicmp(name->text, g_serveName)) {
            void* archive = ((disk_reader_t)(g_base + FN_DISK_READER))(g_servePath, 2, AT(void*, g_base, VAR_ERROR));
            if (archive) {
                logf_("quicksave: the game reads the kept save");
                AT(void*, reader, READER_ARCHIVE) = archive;
                InterlockedExchange((volatile LONG*)(reader + READER_DONE), 1);
                return 0;
            }
            logf_("quicksave: the kept save could not be opened");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        logf_("quicksave: exception 0x%08lX while opening the kept save", GetExceptionCode());
    }
    return g_reader(reader, edx);
}

// What the player controller does to load the newest checkpoint, with an entry for our file.
static const char* load_kept(char* engine, char* controller, int slot, const char* dir, const char* file)
{
    static wchar_t name[KEPT_NAME_MAX];
    char path[MAX_PATH], entry[ENTRY_SIZE] = { 0 };
    char* pawn = AT(char*, controller, CTRL_PAWN);
    char* loader = AT(char*, engine, ENG_LOADER);
    engine_string text = { NULL, 0, 0 };
    void *info, *extra = NULL;
    int n;

    if (!loader) return "the game cannot change level now";
    if (_snprintf_s(path, sizeof path, _TRUNCATE, "%s\\%s", dir, file) < 0) return "the path is too long";
    if (!kept_check(path)) return "the kept quick save is damaged or cannot be read";
    n = MultiByteToWideChar(CP_ACP, 0, file, -1, name, KEPT_NAME_MAX);
    if (!n) return "the kept quick save has a strange name";
    AT(wchar_t*, entry, 0) = name;
    AT(int, entry, 4) = AT(int, entry, 8) = n;
    ((parse_entry_t)(g_base + FN_PARSE_ENTRY))(entry, NULL);
    if (!AT(DWORD, entry, SAVE_NAME) || AT(BYTE, entry, SAVE_SLOT) != slot || AT(BYTE, entry, SAVE_TYPE))
        return "the game does not know the kept quick save's name";
    if (back_up() < 0) return "the current saves could not be backed up";
    prune_backups();

    g_serveName[0] = 0;
    if (!MultiByteToWideChar(CP_ACP, 0, path, -1, g_servePath, MAX_PATH)) return "the path is too long";
    wcscpy_s(g_serveName, KEPT_NAME_MAX, name);
    logf_("quicksave: loading %s", file);
    info = AT(load_info_t, AT(char*, pawn, 0), PAWN_LOAD_INFO)(pawn, NULL);
    ((load_text_t)(g_base + FN_LOAD_TEXT))(entry, info, &text, &extra);
    ((load_entry_t)(g_base + FN_LOAD_ENTRY))(loader, NULL, entry, &text, extra);
    if (text.text) ((free_t)(g_base + FN_FREE))(text.text);
    return NULL;
}

static void load(char* engine)
{
    char* controller = controller_of(engine);
    const char* why = busy(engine);
    int slot = ((slot_t)(g_base + FN_SLOT))(engine, NULL) & 0xFF;
    char dir[MAX_PATH], file[KEPT_NAME_MAX];
    DWORD user;
    int found = 0;

    if (!why && (!controller || !in_story_game())) why = "not in a game";
    if (!why && g_keep) {
        if (g_copySince) why = "the last quick save is still being copied";
        else if (g_copyFailed) why = "the last quick save could not be kept";
        else if (!saves_dir(dir, &user) || !kept_dir(dir, user)) why = "Steam's save folder was not found";
        else if ((found = kept_find(dir, slot, file)) < 0) why = "the folder with the kept quick save cannot be read";
        else if (!found && g_keptNow[slot]) why = "the kept quick save is gone";
        else if (found) why = load_kept(engine, controller, slot, dir, file);
        if (!why && found) return;
    }
    if (!why && !((has_save_t)(g_base + FN_HAS_SAVE))(engine, NULL, slot)) why = "no checkpoint in this game";
    if (why) { refuse(TEXT_NO_LOAD, "load", why); return; }
    logf_("quicksave: %sloading the newest checkpoint, slot %d", g_keep ? "no kept quick save, " : "", slot);
    ((restart_t)(g_base + FN_RESTART))(controller, NULL);
}

static void before_tick(char* engine)
{
    int front = focused();
    int saveDown = front && (GetAsyncKeyState(g_saveKey) & 0x8000);
    int loadDown = front && (GetAsyncKeyState(g_loadKey) & 0x8000);

    if (g_saveStarted && save_done(engine)) {
        logf_("quicksave: save finished after %lu ms", GetTickCount() - g_saveStarted);
        g_saveStarted = 0;
        if (g_keep) g_copySince = g_copyNext = GetTickCount() | 1;
    }
    copy_tick();
    notice_tick();
    if (saveDown && !g_saveWas) save(engine);
    g_saveWas = saveDown;

    if (!loadDown) { g_loadSince = 0; g_loadDone = 0; }
    else if (!g_loadSince) g_loadSince = GetTickCount() | 1;
    else if (!g_loadDone && GetTickCount() - g_loadSince >= LOAD_HOLD_MS) { g_loadDone = 1; load(engine); }
}

static void __fastcall hk_tick(char* engine, void* edx, float dt)
{
    g_engine = engine;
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

// The functions the kept save needs, checked on their own: without them the keys still work the
// way they did before.
static int keep_install(const char* plugin_dir)
{
    static const struct { DWORD rva; unsigned char bytes[8]; } code[] = {
        { FN_PARSE_ENTRY, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 } },
        { FN_LOAD_TEXT,   { 0x56, 0x57, 0xE8, 0xD9, 0x0B, 0xA1, 0xFF, 0x8B } },
        { FN_LOAD_ENTRY,  { 0x53, 0x55, 0x8B, 0x6C, 0x24, 0x0C, 0x56, 0x8B } },
        { FN_FREE,        { 0x8B, 0x0D } },
        { FN_DISK_READER, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 } },
        { FN_READER,      { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x08, 0x00, 0x74 } },
    };
    int i, n;
    for (i = 0; i < (int)(sizeof code / sizeof code[0]); i++) {
        for (n = 8; n && !code[i].bytes[n - 1]; n--) {}
        if (memcmp((void*)(g_base + code[i].rva), code[i].bytes, n)) {
            logf_("quicksave: game code differs at RVA 0x%X", (unsigned)code[i].rva);
            return 0;
        }
    }
    if (_snprintf_s(g_keptDir, sizeof g_keptDir, _TRUNCATE, "%s\\quicksave", plugin_dir) < 0) return 0;
    g_reader = (reader_t)(g_base + FN_READER);
    return patch_slot("quicksave: checkpoint reader", SLOT_READER, FN_READER, (void*)hk_reader);
}

// Only the text on screen: without it the keys work the same.
static void label_install(void)
{
    static const unsigned char find[] = { 0x81, 0xC1, 0x98, 0x00, 0x00, 0x00, 0xE9 };
    static const unsigned char show[] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 };
    static const unsigned char show_ind[] = { 0x83, 0xEC, 0x08, 0x56, 0x8B, 0xF1, 0x8D, 0x44, 0x24, 0x04, 0x50, 0xC7, 0x86, 0xC0 };
    static const unsigned char refresh[] = { 0x56, 0x8B, 0xF1, 0xE8, 0x28, 0xC0, 0x00, 0x00, 0xF6, 0x86, 0xF4 };
    if (memcmp((void*)(g_base + FN_FIND_CHILD), find, sizeof find) ||
        memcmp((void*)(g_base + FN_LABEL_GAME), show, sizeof show) ||
        memcmp((void*)(g_base + FN_LABEL_TEXT), show, sizeof show)) {
        logf_("quicksave: game code differs - the text on screen is the game's");
        return;
    }
    g_indicator = (indicator_t)(g_base + FN_INDICATOR);
    if (!patch_slot("quicksave: text on screen", SLOT_INDICATOR, FN_INDICATOR, (void*)hk_indicator)) return;
    if (memcmp((void*)(g_base + FN_IND_SHOW), show_ind, sizeof show_ind) ||
        memcmp((void*)(g_base + FN_IND_REFRESH), refresh, sizeof refresh)) {
        logf_("quicksave: game code differs - a refused save only makes a sound");
        return;
    }
    g_indDelete = (ind_delete_t)(g_base + FN_IND_DELETE);
    if (!patch_slot("quicksave: notices", SLOT_IND_DELETE, FN_IND_DELETE, (void*)hk_ind_delete)) g_indDelete = NULL;
}

void quicksave_install(int save_key, int load_key, int keep, const char* plugin_dir)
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
    if (!patch_slot("quicksave: engine tick", SLOT_TICK, FN_TICK, (void*)hk_tick)) return;
    label_install();
    if (!keep) return;
    g_keep = keep_install(plugin_dir);
    if (!g_keep) logf_("quicksave: quick saves are not kept, the load key loads the newest checkpoint");
}
