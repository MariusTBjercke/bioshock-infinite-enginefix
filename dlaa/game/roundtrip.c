// One session is a helper process, four shared textures and two fences.
//
//   IDLE -> STARTING -> READY -> CLOSING -> IDLE, or switched off
//
// Starting and closing may take seconds and happen on a thread of ours. The game's drawing thread
// does nothing then but look at the state. Only a READY session belongs to the drawing thread, and
// only with g_lock held; our thread holds the lock for a moment to change the state.
//
// A frame that goes wrong leaves the game's picture as it was, because the only thing ever written
// to it is one whole copy, after the helper said that its work is finished. After any trouble the
// whole session is thrown away. The helper may still be writing to its output then: nobody reads
// that texture again, the next session has new textures and new fences.

#include "roundtrip.h"
#include "helper_client.h"
#include "picture_compare.h"
#include "trace.h"
#include <d3d11_4.h>
#include <stdlib.h>
#include <string.h>

enum { IDLE, STARTING, READY, CLOSING };

typedef struct {
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11DeviceContext4* context4;
    UINT width, height;
    helper helper;
    ID3D11Texture2D* slot[DSF_DLSS5_SLOT_COUNT];   // shared with the helper; no mask
    ID3D11Fence *in, *out;
    UINT64 frame;                                  // the last number sent
} session;

// Waiting times in steps of 0.05 ms, so that the median needs no list.
#define STEPS 4000
typedef struct {
    UINT frames, step[STEPS + 1];
    double worst, helper_gpu;
} timing;

static CRITICAL_SECTION g_lock;
static HANDLE g_wake;
static volatile LONG g_enabled, g_on, g_state, g_compare;
static session g_s;
static const char* g_why;           // the reason for CLOSING
static int g_closeKind;
static ULONGLONG g_notBefore;       // no new session before this GetTickCount64
static int g_failures, g_threadStarted, g_keyDown, g_helloed;
static UINT g_left, g_timeouts;     // frames left alone after a failure, for the summary
static UINT g_freeMb;
static timing g_time;
static volatile DWORD g_helperPid;

// How a session ends: try again after a pause (a limited number of times), start anew at once
// because the game changed something, or stay off until the key is pressed.
enum { AGAIN, CHANGED, OFF };
#define MOST_FAILURES 3

static const char k_low_memory[] = "too little address space is free";
static const char k_resized[] = "the picture has a new size";
static const char k_switched[] = "switched off";

// ---- reasons ------------------------------------------------------------

void roundtrip_note(const char* why)
{
    static const char* seen[64];
    static int count;
    int i;
    EnterCriticalSection(&g_lock);
    for (i = 0; i < count && strcmp(seen[i], why); i++) { }
    if (i == count) {
        if (count < 64) seen[count++] = why;
        logf_("roundtrip: %s", why);
    }
    LeaveCriticalSection(&g_lock);
}

// With the lock held.
static void leave(const char* why, int kind)
{
    if (g_state != READY && g_state != STARTING) return;
    g_why = why;
    g_closeKind = kind;
    g_state = CLOSING;
    SetEvent(g_wake);
}

// ---- opening and closing a session (our thread) -------------------------

static ID3D11Texture2D* shared_texture(session* s, DXGI_FORMAT format, UINT bind, uint64_t* handle)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    ID3D11Texture2D* t = NULL;
    IDXGIResource1* r;
    HANDLE h = NULL;
    d.Width = s->width; d.Height = s->height;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = format;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | bind;
    d.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
    if (FAILED(ID3D11Device_CreateTexture2D(s->device, &d, NULL, &t))) return NULL;
    if (SUCCEEDED(ID3D11Texture2D_QueryInterface(t, &IID_IDXGIResource1, (void**)&r))) {
        IDXGIResource1_CreateSharedHandle(r, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &h);
        IDXGIResource1_Release(r);
    }
    *handle = (uintptr_t)h;
    if (!h) { ID3D11Texture2D_Release(t); return NULL; }
    return t;
}

static int adapter_of(ID3D11Device* device, LUID* luid)
{
    IDXGIDevice* dxgi;
    IDXGIAdapter* adapter;
    DXGI_ADAPTER_DESC d = { 0 };
    if (FAILED(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void**)&dxgi))) return 0;
    if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter))) {
        IDXGIAdapter_GetDesc(adapter, &d);
        IDXGIAdapter_Release(adapter);
    }
    IDXGIDevice_Release(dxgi);
    *luid = d.AdapterLuid;
    return luid->LowPart || luid->HighPart;   // 0,0 would mean "any card" to the helper
}

