// Three more slots in the function table of the game's renderer (docs/dlaa-present-device.md):
// setting a shader state, and the two functions that draw indexed triangles. They are only hooked
// with [roundtrip] enabled=1.
//
// The first one sees which pixel shader comes next, without asking Direct3D. The draw functions
// look at one variable. At that moment the game has bound the textures: it does that at once when
// they are set, and only constants wait for the draw. As with the other hooks, no overlay and no
// other mod knows this table, and the context keeps its own.

#include "insert_point.h"
#include "camera.h"
#include "characters.h"
#include "things.h"
#include "game_build.h"
#include "roundtrip.h"
#include "shader_store.h"
#include "small_scene.h"
#include "shaft_dust.h"
#include "tear_static.h"
#include <d3d11.h>
#include <intrin.h>
#include <string.h>

#pragma warning(disable: 4054)   // function pointers as void*

typedef struct {
    char unknown[0x48];
    ID3D11Device* device;
    ID3D11DeviceContext* context;
} renderer;

typedef void (__fastcall *set_state_t)(renderer*, void*, char* state);
typedef void (__fastcall *draw_t)(renderer*, void*, void* a, void* b, void* c, void* d, void* e, void* f, void* g, void* h, void* i);
typedef void (__fastcall *draw_up_t)(renderer*, void*, void* a, void* b, void* c, void* d, void* e, void* f, void* g, void* h);
typedef void (__fastcall *dispatch_t)(renderer*, void*, char* handle, UINT x, UINT y, UINT z);
static set_state_t o_set_state;
static draw_t o_draw;
static draw_up_t o_draw_up;

static void* g_next;           // the pixel shader above is set and has not drawn yet
static int g_done;             // this frame has had its draw
static int g_shafts;           // it was drawn small, and the draw that reads the light shafts is still to come
static int g_back;             // tone mapping draws now; after it the depth goes back into the corner
static UINT g_small[2];
static UINT g_width, g_height;
static ID3D11Texture2D* g_depth_buffer;   // of this frame only: a reference would stop a resize
static int g_looked;

// ---- the textures -------------------------------------------------------

static ID3D11Texture2D* texture_of(ID3D11ShaderResourceView* v, D3D11_TEXTURE2D_DESC* d)
{
    ID3D11Resource* r = NULL;
    ID3D11Texture2D* t = NULL;
    if (!v) return NULL;
    ID3D11ShaderResourceView_GetResource(v, &r);
    if (r) {
        ID3D11Resource_QueryInterface(r, &IID_ID3D11Texture2D, (void**)&t);
        ID3D11Resource_Release(r);
    }
    if (t) ID3D11Texture2D_GetDesc(t, d);
    return t;
}

static int is_plain(const D3D11_TEXTURE2D_DESC* d, DXGI_FORMAT format)
{
    return d->Format == format && d->Width == g_width && d->Height == g_height && d->MipLevels == 1 &&
           d->ArraySize == 1 && d->SampleDesc.Count == 1 && d->Usage == D3D11_USAGE_DEFAULT;
}

// The game's depth buffer, whose stencil marks the weapon. At the insert point it is not bound any
// more, so it is taken from an earlier draw of the same frame, once the scene's camera is in use. In
// the traces there is one such texture of this size.
static void find_depth_buffer(renderer* r)
{
    ID3D11DepthStencilView* v = NULL;
    ID3D11Resource* resource = NULL;
    ID3D11Texture2D* t = NULL;
    D3D11_TEXTURE2D_DESC d;
    g_looked++;
    if (!r->context) return;
    ID3D11DeviceContext_OMGetRenderTargets(r->context, 0, NULL, &v);
    if (!v) return;
    ID3D11DepthStencilView_GetResource(v, &resource);
    ID3D11DepthStencilView_Release(v);
    if (!resource) return;
    ID3D11Resource_QueryInterface(resource, &IID_ID3D11Texture2D, (void**)&t);
    ID3D11Resource_Release(resource);
    if (!t) return;
    ID3D11Texture2D_GetDesc(t, &d);
    if (is_plain(&d, DXGI_FORMAT_R24G8_TYPELESS) && d.BindFlags & D3D11_BIND_SHADER_RESOURCE) g_depth_buffer = t;
    else ID3D11Texture2D_Release(t);
}

