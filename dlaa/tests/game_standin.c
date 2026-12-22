// Stand-in for the game: draws a small frame the way the game may do it (depth first, float scene
// colour, skinned draws, a weapon with its own viewport, tone mapping, HUD) with the plugin
// loaded, asks it for a trace and checks what it wrote.
//
//   BioShockInfinite.exe [hardware]          every scenario, each in a process of its own
//   BioShockInfinite.exe <name> [hardware]   one: normal, late, refuse, large, other
//
// It draws with Windows' software renderer (WARP). "hardware" uses the graphics card: only do that
// when no game is running, a mistake here can reset the driver for every program.

#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <share.h>
#include <string.h>

#define STATIC_DRAWS 40
#define TESTING_PRESENT DXGI_PRESENT_TEST

static int g_failed, g_hardware;
static UINT g_corner;               // last top left pixel read back
static char g_folder[MAX_PATH];     // of this exe
static HMODULE g_plugin;

static void check(const char* what, int ok)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    fflush(stdout);
    if (!ok) g_failed = 1;
}

static double now(void)
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (double)t.QuadPart / (double)f.QuadPart;
}

// ---- files --------------------------------------------------------------

static char* read_file(const char* path)
{
    FILE* f;
    char* p;
    long n;
    f = _fsopen(path, "rb", _SH_DENYNO);   // the plugin has its log open
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = (char*)malloc((size_t)n + 1);
    if (p) p[fread(p, 1, (size_t)n, f)] = 0;
    fclose(f);
    return p;
}

static int count_of(const char* text, const char* what)
{
    int n = 0;
    while (text && (text = strstr(text, what)) != NULL) { n++; text += strlen(what); }
    return n;
}

static void write_ini(int frames, int pictures, int min_free, int late)
{
    char path[MAX_PATH];
    FILE* f;
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    if (fopen_s(&f, path, "w")) return;
    fprintf(f, "[trace]\nkey=0\nframes=%d\npictures=%d\nmin_free_mb=%d\npicture_width=1280\n[hooks]\nlate_seconds=%d\n",
            frames, pictures, min_free, late);
    fclose(f);
}

// The newest folder under dlaa-trace.
static int last_trace(char* out)
{
    WIN32_FIND_DATAA fd;
    char pattern[MAX_PATH], best[MAX_PATH] = "";
    HANDLE h;
    sprintf_s(pattern, MAX_PATH, "%s\\dlaa-trace\\2*", g_folder);
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do { if (strcmp(fd.cFileName, best) > 0) strcpy_s(best, MAX_PATH, fd.cFileName); } while (FindNextFileA(h, &fd));
    FindClose(h);
    sprintf_s(out, MAX_PATH, "%s\\dlaa-trace\\%s", g_folder, best);
    return 1;
}

static char* trace_file(const char* name)
{
    char folder[MAX_PATH], path[MAX_PATH];
    if (!last_trace(folder)) return NULL;
    sprintf_s(path, MAX_PATH, "%s\\%s", folder, name);
    return read_file(path);
}

