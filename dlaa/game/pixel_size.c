// Two things are decided from a size in pixels before the insert point, and have to follow the size of the finished
// picture instead of the small scene:
//
// Shadow maps of characters and things: their size, and how far away the shadow fades, from the size in pixels times
// ShadowTexelsPerPixel. They got half as large and faded nearer.
//
// Characters (0x44F360): size in pixels / 320 says how often one that stands still is animated, whether the face
// moves and it blinks, and its level of detail. All that ended at 2/3 of the distance in Quality.
//
// The shadow setting itself is left alone: the game saves its settings, and a larger value would grow with every
// start. The instructions that read the two numbers are pointed at copies.
#include "pixel_size.h"
#include "game_build.h"
#include <string.h>

typedef struct { UINT place; unsigned char code[4]; } read_at;

static const read_at k_shadows[] = {
    { 0x59FB12, { 0xF3, 0x0F, 0x59, 0x0D } }, { 0x5A0654, { 0xF3, 0x0F, 0x59, 0x0D } },
    { 0x5A1122, { 0xF3, 0x0F, 0x59, 0x0D } }, { 0x5ACE32, { 0xF3, 0x0F, 0x10, 0x0D } },
};
static const read_at k_characters[] = { { 0x44F3D2, { 0xF3, 0x0F, 0x5E, 0x15 } } };
#define SHADOW_SETTING 0x131921C
#define CHARACTER_NUMBER 0xF417E8

static float g_shadow = 1.27324f;     // the game's default, until the first frame
static float g_character = 320;
static int g_shadows;

static int redirect(const char* name, const read_at* list, int count, UINT number, float* ours)
{
    const float *theirs = (const float*)(g_base + number), *now;
    DWORD old;
    int i;
    for (i = 0; i < count; i++) {
        const unsigned char* at = (const unsigned char*)(g_base + list[i].place);
        memcpy((void*)&now, at + 4, sizeof now);
        if (memcmp(at, list[i].code, 4) || now != theirs) {
            logf_("hook: %s: RVA 0x%X is not the known code - as the small scene makes it", name, list[i].place);
            return 0;
        }
    }
    for (i = 0; i < count; i++) {
        unsigned char* at = (unsigned char*)(g_base + list[i].place + 4);
        if (!VirtualProtect(at, 4, PAGE_EXECUTE_READWRITE, &old)) { logf_("hook: %s: VirtualProtect failed (%lu)", name, GetLastError()); break; }
        memcpy(at, (const void*)&ours, sizeof ours);
        VirtualProtect(at, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, 4);
    }
    if (i == count) logf_("hook: %s, %d reads", name, count);
    return i > 0;
}

void pixel_size_install(void)
{
    if (g_cfg.shadows) g_shadows = redirect("shadow size", k_shadows, sizeof k_shadows / sizeof *k_shadows, SHADOW_SETTING, &g_shadow);
    if (!g_cfg.detail) return;
    if (*(const float*)(g_base + CHARACTER_NUMBER) != g_character) logf_("hook: character detail: the number is not the known one");
    else redirect("character detail", k_characters, 1, CHARACTER_NUMBER, &g_character);
}

void pixel_size_frame(float grow)
{
    if (g_shadows) g_shadow = *(const float*)(g_base + SHADOW_SETTING) * grow;
    g_character = 320 / grow;
}
