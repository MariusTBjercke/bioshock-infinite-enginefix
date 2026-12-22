// Control of a trace: the key, the checks before it, begin and end, and the files that can wait
// (written by a thread of our own after the frame).
#include "trace.h"
#include "trace_internal.h"
#include "d3d_hooks.h"
#include "formats.h"
#include "shader_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

trace_info g_t;

static volatile LONG g_requested, g_writing;
static int g_keyDown;

typedef struct {
    char folder[MAX_PATH];
    capture_set constants;
    int count;
    struct { int record; char stage; } shader[1];
} late_work;

void __cdecl dlaa_trace_request(void) { g_requested = 1; }

int __cdecl dlaa_trace_state(void)
{
    return g_t.active ? 2 : g_requested ? 1 : g_writing ? 3 : 0;
}

// ---- after the frame ----------------------------------------------------

static void write_late(late_work* w)
{
    shader_names* names = (shader_names*)calloc((size_t)w->count + 1, sizeof *names);
    char shaders[MAX_PATH];
    int i, stripped = 0;
    if (!names) return;
    sprintf_s(shaders, MAX_PATH, "%s\\shaders", w->folder);
    CreateDirectoryA(shaders, NULL);
    for (i = 0; i < w->count; i++) {
        if (w->shader[i].record >= 0) shader_report(shaders, w->shader[i].record, &names[i]);
        if (!names[i].count) stripped++;
    }
    constants_write(w->folder, &w->constants, names);
    logf_("trace: %d shaders (%d have no constants or no names for them), %d constant buffer copies (%d left out)", w->count,
          stripped, w->constants.count, w->constants.skipped);
    logf_("trace: finished, %s", w->folder);
    for (i = 0; i < w->count; i++) free(names[i].v);
    free(names);
}

static DWORD WINAPI late_thread(LPVOID param)
{
    late_work* w = (late_work*)param;
    __try { write_late(w); }
    __except (EXCEPTION_EXECUTE_HANDLER) { logf_("trace: exception 0x%08lX while writing files", GetExceptionCode()); }
    free(w->constants.list);
    free(w->constants.data);
    free(w);
    InterlockedExchange(&g_writing, 0);
    return 0;
}

