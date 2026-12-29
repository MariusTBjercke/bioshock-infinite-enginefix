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
//
// With DLAA the picture is drawn with a jitter (camera.c), but only while frames come back: as soon as
// one does not, or the key switches it off, new views are made without. The one or two that are on
// their way with jitter still go through the helper after switching off.

#include "roundtrip.h"
#include "camera.h"
#include "characters.h"
#include "things.h"
#include "helper_client.h"
#include "motion_pass.h"
#include "picture_compare.h"
#include "small_scene.h"
#include "pixel_size.h"
#include "configurator.h"
#include "shaft_dust.h"
#include "tear_static.h"
#include "texture_bias.h"
#include "trace.h"
#include <d3d11_4.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { IDLE, STARTING, READY, CLOSING };

typedef struct {
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11DeviceContext4* context4;
    int mode;
    UINT width, height;                            // of the scene
    UINT full_width, full_height;                  // of the picture; the same with DLAA
    helper helper;
    ID3D11Texture2D* slot[DSF_DLSS5_SLOT_COUNT];   // shared with the helper; no mask
    ID3D11Fence *in, *out;
    UINT64 frame;                                  // the last number sent
    ID3D11RenderTargetView* motion;                // of the motion slot; with show_motion of the colour slot
    ID3D11ShaderResourceView* result;              // of the output slot, only when a small scene is just copied
    motion_pass pass;
} session;

// Times in steps of 0.05 ms, so that the median needs no list.
#define STEPS 4000
typedef struct {
    UINT frames, step[STEPS + 1];
    double worst;
} timing;

static CRITICAL_SECTION g_lock, g_noteLock;   // the second one is never held for long
static HANDLE g_wake;
static volatile LONG g_enabled, g_on, g_state, g_compare;
static session g_s;
static const char* g_why;           // the reason for CLOSING
static int g_closeKind;
static ULONGLONG g_notBefore;       // no new session before this GetTickCount64
static int g_failures, g_threadStarted, g_helloed;
static UINT g_left, g_timeouts;     // frames left alone after a failure, for the summary
static UINT g_freeMb;
static struct { timing wait, off, on; double helper_gpu; UINT resets, lost, no_stencil, stretched; } g_time;   // off, on: whole frames
static volatile DWORD g_helperPid;

// Only the drawing thread:
static camera g_before;              // of the last picture the helper's history has
static ULONGLONG g_beforeAt;         // 0: there is none
static int g_cameBack;               // this frame did
static volatile LONG g_drain;        // frames that may still have jitter after switching off
static int g_trust;                  // sinks when frames come without a known camera
static DsfDlss5Frame g_last;
static UINT g_backCount;
static float g_exposure;
static double g_waited, g_helperMs;  // of the last frame that came back
static const char* volatile g_gaveUp;   // why, NULL when it was the key
static UINT g_small[2];              // the size small views got last
static const char* volatile g_noSmall;  // why not any more, until somebody switches
static int g_planned;                // this frame asked for small views

// How a session ends: try again after a pause (a limited number of times), start anew at once
// because the game changed something, or stay off until the key is pressed.
enum { AGAIN, CHANGED, OFF };
#define MOST_FAILURES 3
#define GOOD_FRAMES 600           // after so many frames of a session, earlier failures do not count any more

static const char k_low_memory[] = "too little address space is free";
static const char k_resized[] = "the picture has a new size";
static const char k_switched[] = "switched off";

// ---- reasons ------------------------------------------------------------

void roundtrip_note(const char* why)
{
    static const char* seen[64];
    static int count;
    int i;
    EnterCriticalSection(&g_noteLock);
    for (i = 0; i < count && strcmp(seen[i], why); i++) { }
    if (i == count) {
        if (count < 64) seen[count++] = why;
        logf_("roundtrip: %s", why);
    }
    LeaveCriticalSection(&g_noteLock);
}

