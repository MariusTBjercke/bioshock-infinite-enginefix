// The game picks the size of each such map, and how far away the shadow fades, from the thing's size in pixels times
// ShadowTexelsPerPixel. With a smaller view the maps got half as large, and the shadows faded nearer.
//
// The setting itself is left alone: the game saves its settings, and a larger value would grow with every start. The
// four instructions that read it are pointed at a copy, which is the game's value times full / small.
#include "shadow_size.h"
#include "game_build.h"
#include <string.h>

#define SETTING 0x131921C

static float g_value = 1.27324f;      // the game's default, until the first frame
static const struct { UINT place; unsigned char code[4]; } k_read[] = {
    { 0x59FB12, { 0xF3, 0x0F, 0x59, 0x0D } }, { 0x5A0654, { 0xF3, 0x0F, 0x59, 0x0D } },
    { 0x5A1122, { 0xF3, 0x0F, 0x59, 0x0D } }, { 0x5ACE32, { 0xF3, 0x0F, 0x10, 0x0D } },
};
#define READS ((int)(sizeof k_read / sizeof *k_read))
static int g_installed;

int shadow_size_install(void)
{
    const float *setting = (const float*)(g_base + SETTING), *ours = &g_value, *now;
    DWORD old;
    int i;
    for (i = 0; i < READS; i++) {
        const unsigned char* at = (const unsigned char*)(g_base + k_read[i].place);
        memcpy((void*)&now, at + 4, sizeof now);
        if (memcmp(at, k_read[i].code, 4) || now != setting) {
            logf_("hook: shadow size: RVA 0x%X is not the known code - shadows are coarser in a small scene", k_read[i].place);
            return 0;
        }
    }
    for (i = 0; i < READS; i++) {
        unsigned char* at = (unsigned char*)(g_base + k_read[i].place + 4);
        if (!VirtualProtect(at, 4, PAGE_EXECUTE_READWRITE, &old)) { logf_("hook: shadow size: VirtualProtect failed (%lu)", GetLastError()); break; }
        memcpy(at, (const void*)&ours, sizeof ours);
        VirtualProtect(at, 4, old, &old);
        FlushInstructionCache(GetCurrentProcess(), at, 4);
    }
    g_installed = i > 0;       // the copy has the game's value at least
    if (i == READS) logf_("hook: shadow size, %d reads", READS);
    return g_installed;
}

void shadow_size_frame(float grow)
{
    if (g_installed) g_value = *(const float*)(g_base + SETTING) * grow;
}
