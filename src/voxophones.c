// [subtitles] voxophones (docs/fixes/voxophone-subtitles.md).
//
// The game has the full text of every recording, shows it in the menu, and tells its subtitle
// manager how long a recording lasts and when it stops. It never hands over the text, so nothing
// shows while a recording plays. This does that last step with the game's own subtitle display.
//
// All offsets are for the build in k_builds; the caller checks that. Everything but the duration
// callback runs on the game thread, in the subtitle manager's tick.

#include <windows.h>
#include <string.h>
#include "enginefix.h"
#include "captions.h"

// RVAs
#define SLOT_TICK          0x0100F62Cu   // subtitle manager, second vtable: Tick(float)
#define FN_TICK            0x009FDF10u
#define SLOT_TICKABLE      0x0100F630u   // the slot after it: IsTickable(), asked every frame
#define FN_TICKABLE        0x009FC9C0u
#define SLOT_DURATION      0x00FBEAFCu   // recording queue, sound listener: OnDuration
#define FN_DURATION        0x008703E0u
#define FN_SUBTITLES_ON    0x009FC940u   // int (void): the player's subtitle option
#define FN_RESOLVE         0x0029FB70u   // refreshes a cached object reference (thiscall, class)
#define FN_SHOW            0x008C8650u   // HUD: show a subtitle (thiscall, text, colour, 0)
#define FN_PLAY_POSITION   0x00D36B20u   // AK::SoundEngine::GetSourcePlayPosition
#define VAR_HUD_CLASS      0x0136A2DCu

// Subtitle manager
#define MGR_FROM_TICK      0x28          // the tick's this is this far into the object
#define MGR_FLAGS          0x08          // object flags; the game does not tick it when one of these is set
#define MGR_FLAGS_DEAD     0x01000004u
#define MGR_SHOWING        0x104         // bit 0: one of its own subtitles is on screen
#define MGR_HUD_REF        0x150
#define MGR_HUD            0x16C
// Recording queue
#define QUEUE_FROM_LISTENER 0x28
#define QUEUE_PLAYER       0x14
#define QUEUE_NAME         0x2C          // FName of the recording that plays, 0 when none
#define QUEUE_PLAYING_ID   0x34
// Player: array of { FName name; FString transcript; event; byte }
#define PLAYER_LOGS        0x1AB0
#define LOG_SIZE           0x1C
#define LOG_TRANSCRIPT     8

#define TEXT_MAX 4096
#define AT(type, base, off) (*(type*)((char*)(base) + (off)))

typedef struct { wchar_t* data; int num, max; } fstring;   // num counts the terminator

typedef void (__fastcall *tick_t)(char* self, void* edx, float dt);
typedef int (__fastcall *tickable_t)(char* self, void* edx);
typedef void (__fastcall *duration_t)(char* self, void* edx, DWORD id, void* name, float seconds);
typedef int (__cdecl *subtitles_on_t)(void);
typedef void (__fastcall *resolve_t)(void* ref, void* edx, void* cls);
typedef void (__fastcall *show_t)(void* hud, void* edx, const fstring* text, const DWORD* colour, const wchar_t* tag);
typedef int (__cdecl *position_t)(DWORD id, int* ms, int extrapolate);

static tick_t g_tick;
static tickable_t g_tickable;
static duration_t g_duration;
static DWORD g_colour;

// Set by the duration callback, read by the tick.
static char* volatile g_queue;
static volatile LONG g_id;
static volatile float g_seconds;
static volatile DWORD g_started;

// The recording on screen. Game thread only.
static DWORD g_playing;
static wchar_t g_text[TEXT_MAX];
static caption g_captions[CAPTIONS_LIMIT];
static int g_count, g_shown = -1, g_drawn, g_lastMs, g_known, g_broken, g_forced;

static void __fastcall hk_duration(char* self, void* edx, DWORD id, void* name, float seconds)
{
    // One recording can report several sounds (needle, voice): the longest is the voice.
    if ((DWORD)g_id != id) { g_started = GetTickCount(); g_seconds = seconds; g_queue = self - QUEUE_FROM_LISTENER; g_id = (LONG)id; }
    else if (seconds > g_seconds) g_seconds = seconds;
    g_duration(self, edx, id, name, seconds);
}

static void* find_hud(char* mgr)
{
    ((resolve_t)(g_base + FN_RESOLVE))(mgr + MGR_HUD_REF, NULL, *(void**)(g_base + VAR_HUD_CLASS));
    return AT(void*, mgr, MGR_HUD);
}

static void draw(char* mgr, const wchar_t* text, int len, DWORD colour)
{
    wchar_t line[CAPTION_MAX + 8];
    fstring s;
    void* hud = find_hud(mgr);
    if (!hud) return;
    memcpy(line, text, len * sizeof *line);
    line[len] = 0;
    s.data = line;
    s.num = s.max = len + 1;
    ((show_t)(g_base + FN_SHOW))(hud, NULL, &s, &colour, NULL);
}

