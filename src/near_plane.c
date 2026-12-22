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

static const BYTE k_old[] = {
    0x51, 0x8B, 0x81, 0x40, 0x02, 0x00, 0x00, 0x85, 0xC0, 0x74, 0x12,
    0xF3, 0x0F, 0x10, 0x80, 0x20, 0x02, 0x00, 0x00,
};

static const char* g_ini;
static int g_installed;
static volatile float g_factor = 1.0f;
static volatile float g_seen;       // the game's last value, for the log

// Only the game's normal limit is moved. When it sets another one itself, as it does at times with the
// sniper rifle, that value is there for a reason: multiplied, the sight of the rifle is cut away.
static float used(float v)
{
    return v == DEFAULT_NEAR ? v * g_factor : v;
}

// __fastcall with one argument takes it in ECX and cleans nothing up, like the original.
static float __fastcall near_plane(const BYTE* camera)
{
    const BYTE* o = *(const BYTE* const*)(camera + CAMERA_OVERRIDE);
    float v = o ? *(const float*)(o + OVERRIDE_NEAR) : DEFAULT_NEAR;
    g_seen = v;
    return used(v);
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
    logf_("fix: distant flicker: near limit x %.2f, RVA 0x%X", g_factor, RVA_NEAR_PLANE);
}

// Reads the factor again every two seconds, so it can be tuned while the game runs.
void near_plane_tick(void)
{
    static int ticks;
    static float logged;
    float f, seen;
    if (!g_installed || ++ticks % 8) return;
    f = read_factor();
    if (f != g_factor) {
        g_factor = f;
        logf_("fix: distant flicker: factor changed to %.2f", f);
    }
    seen = g_seen;
    if (seen != logged) {
        logged = seen;
        logf_("fix: distant flicker: the game's near limit is %.2f, used %.2f", seen, used(seen));
    }
}
