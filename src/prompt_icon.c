// Elizabeth's picture (coin, ammo, health) no longer stays on screen after a quick press of the use key.
//
// The key's animation ends inside the HUD movie's own step, and the game hides the picture right there. When the
// picture came up in the same step as the key went down, its "stop, now fully visible" script waits in the movie's
// queue at that moment, runs next, and freezes the picture. Here the game does the same work a moment later, from
// the HUD's next tick, when that queue is empty. docs/fixes/prompt-icon.md

#include <string.h>
#include "enginefix.h"

// XClikHUDButtonActionFeedback, the widget with the key hints and the picture
#define W_WANTED         0x194      // byte, kind of prompt
#define W_SHOWN          0x195      // the kind on screen; changes wait while the key's animation runs
#define FIRST_PICTURE    3          // from here on the kinds have a picture of Elizabeth's

#define RVA_COMPLETED    0xA0D0C0   // void __thiscall (widget): the key's animation is over
#define RVA_CALLED       0x66AFE2   // where the movie's callback calls it
#define RVA_MENU_OPEN    0x6ED9F0   // int __thiscall (controller)
#define RVA_HUD_TICK     0x8CF320   // in the HUD's tick: the widget goes to EDI, then that question
#define HUD_TICK_CALL    8          // the call in it
#define TICK_GONE_MS     250        // the HUD does not tick: nothing would do the work later

static const BYTE k_called[] = { 0x8B, 0xCE, 0xE8, 0xD7, 0x20, 0x3A, 0x00, 0x5E, 0xC2, 0x08, 0x00 };
static const BYTE k_hud_tick[] = {
    0x8B, 0xF8, 0x85, 0xFF, 0x74, 0x12, 0x8B, 0xCB, 0xE8, 0xC3, 0xE6, 0xE1, 0xFF, 0x85, 0xC0, 0x75, 0x07,
    0x8B, 0xCF, 0xE8, 0x88, 0xFF, 0x13, 0x00,
};

typedef void (__fastcall *completed_t)(BYTE* widget);

// Game thread only
static completed_t g_completed;
static uintptr_t g_menu_open;
static BYTE* g_waiting;             // only compared, never read: the widget may be gone
static DWORD g_ticked;
static BYTE g_picture;              // kind on screen, for the log
static DWORD g_picture_since;

static void __fastcall hk_completed(BYTE* widget)
{
    if (GetTickCount() - g_ticked > TICK_GONE_MS) { g_completed(widget); return; }
    g_waiting = widget;
}

static void __fastcall hud_tick(BYTE* widget)
{
    g_ticked = GetTickCount();
    if (widget[W_SHOWN] != g_picture) {
        g_picture = widget[W_SHOWN];
        g_picture_since = g_ticked;
    }
    if (!g_waiting) return;
    if (g_waiting == widget) {
        // About 333 ms is the case that used to freeze the picture.
        if (g_picture >= FIRST_PICTURE && widget[W_WANTED] < FIRST_PICTURE)
            logf_("fix: prompt icon: picture %d goes, %lu ms after it came", g_picture, g_ticked - g_picture_since);
        g_completed(widget);
    }
    g_waiting = NULL;
}

// In place of the call to RVA_MENU_OPEN: controller in ECX, widget in EDI.
static __declspec(naked) void hk_hud_tick(void)
{
    __asm {
        push ecx
        mov ecx, edi
        call hud_tick
        pop ecx
        jmp dword ptr [g_menu_open]
    }
}

static int aim_call(BYTE* call, const void* hook)
{
    DWORD old;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("fix: prompt icon: cannot write (%lu)", GetLastError());
        return 0;
    }
    *(DWORD*)(call + 1) = (DWORD)(uintptr_t)hook - (DWORD)(uintptr_t)(call + 5);
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return 1;
}

void prompt_icon_install(void)
{
    BYTE* called = (BYTE*)(g_base + RVA_CALLED);
    BYTE* tick = (BYTE*)(g_base + RVA_HUD_TICK);
    if (memcmp(called, k_called, sizeof k_called) || memcmp(tick, k_hud_tick, sizeof k_hud_tick)) {
        logf_("fix: prompt icon: the code at RVA 0x%X or 0x%X is not as expected, left alone", RVA_CALLED, RVA_HUD_TICK);
        return;
    }
    g_completed = (completed_t)(g_base + RVA_COMPLETED);
    g_menu_open = g_base + RVA_MENU_OPEN;
    // The tick first: without it nothing would do the work that the other one puts off.
    if (aim_call(tick + HUD_TICK_CALL, (const void*)hk_hud_tick) && aim_call(called + 2, (const void*)hk_completed))
        logf_("fix: prompt icon: Elizabeth's picture is hidden from the HUD's tick, RVA 0x%X and 0x%X", RVA_CALLED, RVA_HUD_TICK);
}
