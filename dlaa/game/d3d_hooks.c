// Which kind of hook goes where, and why:
//
// - D3D11CreateDevice*: a jump at the start of the function. The game looks these up with
//   GetProcAddress when it starts, so there is no import to change. The plugin imports d3d11.dll
//   itself, so the library is there before the game asks for it.
// - Device, DXGI factory and swap chain: their slot in the function table. These tables are
//   constant data in d3d11.dll and dxgi.dll, shared by every object of the kind, and no program
//   can tell which device will be the game's, so every one is seen. Overlays (Steam, NVIDIA) and
//   Advanced Configurator mostly put a jump at the start of the function body; a slot is a layer
//   above that, so neither replaces the other, before or after. The slots are never given back.
// - Immediate context: nothing until a trace is asked for (trace_context.c). Windows keeps the
//   context's function table inside the context object (at object + 4) and changes it all the
//   time: measured, Draw's slot alternates between two functions within one frame, and
//   ID3D10Multithread replaces nearly all of them. A changed slot is gone after the first draw. A
//   pointer swap on this one object stays, leaves deferred contexts and other devices alone, and
//   calls through the live table use what Windows put there last. ID3D11DeviceContext1 to 4 are
//   the same object and table. Jumps in the draw functions themselves were not chosen: they
//   would cost time in every frame, hit every context, and need a disassembler to share a
//   function with Advanced Configurator, which hooks them that way.

#include "d3d_hooks.h"
#include "hook.h"
#include "shader_store.h"
#include "trace.h"
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <stddef.h>

#define SLOT(type, method) ((int)(offsetof(type##Vtbl, method) / sizeof(void*)))

typedef HRESULT (WINAPI *create_device_t)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
typedef HRESULT (WINAPI *create_both_t)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL*, UINT, UINT, const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**,
    ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

static create_device_t real_create_device;
static create_both_t real_create_both;
static volatile LONG g_devices, g_swaps, g_deferred;
static __declspec(thread) int t_inPresent;

int d3d_deferred_contexts(void) { return (int)g_deferred; }

static void device_seen(ID3D11Device* device);
static void swap_seen(IUnknown* swap);

// ---- device -------------------------------------------------------------

#define ORIGINAL(h, type, self) ((type)slot_original(&(h), (self)))

typedef HRESULT (STDMETHODCALLTYPE *vs_t)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11VertexShader**);
typedef HRESULT (STDMETHODCALLTYPE *gs_t)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11GeometryShader**);
typedef HRESULT (STDMETHODCALLTYPE *ps_t)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11PixelShader**);
typedef HRESULT (STDMETHODCALLTYPE *cs_t)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11ComputeShader**);
typedef HRESULT (STDMETHODCALLTYPE *il_t)(ID3D11Device*, const D3D11_INPUT_ELEMENT_DESC*, UINT, const void*, SIZE_T, ID3D11InputLayout**);
typedef HRESULT (STDMETHODCALLTYPE *dc_t)(ID3D11Device*, UINT, ID3D11DeviceContext**);