static int files_in(const char* sub)
{
    WIN32_FIND_DATAA fd;
    char folder[MAX_PATH], pattern[MAX_PATH];
    HANDLE h;
    int n = 0;
    if (!last_trace(folder)) return 0;
    sprintf_s(pattern, MAX_PATH, "%s\\%s", folder, sub);
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do n++; while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

static int log_has(const char* what)
{
    char path[MAX_PATH];
    char* p;
    int found;
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.log", g_folder);
    p = read_file(path);
    found = p && strstr(p, what);
    free(p);
    return found;
}

// ---- the plugin ---------------------------------------------------------

static void load_plugin(void)
{
    char path[MAX_PATH];
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.asi", g_folder);
    g_plugin = LoadLibraryA(path);
    if (!g_plugin) { printf("cannot load the plugin (%lu)\n", GetLastError()); exit(1); }
}

static void request(void) { ((void (__cdecl*)(void))(void*)GetProcAddress(g_plugin, "dlaa_trace_request"))(); }
static int state(void) { return ((int (__cdecl*)(void))(void*)GetProcAddress(g_plugin, "dlaa_trace_state"))(); }

// ---- somebody else's hooks ----------------------------------------------

typedef HRESULT (STDMETHODCALLTYPE *present_t)(IDXGISwapChain*, UINT, UINT);
typedef void (STDMETHODCALLTYPE *draw_t)(ID3D11DeviceContext*, UINT, UINT);
static present_t g_beforeNext, g_afterNext;
static draw_t g_drawBeforeNext, g_drawAfterNext;
static void* g_drawInUse;            // what Draw's slot held in the middle of the scene pass
static int g_before, g_after, g_drawBefore, g_drawAfter, g_createSeen;
#pragma warning(disable: 4054 4055)

static HRESULT STDMETHODCALLTYPE present_before(IDXGISwapChain* s, UINT a, UINT b) { g_before++; return g_beforeNext(s, a, b); }
static HRESULT STDMETHODCALLTYPE present_after(IDXGISwapChain* s, UINT a, UINT b) { g_after++; return g_afterNext(s, a, b); }
static void STDMETHODCALLTYPE draw_before(ID3D11DeviceContext* c, UINT a, UINT b) { g_drawBefore++; g_drawBeforeNext(c, a, b); }
static void STDMETHODCALLTYPE draw_after(ID3D11DeviceContext* c, UINT a, UINT b) { g_drawAfter++; g_drawAfterNext(c, a, b); }

static void* swap_slot(void* object, int index, void* hook)
{
    void** slot = *(void***)object + index;
    void* was = *slot;
    DWORD old;
    VirtualProtect(slot, sizeof *slot, PAGE_EXECUTE_READWRITE, &old);
    *slot = hook;
    VirtualProtect(slot, sizeof *slot, old, &old);
    return was;
}

// A jump at the start of a function, the way overlays and Advanced Configurator do it.
static PFN_D3D11_CREATE_DEVICE g_createNext;
static HRESULT WINAPI create_before(IDXGIAdapter* a, D3D_DRIVER_TYPE t, HMODULE m, UINT f, const D3D_FEATURE_LEVEL* l, UINT n,
                                    UINT v, ID3D11Device** d, D3D_FEATURE_LEVEL* g, ID3D11DeviceContext** c)
{
    g_createSeen++;
    return g_createNext(a, t, m, f, l, n, v, d, g, c);
}
static void* jump_hook(void* function, void* hook)
{
    static const unsigned char prologue[5] = { 0x8B, 0xFF, 0x55, 0x8B, 0xEC };
    unsigned char* at = (unsigned char*)function;
    unsigned char* tramp = (unsigned char*)VirtualAlloc(NULL, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    DWORD old;
    if (memcmp(at, prologue, 5)) return NULL;
    memcpy(tramp, at, 5);
    tramp[5] = 0xE9;
    *(int*)(tramp + 6) = (int)(at + 5 - (tramp + 10));
    VirtualProtect(at, 8, PAGE_EXECUTE_READWRITE, &old);
    at[0] = 0xE9;
    *(int*)(at + 1) = (int)((unsigned char*)hook - (at + 5));
    VirtualProtect(at, 8, old, &old);
    return tramp;
}

// ---- the scene ----------------------------------------------------------

typedef struct {
    UINT w, h;
    HWND wnd;
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    ID3D11DeviceContext* deferred;
    IDXGISwapChain* swap;
    ID3D11RenderTargetView *bb, *hdr;
    ID3D11Texture2D *hdrTex, *hdrCopy, *depthTex, *readback;
    ID3D11ShaderResourceView *hdrSrv, *depthSrv;
    ID3D11DepthStencilView* dsv;
    ID3D11VertexShader *vsStatic, *vsSkin, *vsQuad;
    ID3D11PixelShader *psScene, *psTone, *psHud;
    ID3D11InputLayout *ilStatic, *ilSkin;
    ID3D11Buffer *vb, *cbView, *cbBones, *cbUpdate;
    ID3D11DepthStencilState *zWrite, *zEqual, *zOff;
    ID3D11BlendState* alpha;
    ID3D11SamplerState* point;
    int frame;
} scene;

static const char k_hlsl[] =
    "cbuffer View : register(b0) { row_major float4x4 ViewProjection; float4 Color; float4 NeverUsed; }\n"
    "cbuffer Bones : register(b1) { float4 BoneRows[12]; }\n"
    "struct V { float4 p : SV_Position; float4 c : COLOR; };\n"
    "V vsStatic(float3 p : POSITION) { V o; o.p = float4(p.xy, 0.5, 1); o.p.z += ViewProjection._m00 * 1e-9; o.c = Color; return o; }\n"
    "V vsSkin(float3 p : POSITION, uint4 i : BLENDINDICES, float4 w : BLENDWEIGHT)\n"
    "{ V o; o.p = float4(p.xy * 0.5 + BoneRows[i.x].xy * w.x, 0.25, 1); o.p.z += ViewProjection._m00 * 1e-9; o.c = Color; return o; }\n"
    "V vsQuad(uint i : SV_VertexID) { V o; o.p = float4(i == 2 ? 3 : -1, i == 1 ? 3 : -1, 0, 1); o.c = 1; return o; }\n"
    "float4 psScene(V v) : SV_Target { return v.c; }\n"
    "Texture2D SceneColorTexture : register(t0); SamplerState Point : register(s0);\n"
    "float4 psTone(V v) : SV_Target { float3 c = SceneColorTexture.Load(int3(v.p.xy, 0)).rgb; return float4(c / (1 + c), 1); }\n"
    "float4 psHud(V v) : SV_Target { return float4(1, 0, 0, 0.5); }\n";

static ID3DBlob* compile(const char* entry, const char* model)
{
    ID3DBlob *code = NULL, *errors = NULL;
    if (FAILED(D3DCompile(k_hlsl, sizeof k_hlsl - 1, NULL, NULL, NULL, entry, model, 0, 0, &code, &errors))) {
        printf("%s: %s\n", entry, errors ? (char*)ID3D10Blob_GetBufferPointer(errors) : "?");
        exit(1);
    }
    if (errors) ID3D10Blob_Release(errors);
    return code;
}
#define CODE(b) ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b)

static ID3D11Buffer* buffer(scene* s, UINT size, UINT bind, D3D11_USAGE usage, const void* data)
{
    D3D11_BUFFER_DESC d = { 0 };
    D3D11_SUBRESOURCE_DATA init = { 0 };
    ID3D11Buffer* b = NULL;
    d.ByteWidth = size; d.BindFlags = bind; d.Usage = usage;
    d.CPUAccessFlags = usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : 0;
    init.pSysMem = data;
    ID3D11Device_CreateBuffer(s->dev, &d, data ? &init : NULL, &b);
    return b;
}

static void create_device(scene* s, UINT w, UINT h)
{
    PFN_D3D11_CREATE_DEVICE create = (PFN_D3D11_CREATE_DEVICE)(void*)GetProcAddress(LoadLibraryA("d3d11.dll"), "D3D11CreateDevice");
    DXGI_SWAP_CHAIN_DESC d = { 0 };
    IDXGIFactory1* factory;
    memset(s, 0, sizeof *s);
    s->w = w; s->h = h;
    s->wnd = CreateWindowA("STATIC", "stand-in", WS_POPUP, 0, 0, (int)w, (int)h, NULL, NULL, NULL, NULL);   // never shown
    create(NULL, g_hardware ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &s->dev, NULL, &s->ctx);
    if (!s->dev) { printf("no Direct3D 11 device\n"); exit(1); }
    CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory);
    d.BufferDesc.Width = w; d.BufferDesc.Height = h; d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 1;
    d.OutputWindow = s->wnd; d.Windowed = TRUE;
    if (FAILED(IDXGIFactory1_CreateSwapChain(factory, (IUnknown*)s->dev, &d, &s->swap))) { printf("no swap chain\n"); exit(1); }
    IDXGIFactory1_Release(factory);
}

static void back_buffer(scene* s)
{
    ID3D11Texture2D* t;
    IDXGISwapChain_GetBuffer(s->swap, 0, &IID_ID3D11Texture2D, (void**)&t);
    ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)t, NULL, &s->bb);
    ID3D11Texture2D_Release(t);
}