static void drop_depth_buffer(void)
{
    if (g_depth_buffer) ID3D11Texture2D_Release(g_depth_buffer);
    g_depth_buffer = NULL;
    g_looked = 0;
}

// The bytecode behind the hash (554103251cc8923d) reads the scene from slot 0 and depth from slot 1.
// The other slots hold leftovers of earlier draws, so nothing else is looked at.
// Returns 0 when the picture was not even looked at.
static int scene_ready(renderer* r, void* shader, const char* draw)
{
    static int told;
    ID3D11DeviceContext* c = r->context;
    ID3D11ShaderResourceView* view[2] = { NULL, NULL };
    ID3D11PixelShader* bound = NULL;
    D3D11_TEXTURE2D_DESC color = { 0 }, depth = { 0 };
    scene_inputs in = { 0 };
    int good = 0;
    if (!c || !r->device || !g_width) return 0;
    ID3D11DeviceContext_PSGetShader(c, &bound, NULL, NULL);
    if (bound) ID3D11PixelShader_Release(bound);   // compared only
    if ((void*)bound != shader) { roundtrip_note("another program has replaced the pixel shader at the insert point"); return 0; }

    ID3D11DeviceContext_PSGetShaderResources(c, 0, 2, view);
    in.device = r->device;
    in.context = c;
    in.width = g_width;
    in.height = g_height;
    in.color_view = view[0];
    in.depth_view = view[1];
    in.depth_buffer = g_depth_buffer;
    in.color = texture_of(view[0], &color);
    in.depth = texture_of(view[1], &depth);
    if (!told) {
        told = 1;
        logf_("insert point: found in %s; slot 0 %ux%u format %u bind 0x%X misc 0x%X, slot 1 %ux%u format %u bind 0x%X misc 0x%X, "
              "back buffer %ux%u", draw, color.Width, color.Height, color.Format, color.BindFlags, color.MiscFlags,
              depth.Width, depth.Height, depth.Format, depth.BindFlags, depth.MiscFlags, g_width, g_height);
    }
    if (!in.color || !is_plain(&color, DXGI_FORMAT_R16G16B16A16_FLOAT))
        roundtrip_note("the scene colour does not have the expected size or format");
    else if (!in.depth || !is_plain(&depth, DXGI_FORMAT_R32_FLOAT))
        roundtrip_note("the depth copy does not have the expected size or format");
    else { good = 1; roundtrip_frame(&in); }
    if (in.color) ID3D11Texture2D_Release(in.color);
    if (in.depth) ID3D11Texture2D_Release(in.depth);
    if (view[0]) ID3D11ShaderResourceView_Release(view[0]);
    if (view[1]) ID3D11ShaderResourceView_Release(view[1]);
    drop_depth_buffer();
    return good;
}

// The game has three functions for this part of the frame. One of them, 0x2EF2C0, has read the view's
// rectangle before it calls the one that draws here, so for it the rectangle comes back too late. It
// is recognised by the place the call returns to, which is on the stack.
#define TOO_EARLY 0x2EF379
static int read_too_early(void)
{
    const uintptr_t *p = (const uintptr_t*)_AddressOfReturnAddress(), *end = (const uintptr_t*)((NT_TIB*)NtCurrentTeb())->StackBase;
    if (end - p > 2048) end = p + 2048;
    for (; p < end; p++) if (*p == g_base + TOO_EARLY) return 1;
    return 0;
}

// After tone mapping: Advanced Configurator may read the whole depth in that draw, and wants the small one later.
static void after_draw(renderer* r)
{
    g_back = 0;
    __try { small_scene_depth_back(r->context); }
    __except (EXCEPTION_EXECUTE_HANDLER) { roundtrip_small_off("an exception after tone mapping"); }
}