#define SHADER_HOOK(fn, type, iface, stage)                                                        \
    static HRESULT STDMETHODCALLTYPE fn(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, iface**); \
    static slot_hook h_##fn = { (void*)fn, #fn };                                                  \
    static HRESULT STDMETHODCALLTYPE fn(ID3D11Device* self, const void* code, SIZE_T size,         \
                                        ID3D11ClassLinkage* linkage, iface** out)                  \
    {                                                                                              \
        HRESULT hr = ORIGINAL(h_##fn, type, self)(self, code, size, linkage, out);                 \
        if (SUCCEEDED(hr) && out && *out) shaders_add(*out, stage, code, size);                    \
        return hr;                                                                                 \
    }
#pragma warning(disable: 4054 4055)   // function pointers as void*
SHADER_HOOK(CreateVertexShader, vs_t, ID3D11VertexShader, 'v')
SHADER_HOOK(CreateGeometryShader, gs_t, ID3D11GeometryShader, 'g')
SHADER_HOOK(CreatePixelShader, ps_t, ID3D11PixelShader, 'p')
SHADER_HOOK(CreateComputeShader, cs_t, ID3D11ComputeShader, 'c')

static HRESULT STDMETHODCALLTYPE CreateInputLayout(ID3D11Device* self, const D3D11_INPUT_ELEMENT_DESC* e, UINT n, const void* code, SIZE_T size, ID3D11InputLayout** out);
static slot_hook h_CreateInputLayout = { (void*)CreateInputLayout, "CreateInputLayout" };
static HRESULT STDMETHODCALLTYPE CreateInputLayout(ID3D11Device* self, const D3D11_INPUT_ELEMENT_DESC* e, UINT n, const void* code, SIZE_T size, ID3D11InputLayout** out)
{
    HRESULT hr = ORIGINAL(h_CreateInputLayout, il_t, self)(self, e, n, code, size, out);
    if (SUCCEEDED(hr) && out && *out) layouts_add(*out, e, n);
    return hr;
}

static HRESULT STDMETHODCALLTYPE CreateDeferredContext(ID3D11Device* self, UINT flags, ID3D11DeviceContext** out);
static slot_hook h_CreateDeferredContext = { (void*)CreateDeferredContext, "CreateDeferredContext" };
static HRESULT STDMETHODCALLTYPE CreateDeferredContext(ID3D11Device* self, UINT flags, ID3D11DeviceContext** out)
{
    HRESULT hr = ORIGINAL(h_CreateDeferredContext, dc_t, self)(self, flags, out);
    if (SUCCEEDED(hr) && InterlockedIncrement(&g_deferred) <= 4) logf_("device: a deferred context was made");
    return hr;
}

// ---- swap chain ---------------------------------------------------------

typedef HRESULT (STDMETHODCALLTYPE *present_t)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *present1_t)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
typedef HRESULT (STDMETHODCALLTYPE *resize_t)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
typedef HRESULT (STDMETHODCALLTYPE *resize1_t)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);

static HRESULT STDMETHODCALLTYPE Present(IDXGISwapChain* self, UINT sync, UINT flags);
static HRESULT STDMETHODCALLTYPE Present1(IDXGISwapChain1* self, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p);
static HRESULT STDMETHODCALLTYPE ResizeBuffers(IDXGISwapChain* self, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags);
static HRESULT STDMETHODCALLTYPE ResizeBuffers1(IDXGISwapChain3* self, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags, const UINT* masks, IUnknown* const* queues);
static slot_hook h_Present = { (void*)Present, "Present" };
static slot_hook h_Present1 = { (void*)Present1, "Present1" };
static slot_hook h_ResizeBuffers = { (void*)ResizeBuffers, "ResizeBuffers" };
static slot_hook h_ResizeBuffers1 = { (void*)ResizeBuffers1, "ResizeBuffers1" };

// A present inside a present (one hook drawing through another) is not a new frame.
static HRESULT STDMETHODCALLTYPE Present(IDXGISwapChain* self, UINT sync, UINT flags)
{
    present_t real = ORIGINAL(h_Present, present_t, self);
    HRESULT hr;
    if (t_inPresent) return real(self, sync, flags);
    t_inPresent = 1;
    trace_before_present(self, flags);
    hr = real(self, sync, flags);
    trace_after_present(self, flags);
    t_inPresent = 0;
    return hr;
}

static HRESULT STDMETHODCALLTYPE Present1(IDXGISwapChain1* self, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p)
{
    present1_t real = ORIGINAL(h_Present1, present1_t, self);
    HRESULT hr;
    if (t_inPresent) return real(self, sync, flags, p);
    t_inPresent = 1;
    trace_before_present((IDXGISwapChain*)self, flags);
    hr = real(self, sync, flags, p);
    trace_after_present((IDXGISwapChain*)self, flags);
    t_inPresent = 0;
    return hr;
}

// A trace holds references to the back buffer, and resizing needs them gone.
static HRESULT STDMETHODCALLTYPE ResizeBuffers(IDXGISwapChain* self, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags)
{
    trace_abort("the swap chain is resized");
    return ORIGINAL(h_ResizeBuffers, resize_t, self)(self, n, w, h, f, flags);
}

static HRESULT STDMETHODCALLTYPE ResizeBuffers1(IDXGISwapChain3* self, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags, const UINT* masks, IUnknown* const* queues)
{
    trace_abort("the swap chain is resized");
    return ORIGINAL(h_ResizeBuffers1, resize1_t, self)(self, n, w, h, f, flags, masks, queues);
}

