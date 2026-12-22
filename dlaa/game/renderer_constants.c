#include "renderer_constants.h"
#include "game_build.h"
#include "plugin.h"
#include <string.h>

#define CONSTANTS 0x3D8
#define INSTANCES 0xC8
#define CONSTANTS_SIZE 0x2C
#define CONSTANTS_DATA 0x34

const float* renderer_constants(const void* renderer, int slot, UINT bytes, UINT* size)
{
    const char* c = (*(const char***)((const char*)renderer + CONSTANTS))[slot];
    if (!c || *(const UINT*)(c + CONSTANTS_SIZE) < bytes) return NULL;
    if (size) *size = *(const UINT*)(c + CONSTANTS_SIZE);
    return *(const float**)(c + CONSTANTS_DATA);
}

UINT renderer_instances(const void* renderer) { return *(const UINT*)((const char*)renderer + INSTANCES); }

int renderer_constants_known(const char* who)
{
    // The renderer gives its constants to Direct3D: the list of buffers, and size and memory of one.
    static const struct { UINT place; unsigned char code[8]; } k[] = {
        { 0x6438E0, { 0x8B, 0x86, 0xD8, 0x03, 0x00, 0x00, 0x8B, 0x1C } },
        { 0x643859, { 0x8B, 0x4E, 0x2C, 0x8B, 0x56, 0x44, 0xD1, 0xE9 } },
        { 0x643894, { 0x51, 0xFF, 0x76, 0x34, 0x8B, 0x3A, 0x6A, 0x00 } },
        { 0x64727C, { 0x8B, 0x95, 0xC8, 0x00, 0x00, 0x00, 0x8B, 0x08 } },
    };
    int i;
    for (i = 0; i < 4; i++)
        if (memcmp((const void*)(g_base + k[i].place), k[i].code, 8)) {
            logf_("%s: the code at RVA 0x%X is not the known one - off, they get the camera's motion", who, k[i].place);
            return 0;
        }
    return 1;
}
