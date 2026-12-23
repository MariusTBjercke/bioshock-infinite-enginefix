// Rigid things are placed in the world by one matrix, LocalToWorld. Most stand still, but whole blocks of
// Columbia float up and down, and with the camera's motion alone their signs shimmer.
//
// 1. After each draw of a rigid thing with the scene's camera, its matrix is read from the renderer's own
//    copy of the constants and compared with the one of the last picture that came back. This is all that
//    happens to things that stand still. Of one that moved everything is noted that its draw needs.
// 2. At the insert point the noted ones are drawn again with the game's own vertex shader and constants, so
//    vertex formats, groups of instances and wind need no care. There is no pixel shader: they only mark a
//    stencil where their depth is the finished one, give or take one step. Holes in fences stay holes.
// 3. One pass over the screen gives the marked pixels the motion of their thing: from where the point is
//    now, back through the matrix of now, and through the matrix of then.
//
// The same thing in the last frame: same indices and number of instances, and the nearest place. When that is
// not clear, the camera's motion stays.

#include "things.h"
#include "context_state.h"
#include "gpu_timer.h"
#include "helper_client.h"
#include "renderer_constants.h"
#include "roundtrip.h"
#include "shader_store.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
// Made from things.hlsl by build-game.ps1
#include "things_depth.h"
#include "things_motion.h"
#include "things_picture.h"

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)
#define MOST 4096              // things in a frame, 100 bytes each
#define HEADS 1024
#define MOST_MOVED 1020        // 4 rounds with 255 marks
#define MOST_CONSTANTS 4096
#define FARTHEST 200.0         // units in one frame
#define WIDEST 0.5             // change of the matrix: 30 degrees. A propeller that turns faster is a blur anyway

typedef struct {
    const void* indices;       // compared only
    int base;
    UINT start, triangles, instances;
    float local[16];           // LocalToWorld with the shift of its frame
    int next;                  // in the chain of its key, -1 at the end
    int draw;                  // g_draws, -1: not noted
} thing;
#define KEY_BYTES offsetof(thing, local)

typedef struct { thing* t; int n; int head[HEADS]; float shift[3]; } list;

typedef struct {
    ID3D11Buffer *stream[STREAMS], *indices;
    ID3D11InputLayout* layout;
    ID3D11VertexShader* shader;
    UINT stride[STREAMS], offset[STREAMS], index_offset, bytes;
    DXGI_FORMAT index_format;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    float* constants;          // of slot 0; the memory stays for the next frames
    float view[20];            // of slot 1
} noted;

typedef struct { float size[2], jitter[2], unused[4], then[256][16]; } constants;

static list g_lists[2], *g_now = &g_lists[0], *g_old = &g_lists[1];
static noted* g_draws;
static int g_drawCount, g_rigid, g_off;
static things_count g_count;

static ID3D11Device* g_device;
static ID3D11PixelShader *g_depth, *g_motion, *g_picture;
static ID3D11Buffer *g_constants, *g_own[2];
static ID3D11DepthStencilState *g_fill, *g_mark, *g_none;
static ID3D11RasterizerState* g_raster[3];   // one depth step nearer, the same, one further
static struct { ID3D11Texture2D* t; ID3D11DepthStencilView* to; ID3D11ShaderResourceView* mark; UINT width, height; } g_buffer;
static struct { ID3D11Query* q; int used; } g_seen;
static gpu_timer g_timer;

// ---- reading a draw -----------------------------------------------------

static void give_up(const char* where)
{
    g_off = 1;
    g_rigid = 0;
    logf_("things: an exception while %s - off, they get the camera's motion", where);
}

void things_shader(void* vertex_shader)
{
    shader_skin s = { 0 };
    if (!g_off && vertex_shader) shaders_skin(vertex_shader, &s);
    g_rigid = s.rigid;
}

int things_expected(void) { return g_rigid; }