static void before_draw(renderer* r, const char* draw)
{
    void* shader = g_next;
    float jitter[2];
    int good = 0;
    g_next = NULL;
    if (g_done) {            // tone mapping
        g_shafts = 0;
        g_back = 1;
        __try { small_scene_shafts(r->context, g_small[0], g_small[1], g_width, g_height); }
        __except (EXCEPTION_EXECUTE_HANDLER) { roundtrip_small_off("an exception at tone mapping"); }
        return;
    }
    g_done = 1;
    __try { good = scene_ready(r, shader, draw); }
    __except (EXCEPTION_EXECUTE_HANDLER) { roundtrip_note("an exception at the insert point"); }
    // The rest of the frame works with the whole rectangle, whatever happened above.
    g_shafts = camera_small(&g_small[0], &g_small[1], jitter);
    if (!camera_restore()) roundtrip_small_off("the view that was drawn small is not there any more");
    if (g_shafts && !good) roundtrip_small_off("the scene's colour or depth is not as expected");
    if (g_shafts && read_too_early()) roundtrip_small_off("the game uses another function for bloom");
}

// ---- hooks --------------------------------------------------------------

// The state object is the argument minus 8, its pixel shader is at + 0x3C.
static void __fastcall set_state(renderer* r, void* edx, char* state)
{
    void* shader = NULL;
    int material = -1, distortion = 0, tear = -1, dust = -1, occlusion = 0;
    UINT size[2];
    float jitter[2];
    if (state && (!g_done || g_shafts) && roundtrip_wanted()) {
        shader = *(void**)(state - 8 + 0x3C);
        if (shader) {
            uint64_t hash = shaders_hash(shader);
            distortion = !g_done && hash == g_cfg.distortion_shader;
            occlusion = !g_done && g_cfg.occlusion && hash == g_cfg.occlusion_shader[2];
            if (!g_done && g_cfg.materials) material = shaders_uses_place(shader);
            if (!g_done && g_cfg.tears && camera_seen()) tear = shaders_tear(shader);
            if (!g_done && g_cfg.dust && camera_seen()) dust = shaders_dust(shader);
            if (g_done ? hash != g_cfg.shafts_shader && hash != g_cfg.shafts_shader2 : hash != g_cfg.rt_shader) shader = NULL;
        }
    }
    g_next = shader;
    tear_shader(tear);
    dust_shader(dust);
    // The vertex shader is at + 0x38.
    if (g_cfg.characters || g_cfg.things) {
        void* vertex = state && !g_done && roundtrip_wanted() && camera_seen() ? *(void**)(state - 8 + 0x38) : NULL;
        if (g_cfg.characters) characters_shader(vertex);
        if (g_cfg.things) things_shader(vertex);
    }
    o_set_state(r, edx, state);
    // The game has bound its shaders now, and it binds them again with every state.
    if (state && !g_done && r->context && camera_small(&size[0], &size[1], jitter)) {
        void* vertex = *(void**)(state - 8 + 0x38);
        ID3D11PixelShader* ours = distortion ? small_scene_distortion() :
                                  occlusion ? small_scene_occlusion(2, *(void**)(state - 8 + 0x3C), size[0], size[1]) :
                                  material >= 0 ? small_scene_material(material, size[0], size[1]) : NULL;
        if (ours) ID3D11DeviceContext_PSSetShader(r->context, ours, NULL, 0);
        if (vertex && shaders_hash(vertex) == g_cfg.rays_shader) small_scene_rays(r->context, size[0], size[1]);
    }
}

static int begin_tear(ID3D11DeviceContext* c)
{
    UINT size[2];
    float jitter[2];
    if (!camera_small(&size[0], &size[1], jitter)) { size[0] = g_width; size[1] = g_height; }
    else if (!g_cfg.materials) return 0;     // the bound shader is not for the corner
    __try { return tear_begin(c, size[0], size[1], g_width, g_height); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_cfg.tears = 0; logf_("tears: an exception, DLSS smooths their static"); }
    return 0;
}

static int begin_dust(ID3D11DeviceContext* c)
{
    UINT size[2] = { g_width, g_height };
    float jitter[2] = { 0, 0 };
    camera now;
    int cut;
    if (!camera_small(&size[0], &size[1], jitter) && camera_current(&now, &cut)) memcpy(jitter, now.jitter, sizeof jitter);
    __try { return dust_begin(c, size[0], size[1], g_width, g_height, jitter); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_cfg.dust = 0; logf_("dust: an exception, DLSS softens it"); }
    return 0;
}

