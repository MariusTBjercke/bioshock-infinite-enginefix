// Keeps replaced menu pictures at the size the menu was drawn for.
//
// A menu picture loaded by name (img://) becomes a picture object whose width and height come
// from the texture. The game passes SizeX and SizeY, the pixels in the file. A texture has
// OriginalSizeX and OriginalSizeY next to them, the same values in the game's own files. A
// texture pack with twice the pixels then gives a picture twice as large on screen. The fix
// makes the two reads take the original size. docs/fixes/ui-images.md

#include <string.h>
#include "enginefix.h"

#define RVA_IMAGE_SIZE 0x607C5D   // push 0; push [esi+54h]; push [esi+50h]; push 0

static const BYTE k_old[] = { 0x6A, 0x00, 0xFF, 0x76, 0x54, 0xFF, 0x76, 0x50, 0x6A, 0x00 };
static const BYTE k_new[] = { 0x6A, 0x00, 0xFF, 0x76, 0x5C, 0xFF, 0x76, 0x58, 0x6A, 0x00 };

void ui_images_install(void)
{
    BYTE* p = (BYTE*)(g_base + RVA_IMAGE_SIZE);
    DWORD old;
    if (memcmp(p, k_old, sizeof k_old) != 0) {
        logf_("fix: menu image size: the code at RVA 0x%X is not as expected, left alone", RVA_IMAGE_SIZE);
        return;
    }
    if (!VirtualProtect(p, sizeof k_new, PAGE_EXECUTE_READWRITE, &old)) {
        logf_("fix: menu image size: cannot write (%lu)", GetLastError());
        return;
    }
    memcpy(p, k_new, sizeof k_new);
    VirtualProtect(p, sizeof k_new, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, sizeof k_new);
    logf_("fix: menu image size: original size used, RVA 0x%X", RVA_IMAGE_SIZE);
}