static UINT head_of(const thing* t)
{
    UINT h = (UINT)(uintptr_t)t->indices >> 4;
    h = (h ^ t->start) * 0x9E3779B1u;
    h = (h ^ t->triangles ^ (t->instances << 20) ^ (UINT)t->base) * 0x9E3779B1u;
    return h >> 22;
}

static double place(const list* l, const thing* t, int i) { return (double)t->local[12 + i] - l->shift[i]; }

// The length of a row, where the scale is. Not below 1: a small thing that turns fast is a blur anyway.
static double scale_of(const thing* s, const thing* t, int i)
{
    double a = 0, b = 0;
    int k;
    for (k = 0; k < 3; k++) { a += (double)s->local[i * 4 + k] * s->local[i * 4 + k]; b += (double)t->local[i * 4 + k] * t->local[i * 4 + k]; }
    return max(1, sqrt(max(a, b)));
}

// How far the thing is from one of the other frame, in units; a turn counts like the end of an arm of 100.
static double apart(const list* a, const thing* s, const list* b, const thing* t)
{
    double sum = 0, turn = 0;
    int i, k;
    for (i = 0; i < 3; i++) { double d = place(a, s, i) - place(b, t, i); sum += d * d; }
    for (i = 0; i < 3; i++) {
        double scale = scale_of(s, t, i);
        for (k = 0; k < 3; k++) turn = max(turn, fabs((double)s->local[i * 4 + k] - t->local[i * 4 + k]) / scale);
    }
    return sqrt(sum) + 100 * turn;
}

static const thing* nearest(const list* a, const thing* s, const list* b, double* best, double* second)
{
    const thing* found = NULL;
    int i;
    *best = *second = 1e30;
    for (i = b->n ? b->head[head_of(s)] : -1; i >= 0; i = b->t[i].next) {
        double d;
        if (memcmp(s, &b->t[i], KEY_BYTES)) continue;
        d = apart(a, s, b, &b->t[i]);
        if (d < *best) { *second = *best; *best = d; found = &b->t[i]; }
        else if (d < *second) *second = d;
    }
    return found;
}

// More than what rounding does: the game adds the camera's shift to the place in floats.
static int has_moved(const thing* s, const thing* t)
{
    double most = 0, limit;
    int i, k;
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) if (fabs((double)s->local[i * 4 + k] - t->local[i * 4 + k]) > 2e-6) return 1;
    for (i = 0; i < 3; i++) most = max(most, max(fabs(s->local[12 + i]), fabs(t->local[12 + i])));
    limit = 1e-4 + most * 2.4e-7;
    for (i = 0; i < 3; i++) if (fabs(place(g_now, s, i) - place(g_old, t, i)) > limit) return 1;
    return 0;
}

static int may_be_same(const thing* s, const thing* t)
{
    double sum = 0;
    int i, k;
    for (i = 0; i < 3; i++) { double d = place(g_now, s, i) - place(g_old, t, i); sum += d * d; }
    for (i = 0; i < 3; i++) {
        double widest = WIDEST * scale_of(s, t, i);
        for (k = 0; k < 3; k++) if (fabs((double)s->local[i * 4 + k] - t->local[i * 4 + k]) > widest) return 0;
    }
    return sum < FARTHEST * FARTHEST;
}

static void drop_noted(noted* d)
{
    int i;
    for (i = 0; i < STREAMS; i++) DROP(d->stream[i]);
    DROP(d->indices); DROP(d->layout); DROP(d->shader);
}