static void begin(char* queue, DWORD id)
{
    char* player = AT(char*, queue, QUEUE_PLAYER);
    char* log = AT(char*, player, PLAYER_LOGS);
    int n = AT(int, player, PLAYER_LOGS + 4), i, len = 0;
    const DWORD* name = &AT(DWORD, queue, QUEUE_NAME);
    g_playing = id;
    g_count = 0;
    g_shown = -1;
    g_lastMs = -1;
    g_known = 0;
    for (i = 0; i < n; i++, log += LOG_SIZE) {
        const fstring* t = &AT(fstring, log, LOG_TRANSCRIPT);
        if (AT(DWORD, log, 0) != name[0] || AT(DWORD, log, 4) != name[1]) continue;
        len = t->num - 1;
        if (!t->data || len <= 0) len = 0;
        if (len > TEXT_MAX - 1) len = TEXT_MAX - 1;
        memcpy(g_text, t->data, len * sizeof *g_text);
        g_text[len] = 0;
        g_count = captions_split(g_text, len, g_captions, CAPTIONS_LIMIT);
        break;
    }
    logf_("voxophone: playing %lu, %.1f s, transcript %d characters, %d captions, %lu ms after its start%s", id, g_seconds, len,
          g_count, GetTickCount() - g_started, i == n ? " - recording not in the player's list" : "");
}

static void update(char* mgr)
{
    char* queue = g_queue;
    DWORD id = (DWORD)g_id;
    int dialogue = AT(DWORD, mgr, MGR_SHOWING) & 1;
    int active = queue && id && AT(DWORD, queue, QUEUE_PLAYING_ID) == id &&
                 (AT(DWORD, queue, QUEUE_NAME) || AT(DWORD, queue, QUEUE_NAME + 4));
    int ms = 0, i, want = -1;

    if (active && g_playing != id) begin(queue, id);
    if (!active && g_playing) {
        logf_("voxophone: ended at %.1f s", g_lastMs / 1000.0);
        g_playing = 0;
        if ((DWORD)g_id == id) g_id = 0;
    }
    if (active && g_count && ((subtitles_on_t)(g_base + FN_SUBTITLES_ON))()) {
        // The sound engine knows where it is, also after a pause. The clock is only a fallback.
        // It stops answering just before the end: then the last known position stands.
        int known = ((position_t)(g_base + FN_PLAY_POSITION))(id, &ms, 1) == 1;
        if (known) g_known = 1;
        else ms = g_known ? g_lastMs : (int)(GetTickCount() - g_started);
        if (g_lastMs < 0) logf_("voxophone: first position %d ms%s", ms, known ? "" : " (clock)");
        g_lastMs = ms;
        for (i = 0; i < g_count && g_seconds > 0 && ms >= g_captions[i].from * g_seconds * 1000; i++) want = i;
        if (want < 0) want = 0;
    }
    if (dialogue) g_drawn = 0;   // someone speaks: theirs is on screen, ours returns afterwards
    else if (want >= 0 && (want != g_shown || !g_drawn)) {
        draw(mgr, g_text + g_captions[want].start, g_captions[want].len, g_colour);
        g_drawn = 1;
    } else if (want < 0 && g_drawn) {
        draw(mgr, L"", 0, 0xFFFFFFFF);
        g_drawn = 0;
    }
    g_shown = want;
}

// The manager is only ticked while it has subtitles of its own, so without this a recording stays
// silent on screen until someone speaks.
static int __fastcall hk_tickable(char* self, void* edx)
{
    int own = g_tickable(self, edx);
    g_forced = 0;
    if (own || g_broken || (!g_id && !g_drawn)) return own;
    __try {
        char* mgr = self - MGR_FROM_TICK;
        g_forced = !(AT(DWORD, mgr, MGR_FLAGS) & MGR_FLAGS_DEAD) && find_hud(mgr) != NULL;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_broken = 1;
        logf_("voxophone: exception 0x%08lX - subtitles for recordings are off until restart", GetExceptionCode());
    }
    return g_forced;
}

static void __fastcall hk_tick(char* self, void* edx, float dt)
{
    if (!g_forced) g_tick(self, edx, dt);   // forced: the game would not have ticked it
    if (g_broken || (!g_id && !g_drawn)) return;
    __try {
        update(self - MGR_FROM_TICK);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_broken = 1;
        logf_("voxophone: exception 0x%08lX - subtitles for recordings are off until restart", GetExceptionCode());
    }
}

void voxophones_install(int rgb)
{
    static const unsigned char show[] = { 0x68 }, resolve[] = { 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x1C, 0x00 };
    if (g_build < 0) {
        logf_("voxophone: unknown game build - subtitles for recordings are off");
        return;
    }
    if (memcmp((void*)(g_base + FN_SHOW), show, sizeof show) || memcmp((void*)(g_base + FN_RESOLVE), resolve, sizeof resolve)) {
        logf_("voxophone: game code differs - subtitles for recordings are off");
        return;
    }
    g_colour = 0xFF000000u | (DWORD)rgb;   // the game's colour is B, G, R, A in memory
    g_tick = (tick_t)(g_base + FN_TICK);
    g_duration = (duration_t)(g_base + FN_DURATION);
    g_tickable = (tickable_t)(g_base + FN_TICKABLE);
    if (patch_slot("voxophone: tickable", SLOT_TICKABLE, FN_TICKABLE, (void*)hk_tickable) &&
        patch_slot("voxophone: tick", SLOT_TICK, FN_TICK, (void*)hk_tick))
        patch_slot("voxophone: duration", SLOT_DURATION, FN_DURATION, (void*)hk_duration);
}
