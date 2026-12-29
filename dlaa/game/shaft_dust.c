// The dust in a light shaft is no particles. The shaft is a mesh, and its shader adds two layers of a small picture of
// dust that slide over it, each at its own speed. Nothing tells DLSS that they move, and two layers cannot share one
// motion vector, so it takes the grains for flicker: in a test it kept 27 to 44 % of them. So it never sees them:
//
// 1. The game's draw into the scene gets a copy of its shader without the dust. The soft mist stays in the scene.
// 2. The same draw goes once more into a texture of our own, with the dust alone. That one is drawn at full size, without
//    jitter and with the game's own sharpness of textures, so the dust is as with DLSS off in every mode.
// 3. After DLSS that is added to the finished picture, as the game adds the shaft to the scene.
//
// The second draw has no depth buffer of the right size. It needs none: the shader reads the scene's depth itself and
// fades to nothing in front of what is there.
#include "shaft_dust.h"
#include "context_state.h"
#include "corner_shader.h"
#include "plugin.h"
#include "shader_store.h"
#include "texture_bias.h"
#include <stdlib.h>
#include <string.h>
// Made from shaft_dust.hlsl by build-game.ps1
#include "shaft_dust_corner.h"
#include "shaft_dust_dust.h"

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)
#define MOST_SHADERS 16
#define SAMPLERS 8
#define TARGETS_ D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT
#define RECTS D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE

static struct {
    ID3D11Device* device;
    UINT full_width, full_height;
    ID3D11Texture2D* t;
    ID3D11RenderTargetView* to;
    ID3D11ShaderResourceView* from;
    ID3D11VertexShader* corner;
    ID3D11PixelShader* same;
    ID3D11BlendState* add;
    ID3D11DepthStencilState* none;
    ID3D11RasterizerState* raster;
    struct { int record; ID3D11PixelShader *mist, *dust; } shader[MOST_SHADERS];
    int shaders;
    struct { ID3D11SamplerState *game, *ours; } sampler[SAMPLERS];   // without the bias for a small scene
    float bias;
} g;
static int g_record = -1, g_used, g_failed;
static int g_reached, g_ready;     // the insert point: in this frame, in the last one. Without it the dust would be gone
static unsigned g_shafts;

// What the draw had, while ours is under way.
static struct {
    ID3D11DeviceContext* c;
    ID3D11PixelShader *game, *dust;
    float scale[2], jitter[2];
    int changed;                   // everything below is to be put back
    ID3D11RenderTargetView* target[TARGETS_];
    ID3D11DepthStencilView* depth;
    ID3D11BlendState* blend;
    ID3D11DepthStencilState* state;
    ID3D11SamplerState* sampler[SAMPLERS];
    D3D11_VIEWPORT view[RECTS];
    D3D11_RECT rect[RECTS];
    float factor[4];
    UINT mask, ref, views, rects;
} g_draw;

void dust_shader(int record) { g_record = record; }
int dust_expected(void) { return g_record >= 0 && g_ready && !g_failed; }

static void drop_samplers(void)
{
    int i;
    for (i = 0; i < SAMPLERS; i++) { DROP(g.sampler[i].game); DROP(g.sampler[i].ours); }
}

void dust_close(void)
{
    int i;
    if (!g.device) return;
    for (i = 0; i < g.shaders; i++) { DROP(g.shader[i].mist); DROP(g.shader[i].dust); }
    drop_samplers();
    DROP(g.t); DROP(g.to); DROP(g.from); DROP(g.corner); DROP(g.same); DROP(g.add); DROP(g.none); DROP(g.raster);
    DROP(g.device);
    memset(&g, 0, sizeof g);
    g_used = 0;
}