static void start_late(const capture_set* set)
{
    late_work* w = (late_work*)calloc(1, sizeof *w + (size_t)g_usedCount * sizeof w->shader[0]);
    HANDLE h = NULL;
    int i;
    if (w) {
        strcpy_s(w->folder, MAX_PATH, g_t.folder);
        w->constants = *set;
        w->count = g_usedCount;
        for (i = 0; i < g_usedCount; i++) { w->shader[i].record = g_used[i].record; w->shader[i].stage = g_used[i].stage; }
        g_writing = 1;
        h = CreateThread(NULL, 1 << 20, late_thread, w, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    }
    if (h) { CloseHandle(h); return; }
    g_writing = 0;
    logf_("trace: no thread for the shader files");
    free(set->list);
    free(set->data);
    free(w);
}

// ---- begin and end ------------------------------------------------------

// Free address space and the largest free block, in MB.
static void address_space(UINT* free_mb, UINT* largest_mb)
{
    MEMORY_BASIC_INFORMATION mbi;
    SYSTEM_INFO si;
    char* at = NULL;
    UINT64 sum = 0;
    SIZE_T largest = 0;
    GetSystemInfo(&si);
    while (at < (char*)si.lpMaximumApplicationAddress && VirtualQuery(at, &mbi, sizeof mbi)) {
        if (mbi.State == MEM_FREE) {
            sum += mbi.RegionSize;
            if (mbi.RegionSize > largest) largest = mbi.RegionSize;
        }
        if ((char*)mbi.BaseAddress + mbi.RegionSize <= at) break;
        at = (char*)mbi.BaseAddress + mbi.RegionSize;
    }
    *free_mb = (UINT)(sum >> 20);
    *largest_mb = (UINT)(largest >> 20);
}

static int make_folder(void)
{
    SYSTEMTIME st;
    char path[MAX_PATH];
    int i;
    GetLocalTime(&st);
    if (sprintf_s(path, MAX_PATH, "%s\\dlaa-trace", g_dir) < 0 || strlen(path) > MAX_PATH - 80) return 0;
    CreateDirectoryA(path, NULL);
    for (i = 0; i < 10; i++) {
        sprintf_s(g_t.folder, MAX_PATH, "%s\\%04d-%02d-%02d_%02d-%02d-%02d", path, st.wYear, st.wMonth, st.wDay,
                  st.wHour, st.wMinute, st.wSecond);
        if (i) sprintf_s(g_t.folder + strlen(g_t.folder), 8, "_%d", i + 1);
        if (CreateDirectoryA(g_t.folder, NULL)) {
            if (g_cfg.pictures) {
                sprintf_s(path, MAX_PATH, "%s\\pictures", g_t.folder);
                CreateDirectoryA(path, NULL);
            }
            return 1;
        }
    }
    return 0;
}

static void release_all(void)
{
    text_close(&g_t.full);
    text_close(&g_t.summary);
    resources_release();
    if (g_t.ctx) ID3D11DeviceContext1_Release(g_t.ctx);
    if (g_t.device) ID3D11Device_Release(g_t.device);
    g_t.ctx = NULL;
    g_t.device = NULL;
}

static void header(UINT free_mb, UINT largest_mb)
{
    IDXGIDevice* dxgi;
    IDXGIAdapter* adapter;
    DXGI_ADAPTER_DESC ad = { 0 };
    text_file* t = &g_t.summary;
    if (SUCCEEDED(ID3D11Device_QueryInterface(g_t.device, &IID_IDXGIDevice, (void**)&dxgi))) {
        if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter))) {
            IDXGIAdapter_GetDesc(adapter, &ad);
            IDXGIAdapter_Release(adapter);
        }
        IDXGIDevice_Release(dxgi);
    }
    text_printf(t, "Back buffer %ux%u, %ls, feature level %X, device flags %X, deferred contexts made so far: %d\n"
                   "Free address space %u MB, largest block %u MB. %d shaders known.\n"
                   "One line per pass; details in frame.txt (same # numbers), resources.txt, shaders.txt, constants.txt.\n\n",
                g_t.width, g_t.height, ad.Description, ID3D11Device_GetFeatureLevel(g_t.device),
                ID3D11Device_GetCreationFlags(g_t.device), d3d_deferred_contexts(), free_mb, largest_mb, shaders_count());
}

static void begin(IDXGISwapChain* swap)
{
    UINT free_mb, largest_mb;
    char path[MAX_PATH];
    ID3D11DeviceContext* ctx = NULL;
    ID3D11DeviceContext1* ctx1 = NULL;
    ID3D11Texture2D* bb = NULL;
    resource* r;

    address_space(&free_mb, &largest_mb);
    if ((int)free_mb < g_cfg.min_free_mb || largest_mb < 32) {
        logf_("trace: refused, only %u MB of address space free (largest block %u MB, min_free_mb=%d)", free_mb,
              largest_mb, g_cfg.min_free_mb);
        return;
    }
    memset(&g_t, 0, sizeof g_t);
    if (FAILED(IDXGISwapChain_GetDevice(swap, &IID_ID3D11Device, (void**)&g_t.device))) {
        logf_("trace: this swap chain is not Direct3D 11");
        return;
    }
    ID3D11Device_GetImmediateContext(g_t.device, &ctx);
    g_t.ctx = (ID3D11DeviceContext1*)ctx;
    if (SUCCEEDED(ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void**)&ctx1))) {
        g_t.has1 = (void*)ctx1 == (void*)ctx;
        ID3D11DeviceContext1_Release(ctx1);
    }
    g_t.swap = swap;
    g_t.thread = GetCurrentThreadId();
    g_t.frames = g_cfg.frames;
    if (!make_folder()) {
        logf_("trace: cannot make a folder under %s\\dlaa-trace (%lu)", g_dir, GetLastError());
        release_all();
        return;
    }
    sprintf_s(path, MAX_PATH, "%s\\frame.txt", g_t.folder);
    if (text_open(&g_t.full, path)) sprintf_s(path, MAX_PATH, "%s\\summary.txt", g_t.folder);
    if (!g_t.full.buffer || !text_open(&g_t.summary, path)) {
        logf_("trace: cannot write %s", path);
        release_all();
        return;
    }
    if (!context_hook()) {
        logf_("trace: cannot hook the context");
        release_all();
        return;
    }
    IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void**)&bb);
    g_t.back_buffer = resource_of(bb);
    r = resource_get(g_t.back_buffer);
    if (r) { r->back_buffer = 1; g_t.width = r->width; g_t.height = r->height; }
    if (bb) ID3D11Texture2D_Release(bb);
    header(free_mb, largest_mb);
    constants_begin();
    pictures_begin();
    record_begin();
    g_t.active = 1;
}