// Index buffer, type (0: triangles), base vertex, lowest index, vertices, start, number of triangles, ...
static void __fastcall draw(renderer* r, void* edx, void* a, void* b, void* c, void* d, void* e, void* f, void* g, void* h, void* i)
{
    if (g_cfg.camera && !g_depth_buffer && !g_done && g_looked < 500 && camera_seen()) find_depth_buffer(r);
    if (g_next) before_draw(r, "DrawIndexedPrimitive");
    if (tear_expected() && r->context && begin_tear(r->context)) {
        o_draw(r, edx, a, b, c, d, e, f, g, h, i);
        __try {
            tear_next();
            o_draw(r, edx, a, b, c, d, e, f, g, h, i);
            tear_next();
            o_draw(r, edx, a, b, c, d, e, f, g, h, i);
        }
        __finally { tear_end(); }
    }
    else if (dust_expected() && r->context && begin_dust(r->context)) {
        __try {
            o_draw(r, edx, a, b, c, d, e, f, g, h, i);
            dust_next();
            o_draw(r, edx, a, b, c, d, e, f, g, h, i);
        }
        __finally { dust_end(); }
    }
    else o_draw(r, edx, a, b, c, d, e, f, g, h, i);
    if (g_back) after_draw(r);
    if (characters_expected() && !b) characters_drawn(r, r->context, (int)c, (UINT)f, (UINT)g);
    if (things_expected() && !b) things_drawn(r, r->context, a, (int)c, (UINT)f, (UINT)g);
}

static void __fastcall draw_up(renderer* r, void* edx, void* a, void* b, void* c, void* d, void* e, void* f, void* g, void* h)
{
    if (g_next) before_draw(r, "DrawIndexedPrimitiveUP");
    o_draw_up(r, edx, a, b, c, d, e, f, g, h);
    if (g_back) after_draw(r);
}

// The game's ambient occlusion. The handle of a compute shader is the shader itself plus 4.
static dispatch_t o_dispatch;
static void __fastcall dispatch(renderer* r, void* edx, char* handle, UINT x, UINT y, UINT z)
{
    UINT size[2];
    float jitter[2];
    if (handle && !g_done && roundtrip_wanted() && camera_small(&size[0], &size[1], jitter)) {
        uint64_t hash = shaders_hash(handle - 4);
        int which = hash && hash == g_cfg.occlusion_shader[0] ? 0 : hash && hash == g_cfg.occlusion_shader[1] ? 1 : -1;
        void* ours = which < 0 ? NULL : small_scene_occlusion(which, handle - 4, size[0], size[1]);
        if (ours) handle = (char*)ours + 4;
    }
    o_dispatch(r, edx, handle, x, y, z);
}

void insert_point_frame_end(UINT width, UINT height)
{
    g_next = NULL;
    g_done = g_shafts = g_back = 0;
    g_width = width;
    g_height = height;
    drop_depth_buffer();
    tear_frame_end();
    dust_frame_end();
    camera_frame_end(width, height);
}

#define TABLE 0xF6B7DC
static const game_slot k_slots[] = {
    { "set shader state", TABLE + 0x134, 0x650CA0, 8, { 0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x10, 0x57 }, (void*)set_state, (void**)&o_set_state },
    { "draw indexed", TABLE + 0x1FC, 0x6471E0, 8, { 0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x10, 0x8B }, (void*)draw, (void**)&o_draw },
    { "draw indexed from memory", TABLE + 0x218, 0x6472C0, 8, { 0x83, 0xEC, 0x0C, 0x53, 0x55, 0x8B, 0x6C, 0x24 }, (void*)draw_up, (void**)&o_draw_up },
};

static const game_slot k_dispatch[] = {
    { "run compute shader", TABLE + 0x044, 0x646C10, 8, { 0x8B, 0x54, 0x24, 0x04, 0x53, 0x56, 0x8B, 0xD9 }, (void*)dispatch, (void**)&o_dispatch },
};

int insert_point_install(void)
{
    if (!game_slots_patch(k_slots, sizeof k_slots / sizeof k_slots[0])) return 0;
    if (g_cfg.occlusion && !game_slots_patch(k_dispatch, 1)) logf_("small scene: the game's ambient occlusion stays as it is");
    return 1;
}