// Everything its draw needs. -1 when this draw does not write the scene's depth: another one of it may.
static int note(const char* renderer, ID3D11DeviceContext* c, const float* view)
{
    ID3D11DepthStencilView* target = NULL;
    ID3D11DepthStencilState* state = NULL;
    D3D11_DEPTH_STENCIL_DESC z = { 0 };
    const float* from;
    noted* d;
    UINT ref, bytes = 0;
    if (g_drawCount == MOST_MOVED) { g_count.full++; return -1; }
    ID3D11DeviceContext_OMGetRenderTargets(c, 0, NULL, &target);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &state, &ref);
    if (state) ID3D11DepthStencilState_GetDesc(state, &z);
    DROP(state);
    if (!target) return -1;
    DROP(target);
    if (!z.DepthEnable || z.DepthWriteMask != D3D11_DEPTH_WRITE_MASK_ALL) return -1;
    from = renderer_constants(renderer, 0, 64, &bytes);
    if (!from || bytes > MOST_CONSTANTS) return -1;
    if (!g_draws) g_draws = (noted*)calloc(MOST_MOVED, sizeof *g_draws);
    if (!g_draws) return -1;
    d = &g_draws[g_drawCount];
    if (d->bytes < bytes) {
        float* more = (float*)realloc(d->constants, bytes);
        if (!more) return -1;
        g_count.kb += (bytes - d->bytes);
        d->constants = more;
        d->bytes = bytes;
    }
    memcpy(d->constants, from, bytes);
    memcpy(d->view, view, sizeof d->view);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &d->topology);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, STREAMS, d->stream, d->stride, d->offset);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &d->indices, &d->index_format, &d->index_offset);
    ID3D11DeviceContext_IAGetInputLayout(c, &d->layout);
    ID3D11DeviceContext_VSGetShader(c, &d->shader, NULL, NULL);
    if (d->topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || !d->indices || !d->layout || !d->shader) { drop_noted(d); return -1; }
    return g_drawCount++;
}

static void read_draw(const char* renderer, ID3D11DeviceContext* c, const void* indices, int base, UINT start, UINT triangles)
{
    const float *globals, *view;
    const thing* old;
    thing one, *t;
    double best, second;
    UINT h;
    int i;
    if (!triangles) return;
    globals = renderer_constants(renderer, 0, 64, NULL);
    view = renderer_constants(renderer, 1, 80, NULL);
    // The view's matrix says that this is the picture, and also that this memory is what we think.
    if (!globals || !view || !camera_is_bound(view)) return;
    if (!g_now->t) {
        g_now->t = (thing*)malloc(MOST * sizeof(thing));
        if (!g_now->t) { g_off = 1; return; }
    }
    if (!g_now->n) { memset(g_now->head, 0xFF, sizeof g_now->head); memcpy(g_now->shift, camera_shift(), sizeof g_now->shift); }
    one.indices = indices;
    one.base = base;
    one.start = start;
    one.triangles = triangles;
    one.instances = max(1, renderer_instances(renderer));
    memcpy(one.local, globals, sizeof one.local);
    h = head_of(&one);
    // The game draws most things several times: depth alone, colour, light.
    for (i = g_now->head[h]; i >= 0 && memcmp(&one, &g_now->t[i], offsetof(thing, next)); i = g_now->t[i].next) { }
    if (i >= 0) t = &g_now->t[i];
    else {
        if (g_now->n == MOST) { g_count.full++; return; }
        t = &g_now->t[g_now->n];
        *t = one;
        t->draw = -1;
        t->next = g_now->head[h];
        g_now->head[h] = g_now->n++;
        g_count.seen++;
    }
    if (t->draw >= 0) return;
    old = nearest(g_now, t, g_old, &best, &second);
    if (old && has_moved(t, old) && may_be_same(t, old)) t->draw = note(renderer, c, view);
}

void things_drawn(void* renderer, ID3D11DeviceContext* c, const void* indices, int base, UINT start, UINT triangles)
{
    double t = now_ms();
    __try { read_draw((const char*)renderer, c, indices, base, start, triangles); }
    __except (EXCEPTION_EXECUTE_HANDLER) { give_up("reading one"); }
    g_count.cpu_ms += now_ms() - t;
}

// ---- drawing ------------------------------------------------------------