static void swap_seen(IUnknown* swap)
{
    IDXGISwapChain* s0;
    IDXGISwapChain1* s1;
    IDXGISwapChain3* s3;
    if (FAILED(IUnknown_QueryInterface(swap, &IID_IDXGISwapChain, (void**)&s0))) return;
    if (slot_patch(&h_Present, s0, SLOT(IDXGISwapChain, Present)) && InterlockedIncrement(&g_swaps) == 1)
        logf_("swap chain: found");
    slot_patch(&h_ResizeBuffers, s0, SLOT(IDXGISwapChain, ResizeBuffers));
    if (SUCCEEDED(IDXGISwapChain_QueryInterface(s0, &IID_IDXGISwapChain1, (void**)&s1))) {
        slot_patch(&h_Present1, s1, SLOT(IDXGISwapChain1, Present1));
        IDXGISwapChain1_Release(s1);
    }
    if (SUCCEEDED(IDXGISwapChain_QueryInterface(s0, &IID_IDXGISwapChain3, (void**)&s3))) {
        slot_patch(&h_ResizeBuffers1, s3, SLOT(IDXGISwapChain3, ResizeBuffers1));
        IDXGISwapChain3_Release(s3);
    }
    IDXGISwapChain_Release(s0);
}

// ---- factory ------------------------------------------------------------

typedef HRESULT (STDMETHODCALLTYPE *swap_t)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
typedef HRESULT (STDMETHODCALLTYPE *swap_hwnd_t)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

static HRESULT STDMETHODCALLTYPE CreateSwapChain(IDXGIFactory* self, IUnknown* device, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** out);
static HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IDXGIFactory2* self, IUnknown* device, HWND wnd, const DXGI_SWAP_CHAIN_DESC1* d,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* f, IDXGIOutput* o, IDXGISwapChain1** out);
static slot_hook h_CreateSwapChain = { (void*)CreateSwapChain, "CreateSwapChain" };
static slot_hook h_CreateSwapChainForHwnd = { (void*)CreateSwapChainForHwnd, "CreateSwapChainForHwnd" };

static HRESULT STDMETHODCALLTYPE CreateSwapChain(IDXGIFactory* self, IUnknown* device, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** out)
{
    HRESULT hr = ORIGINAL(h_CreateSwapChain, swap_t, self)(self, device, d, out);
    if (SUCCEEDED(hr) && out && *out) {
        if (d) logf_("swap chain: %ux%u format %u, %u buffers, effect %u, windowed %d",
                     d->BufferDesc.Width, d->BufferDesc.Height, d->BufferDesc.Format, d->BufferCount,
                     d->SwapEffect, d->Windowed);
        swap_seen((IUnknown*)*out);
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IDXGIFactory2* self, IUnknown* device, HWND wnd, const DXGI_SWAP_CHAIN_DESC1* d,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* f, IDXGIOutput* o, IDXGISwapChain1** out)
{
    HRESULT hr = ORIGINAL(h_CreateSwapChainForHwnd, swap_hwnd_t, self)(self, device, wnd, d, f, o, out);
    if (SUCCEEDED(hr) && out && *out) swap_seen((IUnknown*)*out);
    return hr;
}

static void hook_factory(ID3D11Device* device)
{
    IDXGIDevice* dxgi;
    IDXGIAdapter* adapter;
    IDXGIFactory* f;
    IDXGIFactory2* f2;
    if (FAILED(ID3D11Device_QueryInterface(device, &IID_IDXGIDevice, (void**)&dxgi))) return;
    if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgi, &adapter))) {
        if (SUCCEEDED(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory, (void**)&f))) {
            slot_patch(&h_CreateSwapChain, f, SLOT(IDXGIFactory, CreateSwapChain));
            if (SUCCEEDED(IDXGIFactory_QueryInterface(f, &IID_IDXGIFactory2, (void**)&f2))) {
                slot_patch(&h_CreateSwapChainForHwnd, f2, SLOT(IDXGIFactory2, CreateSwapChainForHwnd));
                IDXGIFactory2_Release(f2);
            }
            IDXGIFactory_Release(f);
        }
        IDXGIAdapter_Release(adapter);
    }
    IDXGIDevice_Release(dxgi);
}