// The next picture starts without the last one.
static void forget(const char* why)
{
    // Some times for each reason, so that a common one does not hide the others. The reasons are texts in the code.
    static struct { const char* why; int told; } k[16];
    int i;
    for (i = 0; g_beforeAt && i < 16; i++) {
        if (!k[i].why) k[i].why = why;
        if (k[i].why != why) continue;
        if (k[i].told++ < 8) logf_("roundtrip: history dropped: %s", why);
        break;
    }
    g_beforeAt = 0;
    characters_forget();
    things_forget();
}

// With the lock held.
static void leave(const char* why, int kind)
{
    if (g_state != READY && g_state != STARTING) return;
    g_why = why;
    g_closeKind = kind;
    g_state = CLOSING;
    camera_jitter(0);
    camera_scene(0, 0);
    SetEvent(g_wake);
}

// ---- opening and closing a session (our thread) -------------------------

// NVIDIA's defaults in nvsdk_ngx_defs.h: K for DLAA, Quality and Balanced, M for Performance.
static int model_for(int mode) { return g_cfg.preset ? g_cfg.preset : mode == MODES - 1 ? 13 : 11; }

static ID3D11Texture2D* shared_texture(session* s, UINT width, UINT height, DXGI_FORMAT format, UINT bind, uint64_t* handle)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    ID3D11Texture2D* t = NULL;
    IDXGIResource1* r;
    HANDLE h = NULL;
    d.Width = width; d.Height = height;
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
    if (s->mode) {
        c.output_width = s->full_width;
        c.output_height = s->full_height;
        c.quality = MODES - 1 - s->mode;      // NVIDIA's numbers: 0 Performance, 1 Balanced, 2 Quality
    }
    c.flags = DSF_DLSS5_CONFIG_CLIENT_CREATES;
    c.feature = DSF_DLSS5_FEATURE_DLAA;
    c.preset = model_for(s->mode);
    for (i = 0; made && i < DSF_DLSS5_SLOT_MASK; i++) {
        c.formats[i] = format[i];
        int out = i == DSF_DLSS5_SLOT_OUTPUT;
        s->slot[i] = shared_texture(s, out ? s->full_width : s->width, out ? s->full_height : s->height, format[i], i == DSF_DLSS5_SLOT_OUTPUT ? D3D11_BIND_UNORDERED_ACCESS :
                                    i == DSF_DLSS5_SLOT_MOTION || (i == DSF_DLSS5_SLOT_COLOR && g_cfg.show_motion) ?
                                    D3D11_BIND_RENDER_TARGET : 0, &c.textures[i]);
        made = s->slot[i] != NULL;
    }
    if (made && g_cfg.camera)
        made = motion_open(&s->pass, s->device) &&
               SUCCEEDED(ID3D11Device_CreateRenderTargetView(s->device, (ID3D11Resource*)
                         s->slot[g_cfg.show_motion ? DSF_DLSS5_SLOT_COLOR : DSF_DLSS5_SLOT_MOTION], NULL, &s->motion));
    if (made && s->mode && !g_cfg.runtime)   // copies only: the corner of the result is stretched
        made = SUCCEEDED(ID3D11Device_CreateShaderResourceView(s->device, (ID3D11Resource*)s->slot[DSF_DLSS5_SLOT_OUTPUT], NULL, &s->result));
    if (made) why = helper_ask(&s->helper, DSF_DLSS5_MSG_CONFIGURE, &c, sizeof c, DSF_DLSS5_MSG_CONFIGURE_ACK, &a, sizeof a, 15000);
    // The helper has its own handles now.
    for (i = 0; i < DSF_DLSS5_SLOT_COUNT; i++) if (c.textures[i]) CloseHandle((HANDLE)(uintptr_t)c.textures[i]);
    if (made && g_cfg.characters && !characters_open(s->device)) roundtrip_note("the shaders for characters cannot be made, they get the camera's motion");
    if (made && g_cfg.things && !things_open(s->device)) { things_close(); roundtrip_note("the shaders for moving things cannot be made, they get the camera's motion"); }
    if (!made) return "the shared textures or shaders cannot be made";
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
    if (g_cfg.runtime && !helper_has_runtime()) return "NVIDIA's nvngx_dlss.dll is missing: run install-dlss.cmd in the " HELPER_FOLDER " folder";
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
    why = helper_start(&s->helper, g_cfg.runtime ? "" : "--copy-only");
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
    if (ack.status != DSF_DLSS5_OK || !(ack.features & DSF_DLSS5_FEATURE_BIT(DSF_DLSS5_FEATURE_DLAA))) {
        if (ack.status != DSF_DLSS5_ERR_DEVICE) *kind = OFF;   // the next try would say the same
        return "DLSS does not start: it needs an RTX card, a recent driver and the right nvngx_dlss.dll";
    }
    why = configure(s);
    if (why) return why;
    logf_("roundtrip: ready, %ux%u, colour and result R16G16B16A16_FLOAT, depth R32_FLOAT, %.0f ms after the start, "
          "%u MB of address space free", s->width, s->height, now_ms() - t, g_freeMb);
    if (g_cfg.camera) logf_("dlaa: %s with model %c%s", roundtrip_mode_name(s->mode), 'A' + model_for(s->mode) - 1, g_cfg.preset ? "" : " (auto)");
    if (s->mode) logf_("small scene: %s, %ux%u for %ux%u", roundtrip_mode_name(s->mode), s->width, s->height, s->full_width, s->full_height);
    return NULL;
}

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)

