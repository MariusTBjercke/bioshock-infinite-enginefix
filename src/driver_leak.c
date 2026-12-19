// Keeps NVIDIA's nvppe.dll out of the game.
//
// The 32-bit Direct3D 11 driver loads nvppe.dll. With some settings in the game's driver profile
// it makes one command list object in it for every frame and never frees it: about 460 bytes a
// frame, 315 MB in under three hours at 71 frames a second. The driver treats the file as
// optional, so the fix lets the load fail. docs/fixes/driver-leak.md

#include <wchar.h>
#include "enginefix.h"

#define NOT_FOUND ((LONG)0xC0000034)   // STATUS_OBJECT_NAME_NOT_FOUND

typedef struct { USHORT length, capacity; wchar_t* text; } ustring;
typedef struct { ULONG size; HANDLE root; ustring* name; ULONG flags; void *security, *quality; } attributes;
typedef LONG (NTAPI *open_file_t)(HANDLE* file, ACCESS_MASK access, attributes* oa, void* io,
                                  ULONG share, ULONG options);

static open_file_t g_open;
static volatile LONG g_refused;

static LONG NTAPI hk_open(HANDLE* file, ACCESS_MASK access, attributes* oa, void* io, ULONG share,
                          ULONG options)
{
    static const wchar_t name[] = L"\\nvppe.dll";
    const size_t n = sizeof name / sizeof name[0] - 1;
    if (oa && oa->name && oa->name->text && oa->name->length / 2u >= n &&
        _wcsnicmp(oa->name->text + oa->name->length / 2u - n, name, n) == 0) {
        InterlockedIncrement(&g_refused);
        return NOT_FOUND;
    }
    return g_open(file, access, oa, io, share, options);
}

void driver_leak_install(void)
{
    if (GetModuleHandleA("nvppe.dll")) {
        logf_("fix: driver leak: nvppe.dll is already loaded, left alone");
        return;
    }
    g_open = (open_file_t)hook_syscall("NtOpenFile", (void*)hk_open);
    if (g_open) logf_("fix: driver leak: nvppe.dll is kept out");
}

void driver_leak_tick(void)
{
    static LONG logged;
    if (g_refused && !logged) {
        logged = 1;
        logf_("fix: driver leak: the driver asked for nvppe.dll and did not get it");
    }
}
