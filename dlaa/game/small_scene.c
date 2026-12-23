// Every texture is drawn into one of our own first and then copied over the game's: the game's cannot
// be read and written at once, and nobody promises that they can be drawn to.

#include "small_scene.h"
#include "context_state.h"
#include "motion_pass.h"
#include <string.h>
// Made from small_scene.hlsl by build-game.ps1
#include "small_scene_blend.h"
#include "small_scene_closest.h"
#include "small_scene_sharpen.h"
#include "small_scene_distort.h"
#include "small_scene_rays.h"
#include "corner_shader.h"
#include "shader_store.h"
#include <stdlib.h>

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)

#define MOST_MATERIALS 2048            // the whole game with its add-ons has about 1100

typedef struct { float scale[2], shift[2]; int size[2]; float sharpness, unused; } corner;
typedef struct { ID3D11Texture2D* t; ID3D11RenderTargetView* v; D3D11_TEXTURE2D_DESC d; } target;

static struct {
    ID3D11Device* device;
    UINT width, height;
    motion_pass pass;                  // its corner, blend, depth and raster states fit here too
    ID3D11PixelShader *blend, *closest, *sharpen, *distort;
    ID3D11VertexShader* rays;
    ID3D11Buffer* rays_constants;
    struct { int record; ID3D11PixelShader* shader; } material[MOST_MATERIALS];   // NULL: could not be made
    int material_count;
    struct { ID3D11DeviceChild* shader; int tried; } occlusion[3];   // two compute shaders and a pixel shader
    UINT material_size[2];             // the scene that they were made for
    float sharpness;                   // for the draw with "sharpen"
    ID3D11Buffer* constants;
    target color, depth, shafts, corner;   // corner: the depth as the game drew it
    ID3D11Texture2D* small_depth;          // the game's depth while "corner" has to go back into it
} g;

static int make_target(target* t, UINT width, UINT height, DXGI_FORMAT format)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    if (t->t && t->d.Width == width && t->d.Height == height && t->d.Format == format) return 1;
    DROP(t->v); DROP(t->t);
    d.Width = width; d.Height = height; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = format;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    t->d = d;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(g.device, &d, NULL, &t->t)) &&
        SUCCEEDED(ID3D11Device_CreateRenderTargetView(g.device, (ID3D11Resource*)t->t, NULL, &t->v))) return 1;
    DROP(t->t);
    return 0;
}

int small_scene_is_open(void) { return g.device != NULL; }
ID3D11PixelShader* small_scene_distortion(void) { return g.distort; }

void small_scene_rays(ID3D11DeviceContext* c, UINT width, UINT height)
{
    float grow[4] = { 0 };
    if (!g.device || !width || !height) return;
    grow[0] = (float)g.width / width; grow[1] = (float)g.height / height;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g.rays_constants, 0, NULL, grow, 0, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 13, 1, &g.rays_constants);
    ID3D11DeviceContext_VSSetShader(c, g.rays, NULL, 0);
}

static void drop_materials(void)
{
    int i;
    for (i = 0; i < 3; i++) { DROP(g.occlusion[i].shader); g.occlusion[i].tried = 0; }
    while (g.material_count) { g.material_count--; DROP(g.material[g.material_count].shader); }
}

static ID3D11PixelShader* make_material(int record, UINT width, UINT height)
{
    static int told;
    ID3D11PixelShader* made = NULL;
    shader_record s;
    void *code = NULL, *changed = NULL;
    UINT size = 0;
    if (!shaders_get(record, &s)) return NULL;
    code = malloc(s.size);
    if (code && shaders_read(record, code)) changed = corner_shader_code(code, s.size, width, height, g.width, g.height, &size);
    if (changed && FAILED(ID3D11Device_CreatePixelShader(g.device, changed, size, NULL, &made))) made = NULL;
    if (!made || told++ < 40) logf_("small scene: material %016llx %s", s.hash, made ? "fits the small scene now" : "is left as it is, its shader is not as expected");
    free(changed);
    free(code);
    return made;
}

static void for_size(UINT width, UINT height)
{
    if (g.material_size[0] == width && g.material_size[1] == height) return;
    drop_materials();
    g.material_size[0] = width; g.material_size[1] = height;
}

