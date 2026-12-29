// Elizabeth's tears bring things that the game draws as TV static: grey, times a noise that jumps in every frame. DLSS
// takes such a thing for flicker and smooths it away. So it never sees the static:
//
// 1. The game's draw into the scene gets a copy of its shader without the static. DLSS has a clean surface, with
//    its edges and its motion.
// 2. The same draw goes twice more into a texture of our own: with the static added, without it subtracted. What is
//    left is only what the static does, however strong the game makes it.
// 3. After DLSS that is added to the finished picture.
//
// Tears that are not open yet, what is seen in them and the beam are translucent: blended by an alpha without static. There
// both draws of step 2 are weighed with that alpha, which again leaves just what the static does. One more draw before them
// weakens the static of what is behind, as the game's draw does. When the static is in
// the alpha too (the unstable tears), it depends on what is behind, and the game's draw is left alone.
#include "tear_static.h"
#include "context_state.h"
#include "corner_shader.h"
#include "plugin.h"
#include "shader_store.h"
#include <stdlib.h>
#include <string.h>
// Made from tear_static.hlsl by build-game.ps1
#include "tear_static_corner.h"
#include "tear_static_same.h"
#include "tear_static_larger.h"
#include "tear_static_black.h"

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)
#define MOST_SHADERS 128

typedef struct { float scale[2]; int size[2]; } constants;

static struct {
    ID3D11Device* device;
    UINT width, height, full_width, full_height;
    ID3D11Texture2D* t;
    ID3D11RenderTargetView* to;
    ID3D11ShaderResourceView* from;
    ID3D11VertexShader* corner;
    ID3D11PixelShader *same, *larger, *black;
    ID3D11Buffer* constants;
    ID3D11BlendState *add, *subtract, *at_least, *add_part, *subtract_part, *behind;   // "part": times the alpha; "behind": what is there, times the rest
    ID3D11DepthStencilState *equal, *none;
    ID3D11RasterizerState* raster;
    struct { int record; ID3D11PixelShader* clean; } shader[MOST_SHADERS];
    int shaders;
} g;
static int g_record = -1, g_used, g_failed;
static int g_reached, g_ready;     // the insert point: in this frame, in the last one. Without it the static would be gone
static unsigned g_things;