int things_open(ID3D11Device* device)
{
    D3D11_BUFFER_DESC b = { sizeof(constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_DEPTH_STENCIL_DESC d = { 0 };
    D3D11_QUERY_DESC pixels = { D3D11_QUERY_OCCLUSION, 0 };
    D3D11_RASTERIZER_DESC r = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    int i;
    things_close();
    g_device = device;
    ID3D11Device_AddRef(device);
    gpu_timer_open(&g_timer, device);
    ID3D11Device_CreateQuery(device, &pixels, &g_seen.q);
    if (FAILED(ID3D11Device_CreatePixelShader(device, k_things_depth, sizeof k_things_depth, NULL, &g_depth)) ||
        FAILED(ID3D11Device_CreatePixelShader(device, k_things_motion, sizeof k_things_motion, NULL, &g_motion)) ||
        FAILED(ID3D11Device_CreatePixelShader(device, k_things_picture, sizeof k_things_picture, NULL, &g_picture)) ||
        FAILED(ID3D11Device_CreateBuffer(device, &b, NULL, &g_constants))) return 0;
    for (i = 0; i < 2; i++) {
        b.ByteWidth = i ? 80 : MOST_CONSTANTS;
        if (FAILED(ID3D11Device_CreateBuffer(device, &b, NULL, &g_own[i]))) return 0;
    }
    d.DepthEnable = TRUE;
    d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    d.DepthFunc = D3D11_COMPARISON_ALWAYS;
    d.FrontFace.StencilFailOp = d.FrontFace.StencilDepthFailOp = d.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    d.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    d.BackFace = d.FrontFace;
    if (FAILED(ID3D11Device_CreateDepthStencilState(device, &d, &g_fill))) return 0;
    d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    d.DepthFunc = D3D11_COMPARISON_EQUAL;
    d.StencilEnable = TRUE;
    d.StencilReadMask = d.StencilWriteMask = 0xFF;
    d.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
    d.BackFace = d.FrontFace;
    if (FAILED(ID3D11Device_CreateDepthStencilState(device, &d, &g_mark))) return 0;
    d.DepthEnable = d.StencilEnable = FALSE;
    if (FAILED(ID3D11Device_CreateDepthStencilState(device, &d, &g_none))) return 0;
    r.DepthClipEnable = TRUE;
    for (i = 0; i < 3; i++) {   // both sides: the depth tells which one is seen
        r.DepthBias = i - 1;
        if (FAILED(ID3D11Device_CreateRasterizerState(device, &r, &g_raster[i]))) return 0;
    }
    return 1;
}

static void drop_buffer(void)
{
    DROP(g_buffer.t); DROP(g_buffer.to); DROP(g_buffer.mark);
    g_buffer.width = g_buffer.height = 0;
}

void things_close(void)
{
    int i;
    drop_buffer();
    gpu_timer_close(&g_timer);
    DROP(g_seen.q); g_seen.used = 0;
    DROP(g_depth); DROP(g_motion); DROP(g_picture); DROP(g_constants); DROP(g_own[0]); DROP(g_own[1]);
    DROP(g_fill); DROP(g_mark); DROP(g_none);
    for (i = 0; i < 3; i++) DROP(g_raster[i]);
    DROP(g_device);
}

static int have_buffer(UINT width, UINT height)
{
    D3D11_TEXTURE2D_DESC d = { width, height, 1, 1, DXGI_FORMAT_R24G8_TYPELESS, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    D3D11_DEPTH_STENCIL_VIEW_DESC to = { DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, { 0 } };
    D3D11_SHADER_RESOURCE_VIEW_DESC mark = { DXGI_FORMAT_X24_TYPELESS_G8_UINT, D3D11_SRV_DIMENSION_TEXTURE2D, { 0 } };
    if (g_buffer.width == width && g_buffer.height == height) return 1;
    drop_buffer();
    mark.Texture2D.MipLevels = 1;
    if (FAILED(ID3D11Device_CreateTexture2D(g_device, &d, NULL, &g_buffer.t)) ||
        FAILED(ID3D11Device_CreateDepthStencilView(g_device, (ID3D11Resource*)g_buffer.t, &to, &g_buffer.to)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(g_device, (ID3D11Resource*)g_buffer.t, &mark, &g_buffer.mark))) {
        drop_buffer();
        roundtrip_note("no memory for the marks of moving things, they get the camera's motion");
        return 0;
    }
    g_buffer.width = width;
    g_buffer.height = height;
    return 1;
}

// The one in the last picture. It has to be so from both sides, and well before the next one.
static const thing* partner(const thing* t)
{
    double best, second, best_back, second_back;
    const thing* old = nearest(g_now, t, g_old, &best, &second);
    if (!old || !has_moved(t, old) || !may_be_same(t, old)) return NULL;
    if (nearest(g_old, old, g_now, &best_back, &second_back) != t || second <= 3 * best || second_back <= 3 * best_back) { g_count.unclear++; return NULL; }
    return old;
}

// The camera of then sees the world after the movement of the thing, undone.
static int then_of(const thing* t, const thing* old, const camera* now, const camera* before, float out[16])
{
    camera moved = *before;
    double sum;
    float a[16], b[16];
    int r, c, k;
    // camera_reproject works with "position + shift" of both cameras. With the thing's own coordinates in
    // place of the world, both shifts are nothing, and the matrices have LocalToWorld in them.
    camera from = *now;
    for (r = 0; r < 4; r++) for (c = 0; c < 4; c++) {
        for (sum = 0, k = 0; k < 4; k++) sum += (double)t->local[r * 4 + k] * now->vp[k * 4 + c];
        a[r * 4 + c] = (float)sum;
        for (sum = 0, k = 0; k < 4; k++) sum += (double)old->local[r * 4 + k] * before->vp[k * 4 + c];
        b[r * 4 + c] = (float)sum;
    }
    memcpy(from.vp, a, sizeof a);
    memcpy(moved.vp, b, sizeof b);
    memset(from.shift, 0, sizeof from.shift);
    memset(moved.shift, 0, sizeof moved.shift);
    return camera_reproject(&from, &moved, out);
}

static void mark_one(ID3D11DeviceContext* c, const thing* t, UINT mark)
{
    const noted* d = &g_draws[t->draw];
    static float whole[MOST_CONSTANTS / 4];   // a constant buffer is only updated as a whole
    int i;
    memcpy(whole, d->constants, d->bytes);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g_own[1], 0, NULL, d->view, 0, 0);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g_own[0], 0, NULL, whole, 0, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, d->topology);
    ID3D11DeviceContext_IASetInputLayout(c, d->layout);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, STREAMS, d->stream, d->stride, d->offset);
    ID3D11DeviceContext_IASetIndexBuffer(c, d->indices, d->index_format, d->index_offset);
    ID3D11DeviceContext_VSSetShader(c, d->shader, NULL, 0);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_mark, mark);
    for (i = 0; i < 3; i++) {
        ID3D11DeviceContext_RSSetState(c, g_raster[i]);
        if (t->instances > 1) ID3D11DeviceContext_DrawIndexedInstanced(c, t->triangles * 3, t->instances, t->start, t->base, 0);
        else ID3D11DeviceContext_DrawIndexed(c, t->triangles * 3, t->start, t->base);
    }
}