void* small_scene_occlusion(int which, void* game_shader, UINT width, UINT height)
{
    int record = shaders_find(game_shader);
    shader_record s;
    void *code, *changed = NULL;
    float grow[2];
    HRESULT hr = E_FAIL;
    if (!g.device || !width || !height) return NULL;
    for_size(width, height);
    if (g.occlusion[which].tried) return g.occlusion[which].shader;
    g.occlusion[which].tried = 1;
    if (!shaders_get(record, &s)) return NULL;
    code = malloc(s.size);
    grow[0] = (float)g.width / width; grow[1] = (float)g.height / height;
    if (code && shaders_read(record, code)) changed = (which < 2 ? corner_occlusion_code : corner_simple_occlusion_code)(code, s.size, grow[0], grow[1]);
    if (changed && which < 2) hr = ID3D11Device_CreateComputeShader(g.device, changed, s.size, NULL, (ID3D11ComputeShader**)&g.occlusion[which].shader);
    else if (changed) hr = ID3D11Device_CreatePixelShader(g.device, changed, s.size, NULL, (ID3D11PixelShader**)&g.occlusion[which].shader);
    if (FAILED(hr)) g.occlusion[which].shader = NULL;
    logf_("small scene: ambient occlusion %016llx %s", s.hash, g.occlusion[which].shader ? "fits the small scene now" : "is left as it is, its shader is not as expected");
    free(changed);
    free(code);
    return g.occlusion[which].shader;
}

ID3D11PixelShader* small_scene_material(int record, UINT width, UINT height)
{
    int i;
    if (!g.device) return NULL;
    for_size(width, height);
    for (i = 0; i < g.material_count; i++) if (g.material[i].record == record) return g.material[i].shader;
    if (i == MOST_MATERIALS) return NULL;
    g.material[i].record = record;
    g.material[i].shader = make_material(record, width, height);
    g.material_count++;
    return g.material[i].shader;
}

void small_scene_close(void)
{
    DROP(g.color.v); DROP(g.color.t); DROP(g.depth.v); DROP(g.depth.t); DROP(g.shafts.v); DROP(g.shafts.t);
    DROP(g.corner.v); DROP(g.corner.t); DROP(g.small_depth);
    DROP(g.blend); DROP(g.closest); DROP(g.sharpen); DROP(g.distort); DROP(g.rays); DROP(g.rays_constants); DROP(g.constants);
    drop_materials();
    motion_close(&g.pass);
    DROP(g.device);
    memset(&g, 0, sizeof g);
}

int small_scene_open(ID3D11Device* device, UINT width, UINT height)
{
    D3D11_BUFFER_DESC b = { sizeof(corner), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_BUFFER_DESC r = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    if (g.device == device && g.width == width && g.height == height) return 1;
    small_scene_close();
    g.device = device;
    ID3D11Device_AddRef(device);
    g.width = width;
    g.height = height;
    if (motion_open(&g.pass, device) &&
        SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_small_scene_blend, sizeof k_small_scene_blend, NULL, &g.blend)) &&
        SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_small_scene_closest, sizeof k_small_scene_closest, NULL, &g.closest)) &&
        SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_small_scene_sharpen, sizeof k_small_scene_sharpen, NULL, &g.sharpen)) &&
        SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_small_scene_distort, sizeof k_small_scene_distort, NULL, &g.distort)) &&
        SUCCEEDED(ID3D11Device_CreateVertexShader(device, k_small_scene_rays, sizeof k_small_scene_rays, NULL, &g.rays)) &&
        SUCCEEDED(ID3D11Device_CreateBuffer(device, &r, NULL, &g.rays_constants)) &&
        SUCCEEDED(ID3D11Device_CreateBuffer(device, &b, NULL, &g.constants)) &&
        make_target(&g.color, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT) &&
        make_target(&g.depth, width, height, DXGI_FORMAT_R32_FLOAT)) return 1;
    small_scene_close();
    return 0;
}

static void draw(ID3D11DeviceContext* c, const target* to, ID3D11ShaderResourceView* from, ID3D11PixelShader* shader,
                 UINT width, UINT height, const float* jitter)
{
    D3D11_VIEWPORT all = { 0 };
    corner k = { 0 };
    all.Width = (float)to->d.Width; all.Height = (float)to->d.Height; all.MaxDepth = 1;
    k.scale[0] = width / all.Width; k.scale[1] = height / all.Height;
    if (jitter) { k.shift[0] = jitter[0]; k.shift[1] = jitter[1]; }
    k.size[0] = (int)width; k.size[1] = (int)height;
    k.sharpness = g.sharpness;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g.constants, 0, NULL, &k, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &to->v, NULL);
    ID3D11DeviceContext_RSSetViewports(c, 1, &all);
    ID3D11DeviceContext_PSSetShader(c, shader, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &from);
    ID3D11DeviceContext_Draw(c, 3, 0);
}

typedef struct { context_state state; ID3D11Predicate* predicate; BOOL value; } kept;