static void create_scene(scene* s)
{
    static const D3D11_INPUT_ELEMENT_DESC k_static[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    static const D3D11_INPUT_ELEMENT_DESC k_skin[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    static const struct { float p[3]; UINT i, w; } verts[] = { { { -1, -1, 0 }, 0, 0xFF }, { { 0, 1, 0 }, 0, 0xFF }, { { 1, -1, 0 }, 0, 0xFF } };
    ID3DBlob *a = compile("vsStatic", "vs_4_0"), *b = compile("vsSkin", "vs_5_0"), *q = compile("vsQuad", "vs_4_0");
    ID3DBlob *p = compile("psScene", "ps_4_0"), *t = compile("psTone", "ps_5_0"), *h = compile("psHud", "ps_4_0"), *stripped;
    D3D11_TEXTURE2D_DESC d = { 0 };
    D3D11_DEPTH_STENCIL_VIEW_DESC dv = { 0 };
    D3D11_SHADER_RESOURCE_VIEW_DESC sv = { 0 };
    D3D11_DEPTH_STENCIL_DESC z = { 0 };
    D3D11_BLEND_DESC bl = { 0 };
    float bones[48] = { 0 };

    s->dev->lpVtbl->CreateVertexShader(s->dev, CODE(a), NULL, &s->vsStatic);
    s->dev->lpVtbl->CreateVertexShader(s->dev, CODE(b), NULL, &s->vsSkin);
    s->dev->lpVtbl->CreateVertexShader(s->dev, CODE(q), NULL, &s->vsQuad);
    s->dev->lpVtbl->CreatePixelShader(s->dev, CODE(p), NULL, &s->psScene);
    s->dev->lpVtbl->CreatePixelShader(s->dev, CODE(t), NULL, &s->psTone);
    D3DStripShader(CODE(h), D3DCOMPILER_STRIP_REFLECTION_DATA, &stripped);
    s->dev->lpVtbl->CreatePixelShader(s->dev, CODE(stripped), NULL, &s->psHud);
    s->dev->lpVtbl->CreateInputLayout(s->dev, k_static, 1, CODE(a), &s->ilStatic);
    s->dev->lpVtbl->CreateInputLayout(s->dev, k_skin, 3, CODE(b), &s->ilSkin);
    ID3D10Blob_Release(a); ID3D10Blob_Release(b); ID3D10Blob_Release(q); ID3D10Blob_Release(p);
    ID3D10Blob_Release(t); ID3D10Blob_Release(h); ID3D10Blob_Release(stripped);

    s->vb = buffer(s, sizeof verts, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, verts);
    s->cbView = buffer(s, 4096, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC, NULL);
    bones[0] = 0.125f; bones[1] = 0.0625f; bones[44] = 77.5f;
    s->cbBones = buffer(s, sizeof bones, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DEFAULT, bones);

    d.Width = s->w; d.Height = s->h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &s->hdrTex);
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &s->hdrCopy);
    ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)s->hdrTex, NULL, &s->hdr);
    ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)s->hdrTex, NULL, &s->hdrSrv);
    d.Format = DXGI_FORMAT_R24G8_TYPELESS;
    d.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &s->depthTex);
    dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    ID3D11Device_CreateDepthStencilView(s->dev, (ID3D11Resource*)s->depthTex, &dv, &s->dsv);
    sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels = 1;
    ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)s->depthTex, &sv, &s->depthSrv);
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.BindFlags = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &s->readback);

    z.DepthEnable = TRUE; z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; z.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    ID3D11Device_CreateDepthStencilState(s->dev, &z, &s->zWrite);
    z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ID3D11Device_CreateDepthStencilState(s->dev, &z, &s->zEqual);
    z.DepthEnable = FALSE;
    ID3D11Device_CreateDepthStencilState(s->dev, &z, &s->zOff);
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = 15;
    ID3D11Device_CreateBlendState(s->dev, &bl, &s->alpha);
    ID3D11Device_CreateDeferredContext(s->dev, 0, &s->deferred);
    back_buffer(s);
}