static void close_session(session* s)
{
    int i;
    helper_stop(&s->helper);
    g_helperPid = 0;
    motion_close(&s->pass);
    characters_close();
    things_close();
    DROP(s->motion);
    DROP(s->result);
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
    static struct { timing wait, off, on; double helper_gpu; UINT resets, lost, no_stencil, stretched; } t;   // only our thread comes here
    UINT left, timeouts, tears, shafts;
    EnterCriticalSection(&g_lock);
    memcpy(&t, &g_time, sizeof t);
    memset(&g_time, 0, sizeof g_time);
    left = g_left;
    timeouts = g_timeouts;
    LeaveCriticalSection(&g_lock);
    tears = tear_counted();
    if (tears) logf_("tears: %u things with static", tears);
    shafts = dust_counted();
    if (shafts) logf_("dust: %u light shafts", shafts);
    if (t.wait.frames)
        logf_("roundtrip: %u frames, wait median %.2f ms, 99%% below %.2f ms, worst %.2f ms; the helper's own work %.2f ms; "
              "%u timeouts and %u failures so far, %u MB of address space free", t.wait.frames, part_below(&t.wait, 0.5),
              part_below(&t.wait, 0.99), t.wait.worst, t.helper_gpu / t.wait.frames, timeouts, left, g_freeMb);
    if (t.wait.frames && g_cfg.camera)
        logf_("roundtrip: history dropped %u times, %u frames without a known camera, %u without the weapon's stencil", t.resets, t.lost, t.no_stencil);
    if (t.stretched && !g_cfg.small_scene) logf_("small scene: %u frames were only stretched, without DLSS", t.stretched);
    if (g_cfg.things) {
        things_count n;
        things_counted(&n);
        if (n.frames && n.seen)
            logf_("things: %.0f rigid ones a frame, %.1f moved, %.1f with motion of their own on %.0f pixels (%u unclear, %u too many in all); "
                  "%.2f ms of the game's thread and %.2f ms of the card a frame, %u KB", (double)n.seen / n.frames, (double)n.moved / n.frames, (double)n.drawn / n.frames,
                  n.pixels / max(n.pixel_frames, 1), n.unclear, n.full, n.cpu_ms / n.frames, n.gpu_ms / max(n.gpu_frames, 1), n.kb);
    }
    if (g_cfg.characters) {
        characters_count n;
        characters_counted(&n);
        if (n.frames && (n.seen || n.other))
            logf_("characters: %.1f draws a frame, %.1f with motion of their own (%u new, %u unclear, %u too many in all), %.1f in shadows and other passes; "
                  "%.2f ms of the game's thread and %.2f ms of the card a frame, %u KB; weapon and arms: %.1f draws a frame, %.0f pixels", (double)n.seen / n.frames,
                  (double)n.drawn / n.frames, n.fresh, n.unclear, n.full, (double)n.other / n.frames, n.cpu_ms / n.frames, n.gpu_ms / max(n.gpu_frames, 1), n.kb,
                  (double)n.held / n.frames, n.held_pixels / max(n.held_frames, 1));
    }
    if (t.on.frames) logf_("frame time: on, %u frames, median %.2f ms, 99%% below %.2f ms", t.on.frames, part_below(&t.on, 0.5), part_below(&t.on, 0.99));
    if (t.off.frames) logf_("frame time: off, %u frames, median %.2f ms, 99%% below %.2f ms", t.off.frames, part_below(&t.off, 0.5), part_below(&t.off, 0.99));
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
        g_gaveUp = g_why;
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

static const char* const k_mode[MODES] = { "DLAA", "Quality", "Balanced", "Performance" };
const char* roundtrip_mode_name(int mode) { return k_mode[mode]; }

// The mode that can be used: DLAA when small is not possible.
static int mode_now(void) { return g_cfg.camera && !g_cfg.small_scene && !g_noSmall ? g_cfg.mode : 0; }

// The size of the scene behind a picture of this size. DLSS enlarges by one number for both directions, so
// the shape has to be exactly the same, or everything lies beside its place near the edges. Multiples of
// four when there is one close enough, because the game divides the size.
static void size_of_scene(int mode, UINT width, UINT height, UINT* w, UINT* h)
{
    static const double part[MODES] = { 1, 1 / 1.5, 0.58, 0.5 };
    UINT a = width, b = height, t, by, n;
    while (b) { t = a % b; a = b; b = t; }
    for (by = 4; by; by /= 2) {
        n = (UINT)(part[mode] * a / by + 0.5);      // the shape is width / a to height / a
        *w = width / a * by * n;
        *h = height / a * by * n;
        if (n && fabs((double)*w / width / part[mode] - 1) < 0.03) return;
    }
    *w = (UINT)(width * part[mode] / 4 + 0.5) * 4;  // an odd shape
    *h = (UINT)(height * part[mode] / 4 + 0.5) * 4;
}

static void ask_for_session(const scene_inputs* in)
{
    HANDLE h;
    forget("a new session");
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
    g_s.width = g_s.full_width = in->width;
    g_s.height = g_s.full_height = in->height;
    g_s.mode = mode_now();
    if (g_s.mode) size_of_scene(g_s.mode, in->width, in->height, &g_s.width, &g_s.height);
    g_state = STARTING;
    SetEvent(g_wake);
}

static void count_time(timing* t, double ms)
{
    int step = (int)(ms * 20);
    t->frames++;
    t->step[step < STEPS ? step : STEPS]++;
    if (ms > t->worst) t->worst = ms;
}

// ---- motion vectors -----------------------------------------------------

// The stencil can be read through a view of its own. Made anew in each frame, because a view holds the texture.
static ID3D11ShaderResourceView* stencil_view(session* s, ID3D11Texture2D* depth_buffer)
{
    D3D11_SHADER_RESOURCE_VIEW_DESC d = { DXGI_FORMAT_X24_TYPELESS_G8_UINT, D3D11_SRV_DIMENSION_TEXTURE2D, { 0 } };
    ID3D11ShaderResourceView* v = NULL;
    d.Texture2D.MipLevels = 1;
    if (depth_buffer) ID3D11Device_CreateShaderResourceView(s->device, (ID3D11Resource*)depth_buffer, &d, &v);
    if (!v) {
        g_time.no_stencil++;
        roundtrip_note("the weapon's stencil cannot be read, so the weapon gets the motion of the world");
    }
    return v;
}

// Fills the motion slot for a picture seen by "now". Returns the flags for the helper.
static UINT draw_motion(session* s, const scene_inputs* in, const camera* now, int cut)
{
    static const float none[4] = { 0, 0, 0, 0 }, grey[4] = { 0.18f, 0.18f, 0.18f, 1 };
    motion_constants k = { 0 };
    const char* why = NULL;
    ID3D11ShaderResourceView* stencil;
    // Nothing came back for some time: the old picture is of no use, however little the camera moved.
    if (g_beforeAt && GetTickCount64() - g_beforeAt > 300) forget("a pause");
    if (g_beforeAt && cut) forget("a camera cut, says the game");
    if (g_beforeAt && camera_jumped(now, &g_before, &why)) forget(why);
    if (g_beforeAt && !camera_reproject(now, &g_before, k.reproject)) forget("a matrix without an inverse");
    if (!g_beforeAt || !g_cfg.motion) {
        ID3D11DeviceContext_ClearRenderTargetView(s->context, s->motion, g_cfg.show_motion ? grey : none);
        return g_beforeAt ? 0 : DSF_DLSS5_FRAME_RESET;
    }
    k.size[0] = (float)s->width; k.size[1] = (float)s->height;
    k.jitter[0] = now->jitter[0]; k.jitter[1] = now->jitter[1];
    stencil = stencil_view(s, in->depth_buffer);
    motion_draw(&s->pass, s->context, s->motion, in->depth_view, stencil, &k, now, &g_before, g_cfg.show_motion);
    DROP(stencil);
    return 0;
}

// ---- one frame ----------------------------------------------------------

// The scene may be the upper left corner of the game's texture.
static void copy_corner(session* s, int slot, ID3D11Texture2D* from)
{
    D3D11_BOX box = { 0, 0, 0, 0, 0, 1 };
    box.right = s->width; box.bottom = s->height;
    ID3D11DeviceContext_CopySubresourceRegion(s->context, (ID3D11Resource*)s->slot[slot], 0, 0, 0, 0, (ID3D11Resource*)from, 0, &box);
}

#define COPY(to, from) ID3D11DeviceContext_CopyResource(s->context, (ID3D11Resource*)(to), (ID3D11Resource*)(from))

// Returns why the picture was not replaced, or NULL. Copies and fences change no state of the context,
// and motion_draw puts back what it changes. A texture may be bound for reading or drawing while it is copied.
static const char* send_frame(session* s, const scene_inputs* in, const camera* now, int cut)
{
    DsfDlss5Frame f = { 0 };
    DsfDlss5FrameAck a = { 0 };
    UINT64 reached;
    const char* why;
    double t, limit = g_cfg.rt_timeout_ms;
    UINT64 n = ++s->frame;

    if (s->mode) {
        if (!g_cfg.show_motion) copy_corner(s, DSF_DLSS5_SLOT_COLOR, in->color);
        copy_corner(s, DSF_DLSS5_SLOT_DEPTH, in->depth);
    } else {
        if (!g_cfg.show_motion) COPY(s->slot[DSF_DLSS5_SLOT_COLOR], in->color);
        COPY(s->slot[DSF_DLSS5_SLOT_DEPTH], in->depth);
    }
    if (now) {
        f.flags = draw_motion(s, in, now, cut);
        f.jitter[0] = now->jitter[0];
        f.jitter[1] = now->jitter[1];
    }
    if (FAILED(ID3D11DeviceContext4_Signal(s->context4, s->in, n))) return "the fence cannot be signalled";
    ID3D11DeviceContext_Flush(s->context);

    f.frame = n;
    f.flags |= DSF_DLSS5_FRAME_GPU_TIME | (g_cfg.runtime ? 0 : DSF_DLSS5_FRAME_BYPASS);
    f.feature = DSF_DLSS5_FEATURE_DLAA;
    f.mv_scale[0] = f.mv_scale[1] = 1;
    f.exposure_scale = g_exposure;
    g_last = f;
    // The first frame of a session also pays for making the textures resident and for starting DLSS.
    if (n == 1 && limit < 1000) limit = 1000;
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
    if (!s->result) COPY(in->color, s->slot[DSF_DLSS5_SLOT_OUTPUT]);   // otherwise make_whole does it
    g_cameBack = 1;
    count_time(&g_time.wait, t);
    if (a.gpu_ms > 0) g_time.helper_gpu += a.gpu_ms;
    g_waited = t;
    g_helperMs = a.gpu_ms;
    if (f.flags & DSF_DLSS5_FRAME_RESET) g_time.resets++;
    if (now) {
        g_before = *now;
        g_beforeAt = GetTickCount64();
        characters_keep();
        things_keep();
        if (g_on) camera_jitter(1);
        if (dlaa_trace_state() == 2)
            logf_("trace: this frame has jitter %.4f, %.4f and %s", f.jitter[0], f.jitter[1],
                  f.flags & DSF_DLSS5_FRAME_RESET ? "no history" : "motion vectors");
    }
    g_backCount++;
    if (n == 1) logf_("roundtrip: the first frame came back after %.2f ms", t);
    if (n == GOOD_FRAMES) g_failures = 0;   // it works: a hiccup an hour from now is a new one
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

static const char* compared_frame(session* s, const scene_inputs* in, const camera* now, int cut)
{
    ID3D11Texture2D* before = keep_copy(s, in->color);
    const char* why = send_frame(s, in, now, cut);
    if (why) logf_("compare: this frame did not come back");
    else {
        compare_one(s, g_cfg.runtime ? "picture before and after DLAA" : "picture before and after", before, in->color);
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
    camera now;
    int cut = 0, known = g_cfg.camera && camera_current(&now, &cut), corner;
    UINT width = in->width, height = in->height;
    float jitter[2];
    if (in->device != s->device || in->context != s->context) { leave("the game has another device", CHANGED); return; }
    if (in->width != s->full_width || in->height != s->full_height) { leave(k_resized, CHANGED); return; }
    if (g_on && s->mode != mode_now()) { leave("another mode", CHANGED); return; }
    if (!g_on && (!known || (now.jitter[0] == 0 && now.jitter[1] == 0))) return;   // the last ones after switching off
    if (g_cfg.camera && !known) {
        // Better no DLAA than one with the matrices of another frame.
        g_time.lost++;
        camera_jitter(0);
        // Going on and off all the time would make the picture shake.
        if (g_beforeAt && (g_trust -= 10) < -300) { g_trust = 0; leave("the camera of too many frames is not known", OFF); }
        forget("a frame without a known camera");
        return;
    }
    if (g_trust < 100) g_trust++;
    // The first views after a start or a change have the other size. They are only made whole.
    corner = camera_small(&width, &height, jitter);
    if (corner != (s->mode != 0) || width != s->width || height != s->height) return;
    // Copies obey a predicate too: the game's picture would stay, but ours would be old.
    ID3D11DeviceContext_GetPredication(s->context, &predicate, &value);
    if (predicate) ID3D11DeviceContext_SetPredication(s->context, NULL, FALSE);
    if (g_compare && corner) { g_compare = 0; logf_("compare: not possible while the scene is drawn small"); }
    if (g_compare && dlaa_trace_state() != 2) {   // not in a frame that is being traced
        g_compare = 0;
        why = compared_frame(s, in, known ? &now : NULL, cut);
    }
    else why = send_frame(s, in, known ? &now : NULL, cut);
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

// ---- the scene drawn small ----------------------------------------------

void roundtrip_small_off(const char* why)
{
    camera_scene(0, 0);
    if (InterlockedCompareExchangePointer((void* volatile*)&g_noSmall, (void*)why, NULL)) return;
    logf_("small scene: off, %s", why);
}

// With the lock held, in a frame that got here with everything as it should be: may the next views be made small?
static float g_grow = 1;
static void plan_next(const scene_inputs* in)
{
    UINT size[2] = { 0, 0 };
    camera now;
    int cut, ready = g_state == READY && g_s.mode && g_s.mode == mode_now() && g_s.full_width == in->width && g_s.full_height == in->height;
    if (g_on && !g_noSmall && (g_cfg.small_scene || ready) && camera_current(&now, &cut)) {
        size_of_scene(ready ? g_s.mode : max(g_cfg.mode, 1), in->width, in->height, &size[0], &size[1]);
        if (ready) texture_bias_hook();
        if (!small_scene_open(in->device, in->width, in->height)) {
            roundtrip_small_off("the textures for it cannot be made");
            size[0] = size[1] = 0;
        }
    }
    if (size[0] && !ready && (size[0] != g_small[0] || size[1] != g_small[1])) logf_("small scene: %ux%u for %ux%u", size[0], size[1], in->width, in->height);
    if (size[0]) { memcpy(g_small, size, sizeof size); g_grow = (float)in->height / size[1]; }
    camera_scene(size[0], size[1]);
    g_planned = size[0] != 0;
}

// Makes the picture and the depth whole.
static void make_whole(const scene_inputs* in)
{
    UINT width, height;
    float jitter[2];
    ID3D11ShaderResourceView* from = !g_cameBack ? in->color_view : g_s.result;   // NULL: DLSS made it whole
    if (!camera_small(&width, &height, jitter)) return;
    if (!g_cameBack) g_time.stretched++;
    if (!small_scene_stretch(in, from, width, height, jitter)) roundtrip_small_off("the picture cannot be stretched");
}

// After DLSS, which has no sharpening of its own any more. A frame without DLSS stays as it is.
static void sharpen(const scene_inputs* in)
{
    if (!g_cameBack || g_cfg.sharpness <= 0) return;
    if (!small_scene_open(in->device, in->width, in->height) || !small_scene_sharpen(in, g_cfg.sharpness)) roundtrip_note("the picture cannot be sharpened");
}

void roundtrip_frame(const scene_inputs* in)
{
    if (!roundtrip_wanted()) return;
    EnterCriticalSection(&g_lock);
    __try {
        if (g_cfg.small_scene) { }          // no helper
        else if (g_state == IDLE) {
            if (g_on && GetTickCount64() >= g_notBefore) ask_for_session(in);
        }
        else if (g_state == READY) one_frame(&g_s, in);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { leave("an exception while drawing", OFF); }
    __try { make_whole(in); }
    __except (EXCEPTION_EXECUTE_HANDLER) { roundtrip_small_off("an exception while stretching the picture"); }
    __try { sharpen(in); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_cfg.sharpness = 0; roundtrip_note("an exception while sharpening, no more of it"); }
    __try { tear_add(in->context, in->color); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_cfg.tears = 0; roundtrip_note("an exception while drawing the static of a tear, no more of it"); }
    __try { dust_add(in->context, in->color); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_cfg.dust = 0; roundtrip_note("an exception while drawing the dust of a light shaft, no more of it"); }
    __try { plan_next(in); }
    __except (EXCEPTION_EXECUTE_HANDLER) { roundtrip_small_off("an exception while making textures"); }
    LeaveCriticalSection(&g_lock);
}

// ---- switches -----------------------------------------------------------

int roundtrip_enabled(void) { return g_enabled; }
int roundtrip_wanted(void) { return g_enabled && (g_on || g_drain); }

void roundtrip_enable(void)
{
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_noteLock);
    g_wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    g_enabled = g_wake != NULL;
    g_on = g_enabled && g_cfg.rt_on;
    g_exposure = g_cfg.exposure;
    logf_("roundtrip: %s, %s; key=0x%02X timeout_ms=%d min_free_mb=%d", g_on ? "on" : "waits for the menu or the key", g_cfg.runtime ? "DLAA" : g_cfg.small_scene ? "small scene without DLSS" : "copies only", g_cfg.rt_key,
          g_cfg.rt_timeout_ms, g_cfg.rt_min_free_mb);
    if (g_cfg.camera)
        logf_("dlaa: mode %s, preset %s%c, jitter %s, motion vectors %s%s, fixed jitter %g, %g, exposure %g (key 0x%02X), sharpness %g", roundtrip_mode_name(g_cfg.mode), g_cfg.preset ? "" : "Auto, ", 'A' + model_for(g_cfg.mode) - 1,
              g_cfg.jitter ? "on" : "off", g_cfg.motion ? "on" : "off", g_cfg.show_motion ? " and shown instead of the picture" : "",
              g_cfg.fixed_jitter[0], g_cfg.fixed_jitter[1], g_cfg.exposure, g_cfg.exposure_key, g_cfg.sharpness);
}

void __cdecl dlaa_roundtrip_switch(int on)
{
    if (!g_enabled) return;
    EnterCriticalSection(&g_lock);
    g_on = on == 1;
    if (on == 1 && g_state == CLOSING && g_closeKind == OFF) g_closeKind = CHANGED;   // it would switch off again
    g_gaveUp = NULL;
    g_noSmall = NULL;
    g_failures = 0;
    g_notBefore = 0;
    camera_jitter(0);
    camera_scene(0, 0);
    if (on == 1) forget("switched on");
    else if (g_cfg.camera && g_state == READY) g_drain = 3;
    if (on == 2) {
        if (!small_scene_is_open()) g_drain = 0;   // small views may be on their way
        leave(k_switched, OFF);
    }
    logf_("roundtrip: switched %s", on == 1 ? "on" : "off");
    LeaveCriticalSection(&g_lock);
}

int __cdecl dlaa_roundtrip_state(void) { return g_state; }
DWORD __cdecl dlaa_roundtrip_helper(void) { return g_helperPid; }
UINT __cdecl dlaa_roundtrip_last(void* frame, UINT size)
{
    memcpy(frame, &g_last, size < sizeof g_last ? size : sizeof g_last);
    return g_backCount;
}
ID3D11Texture2D* __cdecl dlaa_roundtrip_texture(int slot) { return g_state == READY ? g_s.slot[slot] : NULL; }

// Whole frames, with the round trip and switched off, so that one session shows what it costs.
static void time_frame(void)
{
    static double last;
    static int was;
    double t = now_ms();
    int is = g_cameBack || (g_planned && g_cfg.small_scene) ? 1 : !g_on ? 2 : 0;   // 0: starting, loading, no scene
    DWORD pid = 0;
    // Behind another window everything takes longer, and nobody plays.
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (g_cfg.runtime && pid != GetCurrentProcessId()) is = 0;
    if (is && is == was && last > 0 && t - last < 500) {
        EnterCriticalSection(&g_lock);
        count_time(is == 1 ? &g_time.on : &g_time.off, t - last);
        LeaveCriticalSection(&g_lock);
    }
    last = t;
    was = is;
}

roundtrip_state_now roundtrip_look(void)
{
    roundtrip_state_now r = { 0 };
    r.on = g_on;
    r.ready = g_state == READY || g_cfg.small_scene;
    r.no_small = g_noSmall;
    r.model = model_for(mode_now());
    if (g_planned) { r.width = g_small[0]; r.height = g_small[1]; }
    r.came_back = g_cameBack;
    r.why = g_gaveUp;
    r.exposure = g_exposure;
    r.wait_ms = g_waited;
    r.helper_ms = g_helperMs;
    return r;
}

void roundtrip_set_exposure(float to) { g_exposure = to; }

void roundtrip_set_mode(int mode)
{
    EnterCriticalSection(&g_lock);
    g_cfg.mode = mode;
    g_noSmall = NULL;
    logf_("dlaa: mode %s", k_mode[mode]);
    if (!g_cfg.small_scene) leave("another mode", CHANGED);
    LeaveCriticalSection(&g_lock);
}

void roundtrip_restart(void)
{
    EnterCriticalSection(&g_lock);
    leave("another setting", CHANGED);
    LeaveCriticalSection(&g_lock);
}

void roundtrip_frame_end(void)
{
    UINT width, height;
    float jitter[2];
    if (!g_enabled) return;
    time_frame();
    if (!g_cameBack) camera_jitter(0);
    g_cameBack = 0;
    characters_frame_end();
    things_frame_end();
    if (camera_small(&width, &height, jitter)) roundtrip_small_off("the scene did not come by the insert point");
    if (!g_planned) camera_scene(0, 0);
    if (!g_on && !g_drain) { tear_close(); dust_close(); }
    pixel_size_frame(g_planned ? g_grow : 1);
    configurator_frame(g_planned ? g_grow : 1);
    // One or two small views may be on their way when this stops, so the hooks stay awake for some frames.
    if (g_planned) g_drain = 4;
    else if (g_drain > 0) g_drain--;
    else if (small_scene_is_open() && !(g_on && g_state == READY && g_cfg.sharpness > 0)) small_scene_close();
    g_planned = 0;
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