// What the draw had, while ours are under way.
static struct {
    ID3D11DeviceContext* c;
    ID3D11PixelShader *noisy, *clean;
    ID3D11RenderTargetView* target[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
    ID3D11DepthStencilView* depth;
    ID3D11BlendState* blend;
    ID3D11DepthStencilState* state;
    float factor[4];
    UINT mask, ref;
    int step, blended, weaken;
} g_draw;

void tear_shader(int record) { g_record = record; }
int tear_expected(void) { return g_record >= 0 && g_ready && !g_failed; }

void tear_close(void)
{
    int i;
    if (!g.device) return;
    for (i = 0; i < g.shaders; i++) DROP(g.shader[i].clean);
    DROP(g.t); DROP(g.to); DROP(g.from); DROP(g.corner); DROP(g.same); DROP(g.larger); DROP(g.black); DROP(g.constants);
    DROP(g.add); DROP(g.subtract); DROP(g.at_least); DROP(g.add_part); DROP(g.subtract_part); DROP(g.behind); DROP(g.equal); DROP(g.none); DROP(g.raster);
    DROP(g.device);
    memset(&g, 0, sizeof g);
    g_used = 0;
}

static int make_blend(ID3D11Device* d, D3D11_BLEND_OP op, D3D11_BLEND source, D3D11_BLEND there, ID3D11BlendState** out)
{
    D3D11_BLEND_DESC b = { 0 };
    b.RenderTarget[0].BlendEnable = TRUE;
    b.RenderTarget[0].SrcBlend = b.RenderTarget[0].DestBlend = b.RenderTarget[0].SrcBlendAlpha = b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    b.RenderTarget[0].SrcBlend = source;
    b.RenderTarget[0].DestBlend = there;
    b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = op;
    b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    return SUCCEEDED(ID3D11Device_CreateBlendState(d, &b, out));
}

static int open_for(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height)
{
    ID3D11Device* d = NULL;
    D3D11_TEXTURE2D_DESC t = { 0 };
    D3D11_BUFFER_DESC b = { sizeof(constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_DEPTH_STENCIL_DESC z = { 0 };
    D3D11_RASTERIZER_DESC r = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    int same;
    ID3D11DeviceContext_GetDevice(c, &d);
    same = d == g.device && width == g.width && height == g.height && full_width == g.full_width && full_height == g.full_height;
    if (same) { DROP(d); return 1; }
    tear_close();
    g.device = d;
    g.width = width; g.height = height; g.full_width = full_width; g.full_height = full_height;
    // As large as the game's depth, or it cannot be used with it.
    t.Width = full_width; t.Height = full_height; t.MipLevels = t.ArraySize = t.SampleDesc.Count = 1;
    t.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    z.DepthFunc = D3D11_COMPARISON_EQUAL;
    r.DepthClipEnable = TRUE;
    if (FAILED(ID3D11Device_CreateTexture2D(d, &t, NULL, &g.t)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(d, (ID3D11Resource*)g.t, NULL, &g.to)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(d, (ID3D11Resource*)g.t, NULL, &g.from)) ||
        FAILED(ID3D11Device_CreateVertexShader(d, k_tear_static_corner, sizeof k_tear_static_corner, NULL, &g.corner)) ||
        FAILED(ID3D11Device_CreatePixelShader(d, k_tear_static_same, sizeof k_tear_static_same, NULL, &g.same)) ||
        FAILED(ID3D11Device_CreatePixelShader(d, k_tear_static_larger, sizeof k_tear_static_larger, NULL, &g.larger)) ||
        FAILED(ID3D11Device_CreatePixelShader(d, k_tear_static_black, sizeof k_tear_static_black, NULL, &g.black)) ||
        FAILED(ID3D11Device_CreateBuffer(d, &b, NULL, &g.constants)) ||
        !make_blend(d, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ONE, &g.add) || !make_blend(d, D3D11_BLEND_OP_REV_SUBTRACT, D3D11_BLEND_ONE, D3D11_BLEND_ONE, &g.subtract) ||
        !make_blend(d, D3D11_BLEND_OP_MAX, D3D11_BLEND_ONE, D3D11_BLEND_ONE, &g.at_least) || !make_blend(d, D3D11_BLEND_OP_ADD, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE, &g.add_part) ||
        !make_blend(d, D3D11_BLEND_OP_REV_SUBTRACT, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE, &g.subtract_part) ||
        !make_blend(d, D3D11_BLEND_OP_ADD, D3D11_BLEND_ZERO, D3D11_BLEND_INV_SRC_ALPHA, &g.behind) ||
        FAILED(ID3D11Device_CreateDepthStencilState(d, &z, &g.none)) ||
        (z.DepthEnable = TRUE, FAILED(ID3D11Device_CreateDepthStencilState(d, &z, &g.equal))) ||
        FAILED(ID3D11Device_CreateRasterizerState(d, &r, &g.raster))) {
        tear_close();
        g_failed = 1;
        logf_("tears: the textures for their static cannot be made, DLSS smooths it");
        return 0;
    }
    logf_("tears: static, %ux%u in %ux%u", width, height, full_width, full_height);
    return 1;
}

static ID3D11PixelShader* clean_shader(int record)
{
    shader_record s;
    void *code, *clean = NULL;
    ID3D11PixelShader* made = NULL;
    UINT size = 0;
    int i;
    for (i = 0; i < g.shaders; i++) if (g.shader[i].record == record) return g.shader[i].clean;
    if (i == MOST_SHADERS || !shaders_get(record, &s)) return NULL;
    code = malloc(s.size);
    if (code && shaders_read(record, code)) clean = corner_static_clean(code, s.size, g.width, g.height, g.full_width, g.full_height, &size);
    if (clean && FAILED(ID3D11Device_CreatePixelShader(g.device, clean, size, NULL, &made))) made = NULL;
    logf_("tears: shader %016llx %s", s.hash, made ? "keeps its static" : "is not as expected, DLSS smooths its static");
    free(clean);
    free(code);
    g.shader[i].record = record;
    g.shader[i].clean = made;
    g.shaders++;
    return made;
}

// Into the scene's colour: TEAR_SOLID with depth, TEAR_BLENDED mixed with what is there by its alpha, 0 anything else.
static int is_scene(ID3D11DeviceContext* c, UINT full_width, UINT full_height)
{
    ID3D11RenderTargetView* target = NULL;
    ID3D11DepthStencilView* depth = NULL;
    ID3D11DepthStencilState* state = NULL;
    ID3D11BlendState* blend = NULL;
    ID3D11Resource* r = NULL;
    ID3D11Texture2D* t = NULL;
    D3D11_TEXTURE2D_DESC d = { 0 };
    D3D11_DEPTH_STENCIL_DESC z = { 0 };
    D3D11_BLEND_DESC b = { 0 };
    float factor[4];
    UINT mask, ref;
    int kind = 0;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &target, &depth);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &state, &ref);
    ID3D11DeviceContext_OMGetBlendState(c, &blend, factor, &mask);
    if (target) ID3D11RenderTargetView_GetResource(target, &r);
    if (r) ID3D11Resource_QueryInterface(r, &IID_ID3D11Texture2D, (void**)&t);
    if (t) ID3D11Texture2D_GetDesc(t, &d);
    if (state) ID3D11DepthStencilState_GetDesc(state, &z);
    if (blend) ID3D11BlendState_GetDesc(blend, &b);
    if (target && depth && d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d.Width == full_width && d.Height == full_height && d.SampleDesc.Count == 1 && z.DepthEnable) {
        const D3D11_RENDER_TARGET_BLEND_DESC* one = &b.RenderTarget[0];
        if (!one->BlendEnable) kind = z.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL ? TEAR_SOLID : 0;
        else if (one->SrcBlend == D3D11_BLEND_SRC_ALPHA && one->DestBlend == D3D11_BLEND_INV_SRC_ALPHA && one->BlendOp == D3D11_BLEND_OP_ADD &&
                 z.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ZERO) kind = TEAR_BLENDED;
    }
    DROP(target); DROP(depth); DROP(state); DROP(blend); DROP(r); DROP(t);
    return kind;
}

int tear_begin(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height)
{
    ID3D11PixelShader* clean;
    shader_record s;
    int kind = is_scene(c, full_width, full_height);
    if (!kind || !shaders_get(g_record, &s) || !(s.tear & kind) || !open_for(c, width, height, full_width, full_height)) return 0;
    clean = clean_shader(g_record);
    if (!clean) return 0;
    memset(&g_draw, 0, sizeof g_draw);
    g_draw.c = c;
    g_draw.clean = clean;
    g_draw.blended = kind == TEAR_BLENDED;
    // The bound one is the game's, or the one for a scene in the corner.
    ID3D11DeviceContext_PSGetShader(c, &g_draw.noisy, NULL, NULL);
    ID3D11DeviceContext_PSSetShader(c, clean, NULL, 0);
    return 1;
}

int tear_next(void)
{
    static const float none[4] = { 0, 0, 0, 0 };
    ID3D11DeviceContext* c = g_draw.c;
    if (!g_draw.step++) {
        g_draw.weaken = g_draw.blended && g_used;      // there is static behind it already
        ID3D11DeviceContext_OMGetRenderTargets(c, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, g_draw.target, &g_draw.depth);
        ID3D11DeviceContext_OMGetBlendState(c, &g_draw.blend, g_draw.factor, &g_draw.mask);
        ID3D11DeviceContext_OMGetDepthStencilState(c, &g_draw.state, &g_draw.ref);
        if (!g_used) {      // the first one of this frame; a clear obeys the predicate of the draw
            ID3D11Predicate* p = NULL;
            BOOL value;
            ID3D11DeviceContext_GetPredication(c, &p, &value);
            if (p) ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
            ID3D11DeviceContext_ClearRenderTargetView(c, g.to, none);
            if (p) ID3D11DeviceContext_SetPredication(c, p, value);
            DROP(p);
            g_used = 1;
        }
        // Only the pixels that the game's own draw has just made: their depth is there. A translucent one leaves none, and
        // the game's own test says again where it is seen.
        ID3D11DeviceContext_OMSetRenderTargets(c, 1, &g.to, g_draw.depth);
        if (!g_draw.blended) ID3D11DeviceContext_OMSetDepthStencilState(c, g.equal, 0);
        ID3D11DeviceContext_PSSetShader(c, g_draw.noisy, NULL, 0);
        if (g_draw.weaken) { ID3D11DeviceContext_OMSetBlendState(c, g.behind, none, ~0u); return 1; }
    }
    if (g_draw.step == 1 + g_draw.weaken) { ID3D11DeviceContext_OMSetBlendState(c, g_draw.blended ? g.add_part : g.add, none, ~0u); return 1; }
    if (g_draw.step > 2 + g_draw.weaken) return 0;
    ID3D11DeviceContext_OMSetBlendState(c, g_draw.blended ? g.subtract_part : g.subtract, none, ~0u);
    ID3D11DeviceContext_PSSetShader(c, g_draw.clean, NULL, 0);
    return 1;
}

void tear_end(void)
{
    ID3D11DeviceContext* c = g_draw.c;
    int i;
    if (!c) return;
    if (g_draw.step) {
        ID3D11DeviceContext_OMSetRenderTargets(c, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, g_draw.target, g_draw.depth);
        ID3D11DeviceContext_OMSetBlendState(c, g_draw.blend, g_draw.factor, g_draw.mask);
        ID3D11DeviceContext_OMSetDepthStencilState(c, g_draw.state, g_draw.ref);
    }
    ID3D11DeviceContext_PSSetShader(c, g_draw.noisy, NULL, 0);
    for (i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++) DROP(g_draw.target[i]);
    DROP(g_draw.depth); DROP(g_draw.blend); DROP(g_draw.state); DROP(g_draw.noisy);
    g_draw.c = NULL;
    g_things++;
}

static void add_all(ID3D11DeviceContext* c, ID3D11RenderTargetView* to)
{
    static const float none[4] = { 0, 0, 0, 0 };
    D3D11_VIEWPORT all = { 0 };
    ID3D11ShaderResourceView* no_view = NULL;
    constants k;
    k.scale[0] = (float)g.width / g.full_width; k.scale[1] = (float)g.height / g.full_height;
    k.size[0] = (int)g.width; k.size[1] = (int)g.height;
    all.Width = (float)g.full_width; all.Height = (float)g.full_height; all.MaxDepth = 1;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g.constants, 0, NULL, &k, 0, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &no_view);     // the picture itself is bound there
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &to, NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g.none, 0);
    ID3D11DeviceContext_RSSetState(c, g.raster);
    ID3D11DeviceContext_RSSetViewports(c, 1, &all);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g.corner, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g.constants);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &g.from);
    ID3D11DeviceContext_PSSetShader(c, g.width == g.full_width && g.height == g.full_height ? g.same : g.larger, NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(c, g.add, none, ~0u);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_PSSetShader(c, g.black, NULL, 0);
    ID3D11DeviceContext_OMSetBlendState(c, g.at_least, none, ~0u);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL);
}

void tear_add(ID3D11DeviceContext* c, ID3D11Texture2D* color)
{
    static context_state s;     // one thread
    ID3D11RenderTargetView* to = NULL;
    ID3D11Predicate* p = NULL;
    D3D11_TEXTURE2D_DESC d;
    BOOL value;
    g_reached = 1;
    if (!g_used || !g.device) return;
    g_used = 0;
    ID3D11Texture2D_GetDesc(color, &d);
    if (d.Width != g.full_width || d.Height != g.full_height || FAILED(ID3D11Device_CreateRenderTargetView(g.device, (ID3D11Resource*)color, NULL, &to))) return;
    ID3D11DeviceContext_GetPredication(c, &p, &value);
    if (p) ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    context_save(c, &s);
    __try { add_all(c, to); }
    __finally {
        context_restore(c, &s);
        if (p) ID3D11DeviceContext_SetPredication(c, p, value);
        DROP(p);
        DROP(to);
    }
}

void tear_frame_end(void)
{
    g_ready = g_reached;
    g_reached = g_used = 0;
    g_record = -1;
}

unsigned tear_counted(void) { unsigned n = g_things; g_things = 0; return n; }