static const char* configure(session* s)
{
    static const DXGI_FORMAT format[] = { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                          DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16G16_FLOAT };
    DsfDlss5Configure c = { 0 };
    DsfDlss5ConfigureAck a = { 0 };
    ID3D11Device5* device5;
    const char* why = NULL;
    int i, made = 1, opened;
    c.width = s->width;
    c.height = s->height;
    c.flags = DSF_DLSS5_CONFIG_CLIENT_CREATES;
    c.feature = DSF_DLSS5_FEATURE_DLAA;
    for (i = 0; made && i < DSF_DLSS5_SLOT_MASK; i++) {
        c.formats[i] = format[i];
        s->slot[i] = shared_texture(s, format[i], i == DSF_DLSS5_SLOT_OUTPUT ? D3D11_BIND_UNORDERED_ACCESS :
                                    i == DSF_DLSS5_SLOT_MOTION ? D3D11_BIND_RENDER_TARGET : 0, &c.textures[i]);
        made = s->slot[i] != NULL;
    }
    if (made) why = helper_ask(&s->helper, DSF_DLSS5_MSG_CONFIGURE, &c, sizeof c, DSF_DLSS5_MSG_CONFIGURE_ACK, &a, sizeof a, 15000);
    // The helper has its own handles now.
    for (i = 0; i < DSF_DLSS5_SLOT_COUNT; i++) if (c.textures[i]) CloseHandle((HANDLE)(uintptr_t)c.textures[i]);
    if (!made) return "the shared textures cannot be made";
    if (why) return why;
    if (a.status != DSF_DLSS5_OK) {
        a.message[sizeof a.message - 1] = 0;
        logf_("helper: refused the textures, status %d, %s", a.status, a.message);
        return "the helper refused the textures";
    }
    opened = SUCCEEDED(ID3D11Device_QueryInterface(s->device, &IID_ID3D11Device5, (void**)&device5));
    if (opened) {
        opened = SUCCEEDED(ID3D11Device5_OpenSharedFence(device5, (HANDLE)(uintptr_t)a.fence_in, &IID_ID3D11Fence, (void**)&s->in)) &&
                 SUCCEEDED(ID3D11Device5_OpenSharedFence(device5, (HANDLE)(uintptr_t)a.fence_out, &IID_ID3D11Fence, (void**)&s->out));
        ID3D11Device5_Release(device5);
    }
    CloseHandle((HANDLE)(uintptr_t)a.fence_in);
    CloseHandle((HANDLE)(uintptr_t)a.fence_out);
    return opened ? NULL : "the shared fences cannot be opened";
}

static const char* open_session(session* s, int* kind)
{
    DsfDlss5Hello hello = { 0 };
    DsfDlss5HelloAck ack = { 0 };
    LUID luid;
    UINT largest;
    const char* why;
    double t = now_ms();

    *kind = OFF;
    if (!helper_installed()) return "the helper is not there (" HELPER_FOLDER "\\" HELPER_EXE " next to this plugin)";
    if (ID3D11Device_GetCreationFlags(s->device) & D3D11_CREATE_DEVICE_SINGLETHREADED)
        return "the game's device allows only one thread";
    if (FAILED(ID3D11DeviceContext_QueryInterface(s->context, &IID_ID3D11DeviceContext4, (void**)&s->context4)))
        return "this version of Windows or of the driver has no shared fences";
    if (!adapter_of(s->device, &luid)) return "the graphics card of the game is not known";
    address_space(&g_freeMb, &largest);
    if ((int)g_freeMb < g_cfg.rt_min_free_mb) {
        logf_("roundtrip: %u MB of address space free, min_free_mb=%d", g_freeMb, g_cfg.rt_min_free_mb);
        return k_low_memory;
    }

    *kind = AGAIN;
    why = helper_start(&s->helper, "--copy-only");
    g_helperPid = s->helper.pid;
    if (why) return why;
    hello.client_pid = GetCurrentProcessId();
    hello.client_api = DSF_DLSS5_API_D3D11;
    hello.adapter_luid_low = luid.LowPart;
    hello.adapter_luid_high = luid.HighPart;
    why = helper_ask(&s->helper, DSF_DLSS5_MSG_HELLO, &hello, sizeof hello, DSF_DLSS5_MSG_HELLO_ACK, &ack, sizeof ack, 30000);
    if (why) return why;
    ack.message[sizeof ack.message - 1] = 0;
    if (!g_helloed || ack.status != DSF_DLSS5_OK) logf_("helper: status %d, %s", ack.status, ack.message);
    g_helloed = 1;
    if (ack.status != DSF_DLSS5_OK || !(ack.features & DSF_DLSS5_FEATURE_BIT(DSF_DLSS5_FEATURE_DLAA)))
        return "the helper cannot work on this machine";
    why = configure(s);
    if (why) return why;
    logf_("roundtrip: ready, %ux%u, colour and result R16G16B16A16_FLOAT, depth R32_FLOAT, %.0f ms after the start, "
          "%u MB of address space free", s->width, s->height, now_ms() - t, g_freeMb);
    return NULL;
}

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)