// Discards the buffer every time, so the same buffer holds something else at every draw.
static void set_view(scene* s, float mark, float gray)
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)s->cbView, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    memset(m.pData, 0, 4096);
    ((float*)m.pData)[0] = mark;
    ((float*)m.pData)[16] = ((float*)m.pData)[17] = ((float*)m.pData)[18] = gray;
    ((float*)m.pData)[19] = 1;
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)s->cbView, 0);
}

static void viewport(ID3D11DeviceContext* c, UINT w, UINT h, float far_depth)
{
    D3D11_VIEWPORT v = { 0 };
    v.Width = (float)w; v.Height = (float)h; v.MaxDepth = far_depth;
    ID3D11DeviceContext_RSSetViewports(c, 1, &v);
}

static void frame(scene* s, int draws, UINT* pixel)
{
    static const float black[4] = { 0 }, blue[4] = { 0.25f, 0.5f, 4, 1 };
    ID3D11DeviceContext* c = s->ctx;
    ID3D11Buffer* cbs[2];
    ID3D11ShaderResourceView* none = NULL;
    ID3D11CommandList* list = NULL;
    UINT stride = 20, zero = 0;
    float base = 1000.0f + 100.0f * (float)(s->frame % 2);
    int i;

    cbs[0] = s->cbView; cbs[1] = s->cbBones;
    viewport(c, s->w, s->h, 1);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &s->vb, &stride, &zero);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 2, cbs);

    // Depth first.
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, s->dsv);
    ID3D11DeviceContext_ClearDepthStencilView(c, s->dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zWrite, 0);
    ID3D11DeviceContext_IASetInputLayout(c, s->ilStatic);
    ID3D11DeviceContext_VSSetShader(c, s->vsStatic, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, NULL, NULL, 0);
    set_view(s, 1, 0);
    ID3D11DeviceContext_Draw(c, 3, 0);

    // Scene colour. Thousands of draws only have to be many, not large.
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &s->hdr, s->dsv);
    ID3D11DeviceContext_ClearRenderTargetView(c, s->hdr, blue);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zEqual, 0);
    ID3D11DeviceContext_PSSetShader(c, s->psScene, NULL, 0);
    if (draws > 1000) viewport(c, 16, 16, 1);
    for (i = 0; i < draws; i++) {
        set_view(s, base + (float)i, 2);
        ID3D11DeviceContext_Draw(c, 3, 0);
    }
    if (!g_drawInUse) g_drawInUse = (*(void***)c)[13];
    ID3D11DeviceContext_IASetInputLayout(c, s->ilSkin);
    ID3D11DeviceContext_VSSetShader(c, s->vsSkin, NULL, 0);
    for (i = 0; i < 3; i++) {
        set_view(s, base + 60 + (float)i, 3);
        ID3D11DeviceContext_Draw(c, 3, 0);
    }
    // The weapon: skinned, a slice of the depth range of its own.
    viewport(c, s->w, s->h, 0.125f);
    set_view(s, base + 70, 1);
    ID3D11DeviceContext_Draw(c, 3, 0);
    viewport(c, s->w, s->h, 1);

    ID3D11DeviceContext_CopyResource(c, (ID3D11Resource*)s->hdrCopy, (ID3D11Resource*)s->hdrTex);

    // Tone mapping.
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &s->bb, NULL);
    ID3D11DeviceContext_ClearRenderTargetView(c, s->bb, black);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zOff, 0);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_VSSetShader(c, s->vsQuad, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, s->psTone, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &s->hdrSrv);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &none);

    // HUD.
    ID3D11DeviceContext_OMSetBlendState(c, s->alpha, black, ~0u);
    ID3D11DeviceContext_PSSetShader(c, s->psHud, NULL, 0);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_OMSetBlendState(c, NULL, black, ~0u);

    // One draw through a deferred context.
    viewport(s->deferred, s->w, s->h, 1);
    ID3D11DeviceContext_OMSetRenderTargets(s->deferred, 1, &s->hdr, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s->deferred, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(s->deferred, s->vsQuad, NULL, 0);
    ID3D11DeviceContext_PSSetShader(s->deferred, s->psHud, NULL, 0);
    ID3D11DeviceContext_Draw(s->deferred, 3, 0);
    if (SUCCEEDED(ID3D11DeviceContext_FinishCommandList(s->deferred, FALSE, &list))) {
        ID3D11DeviceContext_ExecuteCommandList(c, list, TRUE);
        ID3D11CommandList_Release(list);
    }

    if (pixel) {
        ID3D11Texture2D* t;
        D3D11_MAPPED_SUBRESOURCE m;
        IDXGISwapChain_GetBuffer(s->swap, 0, &IID_ID3D11Texture2D, (void**)&t);
        ID3D11DeviceContext_CopyResource(c, (ID3D11Resource*)s->readback, (ID3D11Resource*)t);
        ID3D11Texture2D_Release(t);
        *pixel = 0;
        if (SUCCEEDED(ID3D11DeviceContext_Map(c, (ID3D11Resource*)s->readback, 0, D3D11_MAP_READ, 0, &m))) {
            UINT x, y;   // a checksum of the whole picture
            for (y = 0; y < s->h; y++) {
                const UINT* row = (const UINT*)((const char*)m.pData + y * m.RowPitch);
                for (x = 0; x < s->w; x++) *pixel = (*pixel ^ row[x]) * 16777619u + 1;
            }
            g_corner = *(const UINT*)m.pData;
            ID3D11DeviceContext_Unmap(c, (ID3D11Resource*)s->readback, 0);
        }
    }
    IDXGISwapChain_Present(s->swap, 0, 0);
    s->frame++;
}

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)
static ULONG destroy(scene* s, ULONG* context_left, ULONG* swap_left)
{
    ULONG left;
    DROP(s->bb); DROP(s->hdr); DROP(s->hdrTex); DROP(s->hdrCopy); DROP(s->depthTex); DROP(s->readback); DROP(s->hdrSrv);
    DROP(s->depthSrv); DROP(s->dsv); DROP(s->vsStatic); DROP(s->vsSkin); DROP(s->vsQuad); DROP(s->psScene); DROP(s->psTone);
    DROP(s->psHud); DROP(s->ilStatic); DROP(s->ilSkin); DROP(s->vb); DROP(s->cbView); DROP(s->cbBones); DROP(s->zWrite);
    DROP(s->zEqual); DROP(s->zOff); DROP(s->alpha); DROP(s->deferred);
    ID3D11DeviceContext_ClearState(s->ctx);
    ID3D11DeviceContext_Flush(s->ctx);
    *swap_left = IDXGISwapChain_Release(s->swap);
    *context_left = ID3D11DeviceContext_Release(s->ctx);
    left = ID3D11Device_Release(s->dev);
    DestroyWindow(s->wnd);
    return left;
}