static void begin(ID3D11DeviceContext* c, kept* k)
{
    static const float one[4] = { 1, 1, 1, 1 };
    k->predicate = NULL;
    ID3D11DeviceContext_GetPredication(c, &k->predicate, &k->value);
    if (k->predicate) ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    context_save(c, &k->state);
    ID3D11DeviceContext_OMSetBlendState(c, g.pass.blend, one, ~0u);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g.pass.depth, 0);
    ID3D11DeviceContext_RSSetState(c, g.pass.raster);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, g.pass.corner, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g.constants);
}

static void end(ID3D11DeviceContext* c, kept* k)
{
    context_restore(c, &k->state);
    if (!k->predicate) return;
    ID3D11DeviceContext_SetPredication(c, k->predicate, k->value);
    ID3D11Predicate_Release(k->predicate);
}

#define COPY(c, to, from) ID3D11DeviceContext_CopyResource(c, (ID3D11Resource*)(to), (ID3D11Resource*)(from))

int small_scene_stretch(const scene_inputs* in, ID3D11ShaderResourceView* from, UINT width, UINT height, const float* jitter)
{
    ID3D11DeviceContext* c = in->context;
    kept k;
    if (!g.device || g.device != in->device || g.width != in->width || g.height != in->height) return 0;
    begin(c, &k);
    __try {
        DROP(g.small_depth);
        if (make_target(&g.corner, width, height, DXGI_FORMAT_R32_FLOAT)) {
            D3D11_BOX box = { 0, 0, 0, width, height, 1 };
            ID3D11DeviceContext_CopySubresourceRegion(c, (ID3D11Resource*)g.corner.t, 0, 0, 0, 0, (ID3D11Resource*)in->depth, 0, &box);
            g.small_depth = in->depth;
            ID3D11Texture2D_AddRef(g.small_depth);
        }
        if (from) draw(c, &g.color, from, g.blend, width, height, jitter);
        draw(c, &g.depth, in->depth_view, g.closest, width, height, jitter);
        // The copies are still without the game's predicate.
        ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL);
        if (from) COPY(c, in->color, g.color.t);
        COPY(c, in->depth, g.depth.t);
    }
    __finally { end(c, &k); }
    return 1;
}

int small_scene_sharpen(const scene_inputs* in, float sharpness)
{
    kept k;
    if (!g.device || g.device != in->device || g.width != in->width || g.height != in->height) return 0;
    g.sharpness = sharpness;
    begin(in->context, &k);
    __try {
        draw(in->context, &g.color, in->color_view, g.sharpen, in->width, in->height, NULL);
        ID3D11DeviceContext_OMSetRenderTargets(in->context, 0, NULL, NULL);
        COPY(in->context, in->color, g.color.t);
    }
    __finally { end(in->context, &k); }
    return 1;
}

void small_scene_depth_back(ID3D11DeviceContext* c)
{
    ID3D11Predicate* predicate = NULL;
    BOOL value;
    if (!g.small_depth) return;
    ID3D11DeviceContext_GetPredication(c, &predicate, &value);
    if (predicate) ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    ID3D11DeviceContext_CopySubresourceRegion(c, (ID3D11Resource*)g.small_depth, 0, 0, 0, 0, (ID3D11Resource*)g.corner.t, 0, NULL);
    if (predicate) ID3D11DeviceContext_SetPredication(c, predicate, value);
    DROP(predicate);
    DROP(g.small_depth);
}

void small_scene_shafts(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height)
{
    ID3D11ShaderResourceView* v = NULL;
    D3D11_SHADER_RESOURCE_VIEW_DESC s;
    D3D11_TEXTURE2D_DESC d = { 0 };
    ID3D11Resource* r = NULL;
    ID3D11Texture2D* t = NULL;
    kept k;
    if (!g.device) return;
    ID3D11DeviceContext_PSGetShaderResources(c, 4, 1, &v);
    if (!v) return;
    ID3D11ShaderResourceView_GetDesc(v, &s);
    ID3D11ShaderResourceView_GetResource(v, &r);
    if (r) ID3D11Resource_QueryInterface(r, &IID_ID3D11Texture2D, (void**)&t);
    if (t) ID3D11Texture2D_GetDesc(t, &d);
    // Without light shafts there is a texture of one pixel.
    if (t && d.Width == full_width / 4 && d.Height == full_height / 4 && d.MipLevels == 1 && d.ArraySize == 1 && d.SampleDesc.Count == 1) {
        if (d.Format == s.Format && make_target(&g.shafts, d.Width, d.Height, d.Format)) {
            begin(c, &k);
            __try {
                draw(c, &g.shafts, v, g.blend, width / 4, height / 4, NULL);
                ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, NULL);
                COPY(c, t, g.shafts.t);
            }
            __finally { end(c, &k); }
        }
        else roundtrip_note("the light shafts cannot be stretched, their format is not as expected");
    }
    DROP(t); DROP(r); DROP(v);
}