static void close_session(session* s)
{
    int i;
    helper_stop(&s->helper);
    g_helperPid = 0;
    for (i = 0; i < DSF_DLSS5_SLOT_COUNT; i++) DROP(s->slot[i]);
    DROP(s->in);
    DROP(s->out);
    DROP(s->context4);
    DROP(s->context);
    DROP(s->device);
    memset(s, 0, sizeof *s);
}

// ---- numbers for the log ------------------------------------------------

static double part_below(const timing* t, double part)
{
    UINT n = 0, i;
    for (i = 0; i < STEPS; i++) if ((n += t->step[i]) > part * t->frames) break;
    return (i + 0.5) * 0.05;
}

static void summary(void)
{
    static timing t;   // too large for the stack; only our thread comes here
    UINT left, timeouts;
    EnterCriticalSection(&g_lock);
    t = g_time;
    memset(&g_time, 0, sizeof g_time);
    left = g_left;
    timeouts = g_timeouts;
    LeaveCriticalSection(&g_lock);
    if (!t.frames) return;
    logf_("roundtrip: %u frames, wait median %.2f ms, 99%% below %.2f ms, worst %.2f ms; the helper's own work %.2f ms; "
          "%u timeouts and %u failures so far, %u MB of address space free", t.frames, part_below(&t, 0.5),
          part_below(&t, 0.99), t.worst, t.helper_gpu / t.frames, timeouts, left, g_freeMb);
}

// ---- our thread ---------------------------------------------------------

static void open_now(void)
{
    const char* why;
    int kind = AGAIN;
    __try { why = open_session(&g_s, &kind); }
    __except (EXCEPTION_EXECUTE_HANDLER) { why = "an exception while starting"; kind = OFF; }
    EnterCriticalSection(&g_lock);
    if (g_state == STARTING) {
        if (why) leave(why, kind);
        else g_state = READY;
    }
    LeaveCriticalSection(&g_lock);
}

static void close_now(void)
{
    __try { close_session(&g_s); }
    __except (EXCEPTION_EXECUTE_HANDLER) { memset(&g_s, 0, sizeof g_s); g_closeKind = OFF; }
    summary();
    EnterCriticalSection(&g_lock);
    roundtrip_note(g_why);
    g_notBefore = GetTickCount64() + (g_closeKind == CHANGED ? 500 : g_cfg.rt_retry_seconds * 1000);
    if (g_closeKind == AGAIN && ++g_failures > MOST_FAILURES) g_closeKind = OFF;
    if (g_closeKind == OFF && g_on) {
        g_on = 0;
        logf_("roundtrip: off, the game draws as always (key 0x%02X tries again)", g_cfg.rt_key);
    }
    g_state = IDLE;
    LeaveCriticalSection(&g_lock);
}

static DWORD WINAPI session_thread(LPVOID unused)
{
    ULONGLONG memory_at = 0, summary_at = GetTickCount64() + 10000;
    UINT largest;
    (void)unused;
    for (;;) {
        ULONGLONG now;
        WaitForSingleObject(g_wake, 1000);
        if (g_state == STARTING) open_now();
        if (g_state == CLOSING) close_now();
        if (g_state != READY) continue;
        now = GetTickCount64();
        if (now >= memory_at) {
            memory_at = now + 5000;
            address_space(&g_freeMb, &largest);
            if ((int)g_freeMb < g_cfg.rt_min_free_mb) {
                EnterCriticalSection(&g_lock);
                leave(k_low_memory, OFF);
                LeaveCriticalSection(&g_lock);
                SetEvent(g_wake);
            }
        }
        if (now >= summary_at) {
            summary_at = now + 60000;
            summary();
        }
    }
}