static int open_for(ID3D11DeviceContext* c, UINT full_width, UINT full_height)
{
    ID3D11Device* d = NULL;
    D3D11_TEXTURE2D_DESC t = { 0 };
    D3D11_BLEND_DESC b = { 0 };
    D3D11_DEPTH_STENCIL_DESC z = { 0 };
    D3D11_RASTERIZER_DESC r = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    int same;
    ID3D11DeviceContext_GetDevice(c, &d);
    same = d == g.device && full_width == g.full_width && full_height == g.full_height;
    if (same) { DROP(d); return 1; }
    dust_close();
    g.device = d;
    g.full_width = full_width; g.full_height = full_height;
    t.Width = full_width; t.Height = full_height; t.MipLevels = t.ArraySize = t.SampleDesc.Count = 1;
    t.Format = DXGI_FORMAT_R11G11B10_FLOAT;      // light is never below 0
    t.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    b.RenderTarget[0].BlendEnable = TRUE;
    b.RenderTarget[0].SrcBlend = b.RenderTarget[0].DestBlend = b.RenderTarget[0].SrcBlendAlpha = b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    r.DepthClipEnable = TRUE;
    if (FAILED(ID3D11Device_CreateTexture2D(d, &t, NULL, &g.t)) ||
        FAILED(ID3D11Device_CreateRenderTargetView(d, (ID3D11Resource*)g.t, NULL, &g.to)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(d, (ID3D11Resource*)g.t, NULL, &g.from)) ||
        FAILED(ID3D11Device_CreateVertexShader(d, k_shaft_dust_corner, sizeof k_shaft_dust_corner, NULL, &g.corner)) ||
        FAILED(ID3D11Device_CreatePixelShader(d, k_shaft_dust_dust, sizeof k_shaft_dust_dust, NULL, &g.same)) ||
        FAILED(ID3D11Device_CreateBlendState(d, &b, &g.add)) || FAILED(ID3D11Device_CreateDepthStencilState(d, &z, &g.none)) ||
        FAILED(ID3D11Device_CreateRasterizerState(d, &r, &g.raster))) {
        dust_close();
        g_failed = 1;
        logf_("dust: the texture for it cannot be made, DLSS softens it");
        return 0;
    }
    logf_("dust: in light shafts, drawn at %ux%u and added after DLSS", full_width, full_height);
    return 1;
}

static ID3D11PixelShader* part_of(const void* code, UINT size, int dust)
{
    ID3D11PixelShader* made = NULL;
    void* part = corner_dust_part(code, size, dust);
    if (part && FAILED(ID3D11Device_CreatePixelShader(g.device, part, size, NULL, &made))) made = NULL;
    free(part);
    return made;
}

// The number of the shader in g.shader, -1 when it cannot be taken apart.
static int shader_parts(int record)
{
    shader_record s;
    void* code;
    int i;
    for (i = 0; i < g.shaders; i++) if (g.shader[i].record == record) return g.shader[i].dust ? i : -1;
    if (i == MOST_SHADERS || !shaders_get(record, &s)) return -1;
    code = malloc(s.size);
    if (code && !s.uses_place && shaders_read(record, code)) {   // such a one would have to fit the corner as well; there is none
        g.shader[i].mist = part_of(code, s.size, 0);
        g.shader[i].dust = part_of(code, s.size, 1);
    }
    free(code);
    if (!g.shader[i].mist || !g.shader[i].dust) { DROP(g.shader[i].mist); DROP(g.shader[i].dust); }
    logf_("dust: shader %016llx %s", s.hash, g.shader[i].dust ? "keeps its dust" : "is not as expected, DLSS softens its dust");
    g.shader[i].record = record;
    g.shaders++;
    return g.shader[i].dust ? i : -1;
}