// The hooks go first, so nothing below is seen by them.
static void end(const char* aborted)
{
    capture_set set = { 0 };
    int slot = shadow_changed_slot(&g_shadow);
    g_t.active = 0;
    context_unhook();
    constants_end(&set);
    pictures_end();
    if (aborted) {
        text_printf(&g_t.summary, "\nGIVEN UP: %s\n", aborted);
        logf_("trace: given up, %s", aborted);
    }
    if (g_t.other_thread) text_printf(&g_t.summary, "\n%ld calls came from other threads and are not listed.\n", g_t.other_thread);
    if (g_t.command_lists) text_printf(&g_t.summary, "\n%u command lists from deferred contexts were run; their draws are not listed.\n", g_t.command_lists);
    if (slot >= 0) text_printf(&g_t.summary, "\nSlot %d of the function table was changed by another program during the trace.\n", slot);
    record_end();
    resources_write();
    logf_("trace: %u events in %d frame(s)", g_t.event, g_t.frame);
    start_late(&set);
    release_all();
}

static void guarded_end(const char* aborted)
{
    __try { end(aborted); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        logf_("trace: exception 0x%08lX at the end", GetExceptionCode());
        g_t.active = 0;
    }
}

void trace_abort(const char* why)
{
    if (g_t.ctx) guarded_end(why);
}

void trace_before_present(IDXGISwapChain* swap, UINT flags)
{
    if (!g_t.ctx || (flags & DXGI_PRESENT_TEST)) return;
    if (g_t.faulted) { guarded_end("an exception"); return; }
    if (swap != g_t.swap || GetCurrentThreadId() != g_t.thread) return;
    g_t.busy = 1;
    __try {
        record_frame_end();
        g_t.frame++;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_t.faulted = 1; }
    g_t.busy = 0;
    if (g_t.faulted) guarded_end("an exception");
    else if (g_t.frame >= g_t.frames) guarded_end(NULL);
}

static void poll_key(void)
{
    int down = g_cfg.key && (GetAsyncKeyState(g_cfg.key) & 0x8000) != 0;
    if (down && !g_keyDown) {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid == GetCurrentProcessId()) g_requested = 1;
    }
    g_keyDown = down;
}

void trace_after_present(IDXGISwapChain* swap, UINT flags)
{
    poll_key();
    if (!g_requested || g_t.ctx || g_writing || (flags & DXGI_PRESENT_TEST)) return;
    g_requested = 0;
    logf_("trace: asked for");
    __try { begin(swap); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        logf_("trace: exception 0x%08lX at the start", GetExceptionCode());
        g_t.active = 0;
        g_t.faulted = 1;
    }
}