// ---- the drawing thread -------------------------------------------------

static void ask_for_session(const scene_inputs* in)
{
    HANDLE h;
    if (!g_threadStarted) {
        h = CreateThread(NULL, 1 << 18, session_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
        if (!h) { roundtrip_note("no thread for the helper"); g_on = 0; return; }
        CloseHandle(h);
        g_threadStarted = 1;
    }
    g_s.device = in->device;
    g_s.context = in->context;
    ID3D11Device_AddRef(g_s.device);
    ID3D11DeviceContext_AddRef(g_s.context);
    g_s.width = in->width;
    g_s.height = in->height;
    g_state = STARTING;
    SetEvent(g_wake);
}

static void count_time(double ms, float gpu_ms)
{
    int step = (int)(ms * 20);
    g_time.frames++;
    g_time.step[step < STEPS ? step : STEPS]++;
    if (ms > g_time.worst) g_time.worst = ms;
    if (gpu_ms > 0) g_time.helper_gpu += gpu_ms;
}

#define COPY(to, from) ID3D11DeviceContext_CopyResource(s->context, (ID3D11Resource*)(to), (ID3D11Resource*)(from))

// Returns why the picture was not replaced, or NULL. Uses only copies and the two fences, which
// change no state of the context. A texture may be bound for reading or drawing while it is copied.
static const char* send_frame(session* s, const scene_inputs* in)
{
    DsfDlss5Frame f = { 0 };
    DsfDlss5FrameAck a = { 0 };
    UINT64 reached;
    const char* why;
    double t, limit = g_cfg.rt_timeout_ms;
    UINT64 n = ++s->frame;

    COPY(s->slot[DSF_DLSS5_SLOT_COLOR], in->color);
    COPY(s->slot[DSF_DLSS5_SLOT_DEPTH], in->depth);
    // Motion vectors go here: slot DSF_DLSS5_SLOT_MOTION, with f.jitter, f.mv_scale and RESET.
    if (FAILED(ID3D11DeviceContext4_Signal(s->context4, s->in, n))) return "the fence cannot be signalled";
    ID3D11DeviceContext_Flush(s->context);

    f.frame = n;
    f.flags = DSF_DLSS5_FRAME_BYPASS | DSF_DLSS5_FRAME_GPU_TIME;
    f.feature = DSF_DLSS5_FEATURE_DLAA;
    f.mv_scale[0] = f.mv_scale[1] = 1;
    // The first frame of a session also pays for making the textures resident.
    if (n == 1 && limit < 500) limit = 500;
    t = now_ms();
    why = helper_ask(&s->helper, DSF_DLSS5_MSG_FRAME, &f, sizeof f, DSF_DLSS5_MSG_FRAME_ACK, &a, sizeof a, limit);
    t = now_ms() - t;
    if (why) {
        if (GetLastError() == WAIT_TIMEOUT) g_timeouts++;
        return why;
    }
    if (a.status != DSF_DLSS5_OK || a.frame != n) return "the helper could not do a frame";
    // Never wait for a fence that may not come: the answer says that it is there already. All
    // bits set means that the device is lost.
    reached = ID3D11Fence_GetCompletedValue(s->out);
    if (reached < n || reached == ~0ull) return "the helper's fence is not where it should be";
    if (FAILED(ID3D11DeviceContext4_Wait(s->context4, s->out, n))) return "the fence cannot be waited for";
    COPY(in->color, s->slot[DSF_DLSS5_SLOT_OUTPUT]);
    count_time(t, a.gpu_ms);
    if (n == 1) logf_("roundtrip: the first frame came back after %.2f ms", t);
    return NULL;
}

static ID3D11Texture2D* keep_copy(session* s, ID3D11Texture2D* of)
{
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D* t = NULL;
    ID3D11Texture2D_GetDesc(of, &d);
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags = 0;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(s->device, &d, NULL, &t))) COPY(t, of);
    return t;
}

