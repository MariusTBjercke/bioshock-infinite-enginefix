// The game moves a character's vertices with up to 70 bones, and keeps nothing of the last frame. So
// this file keeps it.
//
// 1. When the game draws a character into the scene colour, its bones and matrix are read, right after
//    the draw, from the renderer's own copy of the constants (the memory it has just given to
//    Direct3D). Mesh buffers are only noted. Nothing in the context is changed.
// 2. At the insert point all of them are drawn over the camera's motion vectors, with the bones of
//    this frame and of the last picture that came back. A pixel counts only when its depth is the one
//    in the finished picture. So it does not matter what was drawn before or after, and a shader that
//    moves its vertices in another way as well just keeps the camera's motion.
//
// The same character in the last frame: same mesh buffers, index range and layout, and the nearest
// body. In six traces the right one had moved 44 units at most, and the next one was at least 6.7 times
// as far. When it is not clear, the camera's motion stays.
//
// The weapon and the arms are drawn like characters, but mark their pixels in the stencil. They breathe and
// sway by a few pixels, so "it stands still on the screen" (motion.hlsl) is only for when they have no partner.

#include "characters.h"
#include "game_build.h"
#include "helper_client.h"
#include "roundtrip.h"
#include "shader_store.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
// Made from characters.hlsl by build-game.ps1
#include "characters_body.h"
#include "characters_motion.h"
#include "characters_picture.h"

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)
#define MOST 256              // characters in a frame, 3.6 KB each
#define STREAMS 4
#define FARTHEST 100.0f       // units in one frame

// The renderer keeps six constant buffer objects for the vertex shader.
#define RENDERER_CONSTANTS 0x3D8
#define RENDERER_INSTANCES 0xC8
#define CONSTANTS_SIZE 0x2C
#define CONSTANTS_DATA 0x34

typedef struct {
    // The mesh. In an older frame these are only compared, never used: the references are gone.
    ID3D11Buffer *stream[STREAMS], *indices;
    ID3D11InputLayout* layout;
    UINT stride[STREAMS], offset[STREAMS], index_offset, start, triangles;
    DXGI_FORMAT index_format;
    int base;
    int held;                 // the weapon or the arms
    // How it stands
    float body[3];            // a point of it in the world
    float local[16], origin[4], extension[4], bones[210 * 4];
} character;
#define MESH_BYTES offsetof(character, body)

typedef struct { character* c[MOST]; int n; } list;

// As in characters.hlsl
typedef struct {
    float bones[210 * 4], old_bones[210 * 4], local[16], old_local[16], vp[16], old_vp[16];
    float origin[4], extension[4], size[2], jitter[2];
    UINT weapon, held, unused[2];
} constants;

static list g_lists[2], *g_now = &g_lists[0], *g_old = &g_lists[1];
static shader_skin g_skin;                     // of the bound shader; bones is 0 when it is none
static int g_off;                              // after an exception
static characters_count g_count;
static UINT g_places;                          // characters there is memory for

static ID3D11VertexShader* g_body;
static ID3D11PixelShader *g_motion, *g_picture;
static ID3D11Buffer* g_constants;
#define TIMERS 4
static struct { ID3D11Query *whole, *from, *to; int used; } g_timer[TIMERS];
static UINT g_nextTimer;
static struct { ID3D11Query* q; int used, open; } g_seen;   // counts the pixels of the weapon

// ---- reading a draw -----------------------------------------------------

void characters_shader(void* vertex_shader)
{
    g_skin.bones = 0;
    if (!g_off && vertex_shader) shaders_skin(vertex_shader, &g_skin);
}

int characters_expected(void) { return g_skin.bones; }

static const float* constants_of(const char* renderer, int slot, UINT bytes)
{
    const char* c = (*(const char***)(renderer + RENDERER_CONSTANTS))[slot];
    return c && *(const UINT*)(c + CONSTANTS_SIZE) >= bytes ? *(const float**)(c + CONSTANTS_DATA) : NULL;
}

