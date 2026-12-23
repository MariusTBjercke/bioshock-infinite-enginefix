// Less flicker on distant buildings: the camera starts to draw a little further out.
//
// Two surfaces close together far away (a window and what is behind it) land on the same depth
// value, and which one is in front changes from frame to frame. The projection has no far limit,
// so the precision far away grows in step with the near limit. Every user of that limit asks
// one small function, which is replaced here. docs/fixes/distant-flicker.md

#include <stdlib.h>
#include <string.h>
#include "enginefix.h"

#define RVA_NEAR_PLANE   0x392690   // float __thiscall (camera)
#define CAMERA_OVERRIDE  0x240      // object that sets the camera, or NULL
#define OVERRIDE_NEAR    0x220      // float in it
#define DEFAULT_NEAR     10.0f      // the game's value without one
#define MAX_FACTOR       10.0f

// "camera" is the player's controller. While the player aims, the weapon is held right in front of the camera.
#define CONTROLLER_PAWN  0x1FC
#define PAWN_LEFT        0x1DE4     // what is in the hands: weapons and vigors
#define PAWN_RIGHT       0x1DE8
#define WEAPON_FLAGS     0x3F4
#define WEAPON_ZOOMED    (1u << 22)
#define WEAPON_PAWN      0xD88      // who has it
#define RVA_IS_ZOOMED    0x825980   // reads that flag
#define RVA_IN_HANDS     0x6B5420   // reads both hands
#define LOWERING_MS      500        // after aiming, until the weapon is back

static const BYTE k_old[] = {
    0x51, 0x8B, 0x81, 0x40, 0x02, 0x00, 0x00, 0x85, 0xC0, 0x74, 0x12,
    0xF3, 0x0F, 0x10, 0x80, 0x20, 0x02, 0x00, 0x00,
};

static const BYTE k_is_zoomed[] = { 0x8B, 0x81, 0xF4, 0x03, 0x00, 0x00, 0xC1, 0xE8, 0x16, 0x83, 0xE0, 0x01, 0xC3 };
static const BYTE k_in_hands[] = {
    0x0F, 0xB6, 0x44, 0x24, 0x04, 0x83, 0xE8, 0x00, 0x74, 0x1A, 0x83, 0xE8, 0x01, 0x74, 0x0D, 0x83, 0xE8, 0x01, 0x75, 0x1F,
    0x8B, 0x89, 0xF0, 0x1D, 0x00, 0x00, 0xEB, 0x0E, 0x8B, 0x89, 0xE4, 0x1D, 0x00, 0x00, 0xEB, 0x06, 0x8B, 0x89, 0xE8, 0x1D, 0x00, 0x00,
};

static const char* g_ini;
static int g_installed;
static volatile float g_factor = 1.0f;
static volatile float g_seen;       // the game's last value, for the log
static volatile LONG g_aimed;       // times the player began to aim
static int g_can_tell;              // the code around the weapon is the known one

// Only the game's normal limit is moved. When it sets another one itself, as it does at times with the
// sniper rifle, that value is there for a reason: multiplied, the sight of the rifle is cut away.
static float used(float v)
{
    return v == DEFAULT_NEAR ? v * g_factor : v;
}

static int is_zoomed(const BYTE* pawn, UINT hand)
{
    const BYTE* w = *(const BYTE* const*)(pawn + hand);
    // Another kind of pawn has something else there. A weapon knows who holds it.
    return w && *(const BYTE* const*)(w + WEAPON_PAWN) == pawn && *(const DWORD*)(w + WEAPON_FLAGS) & WEAPON_ZOOMED;
}

// Also for a moment after it. Only the game thread asks for the limit.
static int is_aiming(const BYTE* controller)
{
    static DWORD until;
    static int was;
    const BYTE* pawn;
    int now = 0;
    if (!g_can_tell) return 0;
    __try {
        pawn = *(const BYTE* const*)(controller + CONTROLLER_PAWN);
        now = pawn && (is_zoomed(pawn, PAWN_LEFT) || is_zoomed(pawn, PAWN_RIGHT));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
    if (now && !was) g_aimed++;
    if (now || was) until = GetTickCount() + LOWERING_MS;
    was = now;
    return now || (LONG)(until - GetTickCount()) > 0;
}

// __fastcall with one argument takes it in ECX and cleans nothing up, like the original.
static float __fastcall near_plane(const BYTE* camera)
{
    const BYTE* o = *(const BYTE* const*)(camera + CAMERA_OVERRIDE);
    float v = o ? *(const float*)(o + OVERRIDE_NEAR) : DEFAULT_NEAR;
    g_seen = v;
    return g_factor != 1.0f && is_aiming(camera) ? v : used(v);
}

// 1 to MAX_FACTOR. Anything else, also text that is no number, is the game's own behaviour.
static float read_factor(void)
{
    char text[32];
    float f;
    GetPrivateProfileStringA("fixes", "distant_flicker", "1", text, sizeof text, g_ini);
    f = (float)atof(text);
    return f >= 1.0f && f <= MAX_FACTOR ? f : 1.0f;
}

void near_plane_install(const char* ini)
{
    BYTE* p = (BYTE*)(g_base + RVA_NEAR_PLANE);
    DWORD old;
    if (memcmp(p, k_old, sizeof k_old) != 0) {
        logf_("fix: distant flicker: the code at RVA 0x%X is not as expected, left alone", RVA_NEAR_PLANE);
        return;
    }
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("fix: distant flicker: cannot write (%lu)", GetLastError());
        return;
    }
    g_ini = ini;
    g_factor = read_factor();
    p[0] = 0xE9;
    *(int*)(p + 1) = (int)((BYTE*)near_plane - (p + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    g_installed = 1;
    g_can_tell = !memcmp((const void*)(g_base + RVA_IS_ZOOMED), k_is_zoomed, sizeof k_is_zoomed) &&
                 !memcmp((const void*)(g_base + RVA_IN_HANDS), k_in_hands, sizeof k_in_hands);
    if (!g_can_tell) logf_("fix: distant flicker: the code for the weapon is not as expected, the limit does not go back while aiming");
    logf_("fix: distant flicker: near limit x %.2f, RVA 0x%X", g_factor, RVA_NEAR_PLANE);
}

// Reads the factor again every two seconds, so it can be tuned while the game runs.
void near_plane_tick(void)
{
    static int ticks;
    static float logged;
    static LONG aimed;
    float f, seen;
    if (!g_installed || ++ticks % 8) return;
    f = read_factor();
    if (f != g_factor) {
        g_factor = f;
        logf_("fix: distant flicker: factor changed to %.2f", f);
    }
    if (g_aimed != aimed) {
        if (!aimed) logf_("fix: distant flicker: the player aims, the game's own limit until the weapon is down again");
        aimed = g_aimed;
    }
    seen = g_seen;
    if (seen != logged) {
        logged = seen;
        logf_("fix: distant flicker: the game's near limit is %.2f, used %.2f", seen, used(seen));
    }
}