static void compare_one(session* s, const char* what, ID3D11Texture2D* a, ID3D11Texture2D* b)
{
    comparison c;
    if (!a || !pictures_compare(s->device, s->context, a, b, &c)) { logf_("compare: %s: not possible", what); return; }
    logf_("compare: %s: %u of %u pixels differ, largest difference %g", what, c.different, c.pixels, c.worst);
}

static const char* compared_frame(session* s, const scene_inputs* in)
{
    ID3D11Texture2D* before = keep_copy(s, in->color);
    const char* why = send_frame(s, in);
    if (why) logf_("compare: this frame did not come back");
    else {
        compare_one(s, "picture before and after", before, in->color);
        compare_one(s, "depth here and in the helper's texture", s->slot[DSF_DLSS5_SLOT_DEPTH], in->depth);
    }
    DROP(before);
    return why;
}

static void one_frame(session* s, const scene_inputs* in)
{
    ID3D11Predicate* predicate = NULL;
    BOOL value = FALSE;
    const char* why;
    if (in->device != s->device || in->context != s->context) { leave("the game has another device", CHANGED); return; }
    if (in->width != s->width || in->height != s->height) { leave(k_resized, CHANGED); return; }
    // Copies obey a predicate too: the game's picture would stay, but ours would be old.
    ID3D11DeviceContext_GetPredication(s->context, &predicate, &value);
    if (predicate) ID3D11DeviceContext_SetPredication(s->context, NULL, FALSE);
    if (g_compare && dlaa_trace_state() != 2) {   // not in a frame that is being traced
        g_compare = 0;
        why = compared_frame(s, in);
    }
    else why = send_frame(s, in);
    if (predicate) {
        ID3D11DeviceContext_SetPredication(s->context, predicate, value);
        ID3D11Predicate_Release(predicate);
    }
    if (why) {
        HRESULT hr = ID3D11Device_GetDeviceRemovedReason(s->device);
        g_left++;
        leave(hr == S_OK ? why : "the game's device is lost", hr == S_OK ? AGAIN : OFF);
    }
}

void roundtrip_frame(const scene_inputs* in)
{
    if (!roundtrip_wanted()) return;
    EnterCriticalSection(&g_lock);
    __try {
        if (g_state == IDLE) {
            if (GetTickCount64() >= g_notBefore) ask_for_session(in);
        }
        else if (g_state == READY) one_frame(&g_s, in);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { leave("an exception while drawing", OFF); }
    LeaveCriticalSection(&g_lock);
}

// ---- switches -----------------------------------------------------------

int roundtrip_enabled(void) { return g_enabled; }
int roundtrip_wanted(void) { return g_enabled && g_on; }

void roundtrip_enable(void)
{
    InitializeCriticalSection(&g_lock);
    g_wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    g_on = g_enabled = g_wake != NULL;
    logf_("roundtrip: on, copies only; key=0x%02X timeout_ms=%d min_free_mb=%d", g_cfg.rt_key, g_cfg.rt_timeout_ms,
          g_cfg.rt_min_free_mb);
}

void __cdecl dlaa_roundtrip_switch(int on)
{
    if (!g_enabled) return;
    EnterCriticalSection(&g_lock);
    g_on = on == 1;
    g_failures = 0;
    g_notBefore = 0;
    if (on == 2) leave(k_switched, OFF);
    logf_("roundtrip: switched %s", on == 1 ? "on" : "off");
    LeaveCriticalSection(&g_lock);
}

int __cdecl dlaa_roundtrip_state(void) { return g_state; }
DWORD __cdecl dlaa_roundtrip_helper(void) { return g_helperPid; }

void roundtrip_frame_end(void)
{
    int down;
    if (!g_enabled || !g_cfg.rt_key) return;
    down = (GetAsyncKeyState(g_cfg.rt_key) & 0x8000) != 0;
    if (down && !g_keyDown) {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        // The helper stays, so that on and off can be compared at once.
        if (pid == GetCurrentProcessId()) dlaa_roundtrip_switch(!g_on);
    }
    g_keyDown = down;
}

void roundtrip_resize(void)
{
    if (!g_enabled) return;
    EnterCriticalSection(&g_lock);
    leave(k_resized, CHANGED);
    LeaveCriticalSection(&g_lock);
}

void roundtrip_compare(void)
{
    if (!g_enabled) return;
    if (g_on && g_state == READY) g_compare = 1;
    else logf_("compare: the round trip is not running");
}