typedef struct { ID3D11RenderTargetView* to; ID3D11VertexShader* corner; ID3D11ShaderResourceView* depth; ID3D11RasterizerState* raster; } pass;

static void screen(ID3D11DeviceContext* c, const pass* p, ID3D11PixelShader* shader)
{
    ID3D11DeviceContext_RSSetState(c, p->raster);
    ID3D11DeviceContext_IASetInputLayout(c, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(c, p->corner, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, shader, NULL, 0);
    ID3D11DeviceContext_Draw(c, 3, 0);
}

static void finish_round(ID3D11DeviceContext* c, const pass* p, const constants* k, int picture)
{
    ID3D11ShaderResourceView* view[2];
    view[0] = p->depth; view[1] = g_buffer.mark;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g_constants, 0, NULL, k, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &p->to, NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(c, g_none, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_constants);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, view);
    if (g_seen.q && !g_seen.used) ID3D11DeviceContext_Begin(c, (ID3D11Asynchronous*)g_seen.q);
    screen(c, p, picture ? g_picture : g_motion);
    if (g_seen.q && !g_seen.used) { ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g_seen.q); g_seen.used = 1; }
}

static void begin_round(ID3D11DeviceContext* c, const pass* p, int first)
{
    ID3D11ShaderResourceView* view[2] = { NULL, NULL };
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, view);
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, g_buffer.to);
    ID3D11DeviceContext_ClearDepthStencilView(c, g_buffer.to, D3D11_CLEAR_STENCIL, 1, 0);
    if (first) {
        ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &p->depth);
        ID3D11DeviceContext_OMSetDepthStencilState(c, g_fill, 0);
        screen(c, p, g_depth);
    }
    ID3D11DeviceContext_PSSetShader(c, NULL, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 2, g_own);
}