static ULONG refs(void* p) { IUnknown_AddRef((IUnknown*)p); return IUnknown_Release((IUnknown*)p); }

// Draws frames until the asked trace and its files are finished.
static void run_trace(scene* s, int draws)
{
    int i;
    request();
    for (i = 0; i < 200 && state(); i++) { frame(s, draws, NULL); if (state() == 3) Sleep(20); }
    check("the trace finished", !state());
}

// ---- scenarios ----------------------------------------------------------

static double time_present(IDXGISwapChain* swap)
{
    double best = 1e9;
    int k, i;
    for (k = 0; k < 5; k++) {
        double t = now();
        for (i = 0; i < 4000; i++) IDXGISwapChain_Present(swap, 0, TESTING_PRESENT);
        t = (now() - t) / 4000 * 1e6;
        if (t < best) best = t;
    }
    return best;
}

// Draws nothing, with the shaders of the last frame still bound.
static double time_draw(ID3D11DeviceContext* c)
{
    double best = 1e9;
    int k, i;
    for (k = 0; k < 5; k++) {
        double t = now();
        for (i = 0; i < 20000; i++) ID3D11DeviceContext_Draw(c, 0, 0);
        ID3D11DeviceContext_Flush(c);
        t = (now() - t) / 20000 * 1e9;
        if (t < best) best = t;
    }
    return best;
}