// Into the scene colour, with depth: not depth alone, shadows, lights or something translucent.
// held: it marks the weapon's pixels.
static int is_base_pass(ID3D11DeviceContext* c, int* held)
{
    ID3D11RenderTargetView* target = NULL;
    ID3D11DepthStencilView* depth = NULL;
    ID3D11DepthStencilState* state = NULL;
    D3D11_RENDER_TARGET_VIEW_DESC t = { 0 };
    D3D11_DEPTH_STENCIL_DESC d = { 0 };
    UINT ref = 0;
    int both;
    ID3D11DeviceContext_OMGetRenderTargets(c, 1, &target, &depth);
    both = target && depth;
    if (both) {
        ID3D11RenderTargetView_GetDesc(target, &t);
        ID3D11DeviceContext_OMGetDepthStencilState(c, &state, &ref);
        if (state) ID3D11DepthStencilState_GetDesc(state, &d);
    }
    DROP(target); DROP(depth); DROP(state);
    *held = d.StencilEnable && d.StencilWriteMask & ref & 0x80 && d.FrontFace.StencilPassOp == D3D11_STENCIL_OP_REPLACE;
    return both && t.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && d.DepthEnable && d.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL;
}

static void drop_mesh(character* o)
{
    int i;
    for (i = 0; i < STREAMS; i++) DROP(o->stream[i]);
    DROP(o->indices);
    DROP(o->layout);
}

static void read_draw(const char* renderer, ID3D11DeviceContext* c, int base, UINT start, UINT triangles)
{
    const float *globals, *view, *bones;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    character* o;
    float p[3];
    int i, k, held;
    g_count.other++;
    if (*(const UINT*)(renderer + RENDERER_INSTANCES) > 1 || !triangles) return;
    globals = constants_of(renderer, 0, max(g_skin.origin, g_skin.extension) + 16);
    view = constants_of(renderer, 1, 64);
    bones = constants_of(renderer, 3, sizeof o->bones);
    // The view's matrix says that this is the picture, and also that this memory is what we think.
    if (!globals || !view || !bones || !camera_is_bound(view) || !is_base_pass(c, &held)) return;
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &topology);
    if (topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return;
    g_count.other--;
    g_count.seen++;
    if (g_now->n == MOST) { g_count.full++; return; }
    if (!g_now->c[g_now->n]) {
        g_now->c[g_now->n] = (character*)malloc(sizeof(character));
        if (!g_now->c[g_now->n]) { g_count.full++; return; }
        g_places++;
    }
    o = g_now->c[g_now->n];
    memset(o, 0, sizeof *o);
    memcpy(o->local, globals, sizeof o->local);
    memcpy(o->origin, (const char*)globals + g_skin.origin, 12);
    memcpy(o->extension, (const char*)globals + g_skin.extension, 12);
    memcpy(o->bones, bones, sizeof o->bones);
    // The middle of the mesh as the first bone carries it. LocalToWorld has the camera's shift in it.
    for (i = 0; i < 3; i++) p[i] = o->origin[0] * bones[i * 4] + o->origin[1] * bones[i * 4 + 1] + o->origin[2] * bones[i * 4 + 2] + bones[i * 4 + 3];
    for (i = 0; i < 3; i++) {
        o->body[i] = p[0] * o->local[i] + p[1] * o->local[4 + i] + p[2] * o->local[8 + i] + o->local[12 + i] - camera_shift()[i];
        if (!(fabsf(o->body[i]) < 1e7f)) return;   // also not a number
    }
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, STREAMS, o->stream, o->stride, o->offset);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &o->indices, &o->index_format, &o->index_offset);
    ID3D11DeviceContext_IAGetInputLayout(c, &o->layout);
    o->base = base; o->start = start; o->triangles = triangles; o->held = held;
    // The game draws some a second time with another material.
    for (k = 0; k < g_now->n && memcmp(o, g_now->c[k], sizeof *o); k++) { }
    if (!o->stream[0] || !o->indices || !o->layout || k < g_now->n) { drop_mesh(o); return; }
    g_now->n++;
}

static void give_up(const char* where)
{
    g_off = 1;
    g_skin.bones = 0;
    logf_("characters: an exception while %s - off, they get the camera's motion", where);
}

void characters_drawn(void* renderer, ID3D11DeviceContext* c, int base, UINT start, UINT triangles)
{
    double t = now_ms();
    __try { read_draw((const char*)renderer, c, base, start, triangles); }
    __except (EXCEPTION_EXECUTE_HANDLER) { give_up("reading one"); }
    g_count.cpu_ms += now_ms() - t;
}

// ---- the same character in the last picture -----------------------------

static float apart(const character* a, const character* b)
{
    float x = a->body[0] - b->body[0], y = a->body[1] - b->body[1], z = a->body[2] - b->body[2];
    return sqrtf(x * x + y * y + z * z);
}