static void draw_all(ID3D11DeviceContext* c, const pass* p, const camera* now, const camera* before, int picture)
{
    static constants k;   // too large for the stack; one thread
    UINT64 pixels;
    UINT mark = 0;
    int i, round = 0;
    if (g_seen.used && ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g_seen.q, &pixels, sizeof pixels, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
        g_count.pixels += (double)pixels;
        g_count.pixel_frames++;
        g_seen.used = 0;
    }
    k.size[0] = now->width; k.size[1] = now->height;
    memcpy(k.jitter, now->jitter, sizeof k.jitter);
    for (i = 0; i < g_now->n; i++) {
        const thing *t = &g_now->t[i], *old;
        if (t->draw < 0) continue;
        g_count.moved++;
        old = partner(t);
        if (!old || !then_of(t, old, now, before, k.then[mark + 1])) continue;
        if (!mark) {
            if (!round && !have_buffer((UINT)now->width, (UINT)now->height)) return;
            begin_round(c, p, !round);
            round++;
        }
        mark_one(c, t, ++mark);
        g_count.drawn++;
        if (mark == 255) { finish_round(c, p, &k, picture); mark = 0; }
    }
    if (mark) finish_round(c, p, &k, picture);
}

void things_draw(ID3D11DeviceContext* c, ID3D11RenderTargetView* to, ID3D11VertexShader* corner, ID3D11ShaderResourceView* depth,
                 const camera* now, const camera* before, int picture)
{
    double t = now_ms();
    pass p;
    int timer;
    if (!g_cfg.things || g_off || !g_raster[2] || !g_drawCount || !g_old->n) return;
    p.to = to; p.corner = corner; p.depth = depth; p.raster = g_raster[1];
    timer = gpu_timer_start(&g_timer, c, &g_count.gpu_ms, &g_count.gpu_frames);
    __try { draw_all(c, &p, now, before, picture); }
    __except (EXCEPTION_EXECUTE_HANDLER) { give_up("drawing one"); }
    gpu_timer_stop(&g_timer, c, timer);
    g_count.cpu_ms += now_ms() - t;
}

// ---- from frame to frame ------------------------------------------------

static void drop_draws(void)
{
    while (g_drawCount) drop_noted(&g_draws[--g_drawCount]);
}

void things_keep(void)
{
    list* l = g_old;
    if (!g_cfg.things) return;
    drop_draws();
    g_old = g_now;
    g_now = l;
    g_now->n = 0;
    g_count.frames++;
}

void things_forget(void) { g_old->n = 0; }

void things_frame_end(void)
{
    g_rigid = 0;
    drop_draws();
    g_now->n = 0;
}

void things_counted(things_count* out)
{
    UINT bytes = g_count.kb;
    *out = g_count;
    out->kb = (bytes + (UINT)((g_lists[0].t != NULL) + (g_lists[1].t != NULL)) * MOST * (UINT)sizeof(thing) + (g_draws ? MOST_MOVED * (UINT)sizeof(noted) : 0)) / 1024;
    memset(&g_count, 0, sizeof g_count);
    g_count.kb = bytes;
}

int things_install(void)
{
    if (!renderer_constants_known("things")) return 0;
    logf_("things: on, their matrices are read from the renderer");
    return 1;
}