static void device_seen(ID3D11Device* device)
{
    LONG n = InterlockedIncrement(&g_devices);
    if (n <= 8) logf_("device %ld: feature level %X, flags %X", n, ID3D11Device_GetFeatureLevel(device),
                      ID3D11Device_GetCreationFlags(device));
    slot_patch(&h_CreateInputLayout, device, SLOT(ID3D11Device, CreateInputLayout));
    slot_patch(&h_CreateVertexShader, device, SLOT(ID3D11Device, CreateVertexShader));
    slot_patch(&h_CreateGeometryShader, device, SLOT(ID3D11Device, CreateGeometryShader));
    slot_patch(&h_CreatePixelShader, device, SLOT(ID3D11Device, CreatePixelShader));
    slot_patch(&h_CreateComputeShader, device, SLOT(ID3D11Device, CreateComputeShader));
    slot_patch(&h_CreateDeferredContext, device, SLOT(ID3D11Device, CreateDeferredContext));
    hook_factory(device);
}

// ---- creating a device --------------------------------------------------

static void created(ID3D11Device** device, ID3D11DeviceContext** context)
{
    ID3D11Device* d;
    if (device && *device) {
        device_seen(*device);
    } else if (context && *context) {
        ID3D11DeviceContext_GetDevice(*context, &d);
        device_seen(d);
        ID3D11Device_Release(d);
    }
}

static HRESULT WINAPI hk_create_device(IDXGIAdapter* a, D3D_DRIVER_TYPE t, HMODULE m, UINT flags,
    const D3D_FEATURE_LEVEL* levels, UINT n, UINT sdk, ID3D11Device** d, D3D_FEATURE_LEVEL* got, ID3D11DeviceContext** c)
{
    HRESULT hr = real_create_device(a, t, m, flags, levels, n, sdk, d, got, c);
    if (SUCCEEDED(hr)) created(d, c);
    return hr;
}

static HRESULT WINAPI hk_create_both(IDXGIAdapter* a, D3D_DRIVER_TYPE t, HMODULE m, UINT flags,
    const D3D_FEATURE_LEVEL* levels, UINT n, UINT sdk, const DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** s,
    ID3D11Device** d, D3D_FEATURE_LEVEL* got, ID3D11DeviceContext** c)
{
    HRESULT hr = real_create_both(a, t, m, flags, levels, n, sdk, desc, s, d, got, c);
    if (SUCCEEDED(hr)) {
        created(d, c);
        if (s && *s) swap_seen((IUnknown*)*s);
    }
    return hr;
}

// Nothing seen for a while: the device was there before this plugin, or the hooks above did not
// fit. The tables are shared, so a small software device of our own leads to the game's swap
// chain. Shaders made earlier stay unknown.
static DWORD WINAPI late(LPVOID param)
{
    DXGI_SWAP_CHAIN_DESC desc = { 0 };
    ID3D11Device* device = NULL;
    IDXGISwapChain* swap = NULL;
    HWND wnd;
    HRESULT hr;
    (void)param;
    Sleep((DWORD)g_cfg.late_seconds * 1000);
    if (g_swaps) return 0;
    wnd = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 16, 16, NULL, NULL, NULL, NULL);
    desc.BufferDesc.Width = desc.BufferDesc.Height = 16;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 1;
    desc.OutputWindow = wnd;
    desc.Windowed = TRUE;
    hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION,
                                       &desc, &swap, &device, NULL, NULL);
    logf_("no swap chain seen after %d s, looked it up with a device of our own (0x%08lX)",
          g_cfg.late_seconds, hr);
    if (SUCCEEDED(hr)) {
        device_seen(device);
        swap_seen((IUnknown*)swap);
        IDXGISwapChain_Release(swap);
        ID3D11Device_Release(device);
    }
    DestroyWindow(wnd);
    return 0;
}

void d3d_hooks_install(void)
{
    HMODULE d3d = GetModuleHandleA("d3d11.dll");
    HANDLE h;
    if (!d3d) {
        logf_("d3d11.dll is not loaded - nothing is hooked");
        return;
    }
    shaders_init();
    hook_export((void*)GetProcAddress(d3d, "D3D11CreateDevice"), (void*)hk_create_device,
                (void**)&real_create_device, "D3D11CreateDevice");
    hook_export((void*)GetProcAddress(d3d, "D3D11CreateDeviceAndSwapChain"), (void*)hk_create_both,
                (void**)&real_create_both, "D3D11CreateDeviceAndSwapChain");
    if (!g_cfg.late_seconds) return;
    h = CreateThread(NULL, 256 << 10, late, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (h) CloseHandle(h);
}