// Added to the scene's colour, tested against its depth, and nothing else.
static int is_added(ID3D11DeviceContext* c, UINT full_width, UINT full_height)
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
    const D3D11_RENDER_TARGET_BLEND_DESC* one = &b.RenderTarget[0];
    float factor[4];
    UINT mask, ref;
    int good;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &target, &depth);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &state, &ref);
    ID3D11DeviceContext_OMGetBlendState(c, &blend, factor, &mask);
    if (target) ID3D11RenderTargetView_GetResource(target, &r);
    if (r) ID3D11Resource_QueryInterface(r, &IID_ID3D11Texture2D, (void**)&t);
    if (t) ID3D11Texture2D_GetDesc(t, &d);
    if (state) ID3D11DepthStencilState_GetDesc(state, &z);
    if (blend) ID3D11BlendState_GetDesc(blend, &b);
    good = target && depth && d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d.Width == full_width && d.Height == full_height && d.SampleDesc.Count == 1 &&
           state && z.DepthEnable && z.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ZERO &&
           one->BlendEnable && one->SrcBlend == D3D11_BLEND_ONE && one->DestBlend == D3D11_BLEND_ONE && one->BlendOp == D3D11_BLEND_OP_ADD;
    DROP(target); DROP(depth); DROP(state); DROP(blend); DROP(r); DROP(t);
    return good;
}

int dust_begin(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height, const float jitter[2])
{
    int i;
    if (!width || !height || !is_added(c, full_width, full_height) || !open_for(c, full_width, full_height)) return 0;
    i = shader_parts(g_record);
    if (i < 0) return 0;
    memset(&g_draw, 0, sizeof g_draw);
    g_draw.c = c;
    g_draw.dust = g.shader[i].dust;
    g_draw.scale[0] = (float)full_width / width; g_draw.scale[1] = (float)full_height / height;
    g_draw.jitter[0] = jitter[0]; g_draw.jitter[1] = jitter[1];
    ID3D11DeviceContext_PSGetShader(c, &g_draw.game, NULL, NULL);
    ID3D11DeviceContext_PSSetShader(c, g.shader[i].mist, NULL, 0);
    return 1;
}

// While the scene is small its textures are made sharper (texture_bias.c). At full size that would be too sharp.
static ID3D11SamplerState* as_at_full_size(ID3D11SamplerState* s, float bias)
{
    D3D11_SAMPLER_DESC d;
    int i;
    if (!s || bias == 0) return s;
    if (bias != g.bias) { drop_samplers(); g.bias = bias; }
    for (i = 0; i < SAMPLERS && g.sampler[i].game; i++) if (g.sampler[i].game == s) return g.sampler[i].ours;
    if (i == SAMPLERS) { drop_samplers(); i = 0; }
    ID3D11SamplerState_GetDesc(s, &d);
    d.MipLODBias -= bias;
    if (FAILED(ID3D11Device_CreateSamplerState(g.device, &d, &g.sampler[i].ours))) return s;
    ID3D11SamplerState_AddRef(s);
    g.sampler[i].game = s;
    return g.sampler[i].ours;
}

static void clear(ID3D11DeviceContext* c)      // a clear obeys the predicate of the draw
{
    static const float none[4] = { 0, 0, 0, 0 };
    ID3D11Predicate* p = NULL;
    BOOL value;
    ID3D11DeviceContext_GetPredication(c, &p, &value);
    if (p) ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    ID3D11DeviceContext_ClearRenderTargetView(c, g.to, none);
    if (p) ID3D11DeviceContext_SetPredication(c, p, value);
    DROP(p);
}