// The nearest one with the same mesh, and how far the second nearest is.
static int nearest(const character* o, const list* l, float* best, float* second)
{
    int i, found = -1;
    *best = *second = 1e30f;
    for (i = 0; i < l->n; i++) {
        float d;
        if (memcmp(o, l->c[i], MESH_BYTES)) continue;
        d = apart(o, l->c[i]);
        if (d < *best) { *second = *best; *best = d; found = i; }
        else if (d < *second) *second = d;
    }
    return found;
}

static const character* partner(int i)
{
    float best, second, best_back, second_back;
    int k = nearest(g_now->c[i], g_old, &best, &second);
    if (k < 0 || best > FARTHEST) { g_count.fresh++; return NULL; }
    // It has to be so from both sides, and well before the next one: a new character next to an old one
    // must not take its bones.
    if (nearest(g_old->c[k], g_now, &best_back, &second_back) != i || second <= 3 * best + 1 || second_back <= 3 * best_back + 1) {
        g_count.unclear++;
        return NULL;
    }
    return g_old->c[k];
}

// ---- drawing ------------------------------------------------------------

int characters_open(ID3D11Device* device)
{
    D3D11_BUFFER_DESC b = { sizeof(constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_QUERY_DESC whole = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, point = { D3D11_QUERY_TIMESTAMP, 0 };
    D3D11_QUERY_DESC pixels = { D3D11_QUERY_OCCLUSION, 0 };
    int i;
    ID3D11Device_CreateQuery(device, &pixels, &g_seen.q);
    for (i = 0; i < TIMERS; i++) {   // without them it only cannot tell the time
        ID3D11Device_CreateQuery(device, &whole, &g_timer[i].whole);
        ID3D11Device_CreateQuery(device, &point, &g_timer[i].from);
        ID3D11Device_CreateQuery(device, &point, &g_timer[i].to);
    }
    return SUCCEEDED(ID3D11Device_CreateVertexShader(device, k_characters_body, sizeof k_characters_body, NULL, &g_body)) &&
           SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_characters_motion, sizeof k_characters_motion, NULL, &g_motion)) &&
           SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_characters_picture, sizeof k_characters_picture, NULL, &g_picture)) &&
           SUCCEEDED(ID3D11Device_CreateBuffer(device, &b, NULL, &g_constants));
}

void characters_close(void)
{
    int i;
    DROP(g_seen.q); g_seen.used = g_seen.open = 0;
    DROP(g_body); DROP(g_motion); DROP(g_picture); DROP(g_constants);
    for (i = 0; i < TIMERS; i++) { DROP(g_timer[i].whole); DROP(g_timer[i].from); DROP(g_timer[i].to); g_timer[i].used = 0; }
}

// Starts a time measurement when one is free, and reads the one that is free by now.
static int timer_start(ID3D11DeviceContext* c)
{
    int i = (int)(g_nextTimer % TIMERS);
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT whole;
    UINT64 from, to;
    if (!g_timer[i].whole || !g_timer[i].from || !g_timer[i].to) return -1;
    if (g_timer[i].used) {
        if (ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g_timer[i].whole, &whole, sizeof whole, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g_timer[i].from, &from, sizeof from, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g_timer[i].to, &to, sizeof to, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return -1;
        if (!whole.Disjoint && whole.Frequency && to >= from) { g_count.gpu_ms += (double)(to - from) * 1000 / (double)whole.Frequency; g_count.gpu_frames++; }
        g_timer[i].used = 0;
    }
    g_nextTimer++;
    ID3D11DeviceContext_Begin(c, (ID3D11Asynchronous*)g_timer[i].whole);
    ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g_timer[i].from);
    return i;
}

static void timer_stop(ID3D11DeviceContext* c, int i)
{
    if (i < 0) return;
    ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g_timer[i].to);
    ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g_timer[i].whole);
    g_timer[i].used = 1;
}

static void count_held(ID3D11DeviceContext* c, int held)
{
    UINT64 n;
    if (!g_seen.q || held == g_seen.open) return;
    if (!held) { ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g_seen.q); g_seen.open = 0; g_seen.used = 1; return; }
    if (g_seen.used) {
        if (ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g_seen.q, &n, sizeof n, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
        g_count.held_pixels += (double)n;
        g_count.held_frames++;
        g_seen.used = 0;
    }
    ID3D11DeviceContext_Begin(c, (ID3D11Asynchronous*)g_seen.q);
    g_seen.open = 1;
}