static int normal(void)
{
    scene early, s;
    ULONG a, b, dev_refs, ctx_refs, left;
    int untraced;
    UINT plain, traced;
    void** table;
    double present_without, present_with, ns_idle, ns_after, t;
    char *summary, *full, *constants, *shaders, *resources, *p, mark[32];
    int i, once = 0;
    HRESULT hr;

    // Somebody was here first: a slot in the swap chain table and a jump in D3D11CreateDevice.
    write_ini(2, 1, 300, 0);
    create_device(&early, 64, 64);
    present_without = time_present(early.swap);
    g_beforeNext = (present_t)swap_slot(early.swap, 8, (void*)present_before);
    g_createNext = (PFN_D3D11_CREATE_DEVICE)jump_hook((void*)GetProcAddress(GetModuleHandleA("d3d11.dll"), "D3D11CreateDevice"),
                                                      (void*)create_before);

    load_plugin();
    create_device(&s, 640, 360);
    check("a jump hook placed before ours is still called", g_createSeen > 0);
    create_scene(&s);
    frame(&s, STATIC_DRAWS, &plain);
    ns_idle = time_draw(s.ctx);
    // And somebody after us.
    g_before = 0;
    g_afterNext = (present_t)swap_slot(s.swap, 8, (void*)present_after);
    // A jump in the draw function itself. (A slot in the context's own table would not do: Windows
    // changes Draw's slot several times per frame, and a hook there is gone after the first.)
    g_drawBeforeNext = (draw_t)jump_hook(g_drawInUse, (void*)draw_before);

    table = *(void***)s.ctx;
    dev_refs = refs(s.dev);
    ctx_refs = refs(s.ctx);
    frame(&s, STATIC_DRAWS, &plain);
    g_drawBefore = 0;
    frame(&s, STATIC_DRAWS, &plain);
    untraced = g_drawBefore;
    check("present hooks before and after ours both run, once per frame", g_before == 2 && g_after == 2);
    check("idle: the context has its own function table", *(void***)s.ctx == table);

    // The traced frame, with its picture.
    g_drawBefore = 0;
    request();
    frame(&s, STATIC_DRAWS, NULL);
    check("during a trace the context has our table", *(void***)s.ctx != table && state() == 2);
    g_drawBefore = 0;
    frame(&s, STATIC_DRAWS, &traced);
    check("a jump hook in the draw function gets the same draws with and without a trace", untraced >= STATIC_DRAWS && g_drawBefore == untraced);
    frame(&s, STATIC_DRAWS, &traced);
    check("the picture is the same with and without a trace", traced == plain);
    // Clear colour 0.25, 0.5, 4 tone mapped to 0.2, 0.33, 0.8, then half red over it.
    check("and it is the right one", (g_corner & 0xFF) == 153 && (g_corner >> 8 & 0xFF) / 2 == 21 && (g_corner >> 16 & 0xFF) == 102);
    for (i = 0; i < 200 && state(); i++) Sleep(20);
    check("the trace finished", !state());
    check("afterwards the context has its own function table again", *(void***)s.ctx == table);
    ID3D11DeviceContext_Flush(s.ctx);
    check("no references left on device and context", refs(s.dev) == dev_refs && refs(s.ctx) == ctx_refs);

    summary = trace_file("summary.txt");
    full = trace_file("frame.txt");
    constants = trace_file("constants.txt");
    shaders = trace_file("shaders.txt");
    resources = trace_file("resources.txt");
    check("all files are there", summary && full && constants && shaders && resources);
    if (!summary || !full || !constants || !shaders || !resources) return 1;
    check("two frames", count_of(summary, "==== Present") == 2 && count_of(full, "==== Present") == 2);
    check("depth pass: D24 target, clear 1, LESS_EQUAL write", strstr(summary, "R24G8_TYPELESS 640x360 as D24_UNORM_S8_UINT") &&
          strstr(summary, "depth=1 (1)") && strstr(summary, "LESS_EQUAL write (1)"));
    check("scene pass: float target, 44 draws, 4 skinned", count_of(summary, "R16G16B16A16_FLOAT 640x360 | depth=") == 2 &&
          count_of(summary, "draws=44 SKINNED=4") == 2);
    check("weapon: a viewport of its own", count_of(summary, "z0..0.125 (1)") == 2);
    check("tone mapping: the hint names the pass and it reads the float target", strstr(summary, "float to display format") != NULL);
    check("HUD: blended draw to the back buffer", count_of(summary, "blend off (1); srcA,1-srcA,+ a:1,0,+ (1)") == 2 &&
          strstr(summary, "BACKBUFFER | draws=2"));
    check("the copy is listed", count_of(full, "CopyResource") >= 2);
    check("the deferred context is reported", strstr(summary, "deferred contexts made so far: 1") && strstr(full, "ExecuteCommandList") &&
          strstr(summary, "2 command lists"));
    check("full log: one line per draw", count_of(full, " Draw n=") == 2 * (STATIC_DRAWS + 7));
    check("input layouts", strstr(shaders, "BLENDINDICES0 R8G8B8A8_UINT slot0+12") && strstr(shaders, "(bones)"));
    check("stripped shader recognised", strstr(shaders, "names=stripped") && strstr(shaders, "names=yes"));
    check("variable names in the constants", strstr(constants, "ViewProjection") && strstr(constants, "BoneRows[11]") && strstr(constants, "77.5"));
    // The same dynamic buffer had other content at every draw. First 24 draws of the pass only.
    for (i = 0; i < 24; i++) {
        sprintf_s(mark, sizeof mark, " %d ", 1000 + i);
        once += count_of(constants, mark) == 1;
        sprintf_s(mark, sizeof mark, " %d ", 1100 + i);
        once += count_of(constants, mark) == 1;
    }
    check("constants as they were at each draw, once each", once == 48);
    check("no constants after the limit", !strstr(constants, " 1030 "));
    check("constants of the skinned draws and the weapon", strstr(constants, " 1062 ") && strstr(constants, " 1070 "));
    check("bytecode and listings of the 6 used shaders", files_in("shaders\\*.dxbc") == 6 && files_in("shaders\\*.txt") == 6);
    check("pictures: scene, depth, back buffer", files_in("pictures\\*R16G16B16A16_FLOAT.raw") == 2 &&
          files_in("pictures\\*depth.raw") == 2 && files_in("pictures\\*R8G8B8A8_UNORM.raw") == 2);
    free(summary); free(full); free(constants); free(shaders); free(resources);

    // Resizing in the middle of a trace.
    request();
    frame(&s, STATIC_DRAWS, NULL);
    ID3D11DeviceContext_OMSetRenderTargets(s.ctx, 0, NULL, NULL);
    DROP(s.bb);
    ID3D11DeviceContext_ClearState(s.ctx);
    ID3D11DeviceContext_Flush(s.ctx);
    hr = IDXGISwapChain_ResizeBuffers(s.swap, 1, 640, 360, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    check("resizing during a trace works and ends it", SUCCEEDED(hr) && state() != 2 && log_has("the swap chain is resized"));
    back_buffer(&s);
    while (state()) Sleep(20);

    // Cost. A large frame first.
    t = now();
    frame(&s, 3000, NULL);
    printf("        a frame of 3000 draws: %.1f ms,", (now() - t) * 1000);
    request();
    frame(&s, 1, NULL);
    t = now();
    frame(&s, 3000, NULL);
    printf(" while traced with pictures: %.1f ms\n", (now() - t) * 1000);
    frame(&s, 1, NULL);
    while (state()) Sleep(20);
    ns_after = time_draw(s.ctx);
    present_with = time_present(early.swap);
    printf("        Present (test only): %.2f us without any hook, %.2f us with ours and two others\n", present_without, present_with);
    printf("        Draw: %.0f ns before the first trace, %.0f ns after one (and with the hook of the test)\n", ns_idle, ns_after);
    check("idle cost of a present below 20 us", present_with - present_without < 20);

    // Somebody hooks the context while ours are in place: they must keep getting their calls.
    request();
    frame(&s, 1, NULL);
    g_drawAfterNext = (draw_t)swap_slot(s.ctx, 13, (void*)draw_after);
    frame(&s, 1, NULL);
    frame(&s, 1, NULL);
    while (state()) Sleep(20);
    g_drawAfter = 0;
    frame(&s, 1, &traced);
    check("a draw hook placed during a trace is not lost", g_drawAfter == 8 && log_has("another program hooked the context after us"));
    run_trace(&s, 1);
    p = trace_file("summary.txt");
    check("and the next trace still works", p && count_of(p, "draws=5 SKINNED=4") == 2);
    free(p);

    left = destroy(&s, &a, &b);
    printf("        references at the end: device %lu, context %lu, swap chain %lu\n", left, a, b);
    check("everything is released", !left && !a && !b);
    destroy(&early, &a, &b);
    return g_failed;
}

// The device and its shaders exist before the plugin does.
static int late(void)
{
    scene s;
    ULONG a, b;
    char *p, *q;
    write_ini(1, 0, 300, 1);
    create_device(&s, 320, 180);
    create_scene(&s);
    frame(&s, 2, NULL);
    load_plugin();
    Sleep(2500);
    run_trace(&s, 2);
    p = trace_file("summary.txt");
    q = trace_file("shaders.txt");
    check("a device made before the plugin is found", p && strstr(p, "draws=6"));
    check("its shaders are marked as unknown", q && strstr(q, "made before the plugin"));
    check("no pictures when they are off", !files_in("pictures"));
    free(p); free(q);
    check("everything is released", !destroy(&s, &a, &b));
    return g_failed;
}

static int refuse(void)
{
    scene s;
    char before[MAX_PATH] = "", after[MAX_PATH] = "";
    ULONG a, b;
    write_ini(1, 1, 4000, 0);
    last_trace(before);
    load_plugin();
    create_device(&s, 320, 180);
    create_scene(&s);
    request();
    frame(&s, 2, NULL);
    frame(&s, 2, NULL);
    last_trace(after);
    check("no trace with too little address space", !state() && log_has("refused") && !strcmp(before, after));
    destroy(&s, &a, &b);
    return g_failed;
}

// A 3840x2160 frame with pictures: how much address space does the trace need?
static volatile LONG g_watch;
static volatile UINT64 g_lowest;
static DWORD WINAPI watch(LPVOID p)
{
    MEMORYSTATUSEX ms;
    (void)p;
    ms.dwLength = sizeof ms;
    while (g_watch) {
        GlobalMemoryStatusEx(&ms);
        if (ms.ullAvailVirtual < g_lowest) g_lowest = ms.ullAvailVirtual;
        Sleep(0);
    }
    return 0;
}

static int large(void)
{
    scene s;
    MEMORYSTATUSEX ms;
    HANDLE h;
    ULONG a, b;
    UINT used;
    double t;
    write_ini(1, 1, 300, 0);
    load_plugin();
    create_device(&s, 3840, 2160);
    create_scene(&s);
    frame(&s, 2, NULL);
    frame(&s, 2, NULL);
    Sleep(200);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatusEx(&ms);
    g_lowest = ms.ullAvailVirtual;
    g_watch = 1;
    h = CreateThread(NULL, 0, watch, NULL, 0, NULL);
    t = now();
    request();
    frame(&s, 2, NULL);
    frame(&s, 2, NULL);
    t = now() - t;
    while (state()) Sleep(10);
    g_watch = 0;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    used = (UINT)((ms.ullAvailVirtual - g_lowest) >> 20);
    printf("        3840x2160 with %d pictures: %.0f ms, %u MB of address space at most\n", files_in("pictures\\*.raw"), t * 1000, used);
    // The software renderer keeps all "video memory" in the process.
    check("a trace with pictures at 3840x2160 stays below 48 MB (80 in software)", used < (g_hardware ? 48u : 80u) && files_in("pictures\\*.raw") == 3);
    destroy(&s, &a, &b);
    return g_failed;
}

// The plugin must do nothing in a program with another name.
static int other_name(void)
{
    char log[MAX_PATH];
    scene s;
    void* slot;
    ULONG a, b;
    sprintf_s(log, MAX_PATH, "%s\\bioshock_infinite_dlaa.log", g_folder);
    DeleteFileA(log);
    create_device(&s, 64, 64);
    slot = (*(void***)s.swap)[8];
    load_plugin();
    ID3D11Device_AddRef(s.dev);
    ID3D11Device_Release(s.dev);
    check("nothing is hooked or written in another program", slot == (*(void***)s.swap)[8] &&
          GetFileAttributesA(log) == INVALID_FILE_ATTRIBUTES && *(unsigned char*)(void*)GetProcAddress(GetModuleHandleA("d3d11.dll"), "D3D11CreateDevice") != 0xE9);
    destroy(&s, &a, &b);
    return g_failed;
}

static int run(const char* exe, const char* name)
{
    char command[2 * MAX_PATH];
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    printf("%s\n", name);
    fflush(stdout);
    sprintf_s(command, sizeof command, "\"%s\" %s%s", exe, name, g_hardware ? " hardware" : "");
    if (!CreateProcessA(exe, command, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return 1;
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_TIMEOUT) { printf("  FAIL  it hangs\n"); TerminateProcess(pi.hProcess, 1); }
    GetExitCodeProcess(pi.hProcess, &code);
    if (code > 1) printf("  FAIL  exit code 0x%08lX\n", code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code != 0;
}

int main(int argc, char** argv)
{
    char exe[MAX_PATH], other[MAX_PATH];
    char* slash;
    int bad = 0;
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    strcpy_s(g_folder, MAX_PATH, exe);
    slash = strrchr(g_folder, '\\');
    if (slash) *slash = 0;
    g_hardware = !strcmp(argv[argc - 1], "hardware");
    argc -= g_hardware;
    if (argc > 1) {
        if (!strcmp(argv[1], "normal")) return normal();
        if (!strcmp(argv[1], "late")) return late();
        if (!strcmp(argv[1], "refuse")) return refuse();
        if (!strcmp(argv[1], "large")) return large();
        if (!strcmp(argv[1], "other")) return other_name();
        return 1;
    }
    bad |= run(exe, "normal");
    bad |= run(exe, "late");
    bad |= run(exe, "refuse");
    bad |= run(exe, "large");
    sprintf_s(other, MAX_PATH, "%s\\other.exe", g_folder);
    CopyFileA(exe, other, FALSE);
    bad |= run(other, "other");
    printf(bad ? "FAILED\n" : "all passed\n");
    return bad;
}
