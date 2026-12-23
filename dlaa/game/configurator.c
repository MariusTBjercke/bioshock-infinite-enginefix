// Infinite Advanced Configurator can replace the game's ambient occlusion by its own, VBAO. For things nearby it looks no
// further than 10 % of the height of the depth texture. In a small scene the picture is only the corner of that texture,
// so it looks too far by full / small: the dark areas around things get wider and darker (docs/dlaa-upscaling.md).
//
// The 0.1 is a number in the mod's memory that nothing else uses. While the scene is small it is made smaller by as much,
// and it gets its own value back when it is not. The mod's file is never touched. Without the mod there is nothing to do,
// and a version that is not the one looked at is left alone: it may have been corrected there.
#include "configurator.h"
#include "plugin.h"
#include <string.h>

#define MODULE "InfiniteAdvancedConfigurator.asi"
#define STAMP 0x6B248279u        // 0.1.38
#define IMAGE_SIZE 0x2DC000u
#define PLACE 0x5E7B5            // mulps xmm1, [NUMBERS]: a strength, then the height of the texture
#define NUMBERS 0x19A610
static const unsigned char k_code[] = { 0x0F, 0x59, 0x0D };
static const float k_numbers[4] = { 1.25f, 0.1f, 0, 0 };

static float* g_reach;
static int g_looked;

static float* find(void)
{
    unsigned char* mod = (unsigned char*)GetModuleHandleA(MODULE);
    const IMAGE_NT_HEADERS32* nt;
    const unsigned char* numbers;
    DWORD old;
    if (!mod) return NULL;
    nt = (const IMAGE_NT_HEADERS32*)(mod + ((const IMAGE_DOS_HEADER*)mod)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != STAMP || nt->OptionalHeader.SizeOfImage != IMAGE_SIZE) {
        logf_("configurator: Advanced Configurator is another version than 0.1.38 (%08lX), its VBAO is left as it is", nt->FileHeader.TimeDateStamp);
        return NULL;
    }
    numbers = mod + NUMBERS;
    if (memcmp(mod + PLACE, k_code, sizeof k_code) || memcmp(mod + PLACE + sizeof k_code, &numbers, sizeof numbers) ||
        memcmp(numbers, k_numbers, sizeof k_numbers)) {
        logf_("configurator: Advanced Configurator is not as expected in memory, its VBAO is left as it is");
        return NULL;
    }
    if (!VirtualProtect((void*)(numbers + 4), 4, PAGE_READWRITE, &old)) {
        logf_("configurator: VirtualProtect failed (%lu), VBAO is left as it is", GetLastError());
        return NULL;
    }
    logf_("configurator: Advanced Configurator 0.1.38 found, its VBAO follows the size of the scene");
    return (float*)(numbers + 4);
}

void configurator_frame(float grow)
{
    float reach = k_numbers[1] / grow;
    if (!g_cfg.configurator) return;
    if (!g_looked) {             // all plugins are loaded long before the first frame
        g_looked = 1;
        __try { g_reach = find(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { logf_("configurator: an exception, VBAO is left as it is"); }
    }
    if (g_reach && *g_reach != reach) *g_reach = reach;
}