void dust_next(void)
{
    static const float none[4] = { 0, 0, 0, 0 };
    ID3D11DeviceContext* c = g_draw.c;
    D3D11_VIEWPORT v;
    D3D11_RECT all = { 0, 0, (LONG)g.full_width, (LONG)g.full_height };
    float bias = texture_bias_now();
    UINT i;
    ID3D11DeviceContext_OMGetRenderTargets(c, TARGETS_, g_draw.target, &g_draw.depth);
    ID3D11DeviceContext_OMGetBlendState(c, &g_draw.blend, g_draw.factor, &g_draw.mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &g_draw.state, &g_draw.ref);
    ID3D11DeviceContext_PSGetSamplers(c, 0, SAMPLERS, g_draw.sampler);
    g_draw.views = g_draw.rects = RECTS;
    ID3D11DeviceContext_RSGetViewports(c, &g_draw.views, g_draw.view);
    ID3D11DeviceContext_RSGetScissorRects(c, &g_draw.rects, g_draw.rect);
    g_draw.changed = 1;
    if (!g_used) { clear(c); g_used = 1; }       // the first one of this frame
    // The same picture, larger and without the jitter.
    v = g_draw.view[0];
    v.TopLeftX = (v.TopLeftX - g_draw.jitter[0]) * g_draw.scale[0]; v.TopLeftY = (v.TopLeftY - g_draw.jitter[1]) * g_draw.scale[1];
    v.Width *= g_draw.scale[0]; v.Height *= g_draw.scale[1];
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &g.to, NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g.none, 0);
    ID3D11DeviceContext_OMSetBlendState(c, g.add, none, ~0u);
    ID3D11DeviceContext_RSSetViewports(c, 1, &v);
    ID3D11DeviceContext_RSSetScissorRects(c, 1, &all);
    for (i = 0; i < SAMPLERS && bias != 0; i++) {
        ID3D11SamplerState* s = as_at_full_size(g_draw.sampler[i], bias);
        if (s) ID3D11DeviceContext_PSSetSamplers(c, i, 1, &s);
    }
    ID3D11DeviceContext_PSSetShader(c, g_draw.dust, NULL, 0);
}

void dust_end(void)
{
    ID3D11DeviceContext* c = g_draw.c;
    int i;
    if (!c) return;
    if (g_draw.changed) {
        ID3D11DeviceContext_OMSetRenderTargets(c, TARGETS_, g_draw.target, g_draw.depth);
        ID3D11DeviceContext_OMSetBlendState(c, g_draw.blend, g_draw.factor, g_draw.mask);
        ID3D11DeviceContext_OMSetDepthStencilState(c, g_draw.state, g_draw.ref);
        ID3D11DeviceContext_PSSetSamplers(c, 0, SAMPLERS, g_draw.sampler);
        ID3D11DeviceContext_RSSetViewports(c, g_draw.views, g_draw.view);
        ID3D11DeviceContext_RSSetScissorRects(c, g_draw.rects, g_draw.rect);
    }
    ID3D11DeviceContext_PSSetShader(c, g_draw.game, NULL, 0);
    for (i = 0; i < TARGETS_; i++) DROP(g_draw.target[i]);
    for (i = 0; i < SAMPLERS; i++) DROP(g_draw.sampler[i]);
    DROP(g_draw.depth); DROP(g_draw.blend); DROP(g_draw.state); DROP(g_draw.game);
    g_draw.c = NULL;
    g_shafts++;
}

static void add_all(ID3D11DeviceContext* c, ID3D11RenderTargetView* to)
{
    static const float none[4] = { 0, 0, 0, 0 };
    D3D11_VIEWPORT all = { 0 };
    ID3D11ShaderResourceView* no_view = NULL;
    all.Width = (float)g.full_width; all.Height = (float)g.full_height; all.MaxDepth = 1;
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &no_view);     // the picture itself is bound there
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &to, NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g.none, 0);
    ID3D11DeviceContext_OMSetBlendState(c, g.add, none, ~0u);
    ID3D11DeviceContext_RSSetState(c, g.raster);
    ID3D11DeviceContext_RSSetViewports(c, 1, &all);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g.corner, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, g.same, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &g.from);
    ID3D11DeviceContext_Draw(c, 3, 0);
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL);
}

void dust_add(ID3D11DeviceContext* c, ID3D11Texture2D* color)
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

void dust_frame_end(void)
{
    g_ready = g_reached;
    g_reached = g_used = 0;
    g_record = -1;
}

unsigned dust_counted(void) { unsigned n = g_shafts; g_shafts = 0; return n; }