static void draw_all(ID3D11DeviceContext* c, const camera* now, const camera* before, int stencil, int picture)
{
    static constants k;   // too large for the stack; one thread
    int i, set = 0;
    memcpy(k.vp, camera_bound(), sizeof k.vp);
    memcpy(k.old_vp, before->vp, sizeof k.old_vp);
    k.size[0] = now->width; k.size[1] = now->height;
    memcpy(k.jitter, now->jitter, sizeof k.jitter);
    k.weapon = (UINT)stencil;
    for (i = 0; i < g_now->n; i++) {
        const character *o = g_now->c[i], *old = partner(i);
        if (!old) continue;
        if (!set++) {
            ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D11DeviceContext_VSSetShader(c, g_body, NULL, 0);
            ID3D11DeviceContext_PSSetShader(c, picture ? g_picture : g_motion, NULL, 0);
            ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 1, &g_constants);
            ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_constants);
        }
        // Without the stencil nothing tells the weapon's pixels from the world's, but the depth still does.
        k.held = (UINT)o->held;
        memcpy(k.bones, o->bones, sizeof k.bones);
        memcpy(k.old_bones, old->bones, sizeof k.old_bones);
        memcpy(k.local, o->local, sizeof k.local);
        memcpy(k.old_local, old->local, sizeof k.old_local);
        memcpy(k.origin, o->origin, sizeof k.origin);
        memcpy(k.extension, o->extension, sizeof k.extension);
        ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g_constants, 0, NULL, &k, 0, 0);
        ID3D11DeviceContext_IASetInputLayout(c, o->layout);
        ID3D11DeviceContext_IASetVertexBuffers(c, 0, STREAMS, o->stream, o->stride, o->offset);
        ID3D11DeviceContext_IASetIndexBuffer(c, o->indices, o->index_format, o->index_offset);
        count_held(c, o->held);
        ID3D11DeviceContext_DrawIndexed(c, o->triangles * 3, o->start, o->base);
        g_count.drawn++;
        g_count.held += o->held;
    }
    count_held(c, 0);
}

void characters_draw(ID3D11DeviceContext* c, const camera* now, const camera* before, int stencil, int picture)
{
    double t = now_ms();
    int timer;
    if (!g_cfg.characters || g_off || !g_constants || !g_now->n || !g_old->n) return;
    timer = timer_start(c);
    __try { draw_all(c, now, before, stencil, picture); }
    __except (EXCEPTION_EXECUTE_HANDLER) { give_up("drawing one"); }
    timer_stop(c, timer);
    g_count.cpu_ms += now_ms() - t;
}

// ---- from frame to frame ------------------------------------------------

static void drop_meshes(list* l)
{
    int i;
    for (i = 0; i < l->n; i++) {
        int k;
        // Released, but the addresses stay to be compared.
        for (k = 0; k < STREAMS; k++) if (l->c[i]->stream[k]) ID3D11Buffer_Release(l->c[i]->stream[k]);
        ID3D11Buffer_Release(l->c[i]->indices);
        ID3D11InputLayout_Release(l->c[i]->layout);
    }
}

void characters_keep(void)
{
    list* l = g_old;
    if (!g_cfg.characters) return;
    drop_meshes(g_now);
    g_old = g_now;
    g_now = l;
    g_now->n = 0;
    g_count.frames++;
}

void characters_forget(void) { g_old->n = 0; }

void characters_frame_end(void)
{
    g_skin.bones = 0;
    drop_meshes(g_now);
    g_now->n = 0;
}

void characters_counted(characters_count* out)
{
    *out = g_count;
    out->kb = (UINT)(g_places * sizeof(character) / 1024);
    memset(&g_count, 0, sizeof g_count);
}

// ---- install ------------------------------------------------------------

int characters_install(void)
{
    // The renderer gives its constants to Direct3D: the list of buffers, and size and memory of one.
    static const struct { UINT place; unsigned char code[8]; } k[] = {
        { 0x6438E0, { 0x8B, 0x86, 0xD8, 0x03, 0x00, 0x00, 0x8B, 0x1C } },
        { 0x643859, { 0x8B, 0x4E, 0x2C, 0x8B, 0x56, 0x44, 0xD1, 0xE9 } },
        { 0x643894, { 0x51, 0xFF, 0x76, 0x34, 0x8B, 0x3A, 0x6A, 0x00 } },
        { 0x64727C, { 0x8B, 0x95, 0xC8, 0x00, 0x00, 0x00, 0x8B, 0x08 } },
    };
    int i;
    for (i = 0; i < 4; i++)
        if (memcmp((const void*)(g_base + k[i].place), k[i].code, 8)) {
            logf_("characters: the code at RVA 0x%X is not the known one - off, they get the camera's motion", k[i].place);
            return 0;
        }
    logf_("characters: on, their bones are read from the renderer");
    return 1;
}
