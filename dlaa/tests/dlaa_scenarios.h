// Scenarios for DLAA in the game: camera, jitter and motion vectors (game/camera.c, motion_pass.c),
// part of game_standin.c. The helper only copies here (debug_copy), so they run in software. Only
// dlaa_real uses DLSS.
#pragma once
#include <math.h>
#include "../include/dsf_dlss5_protocol.h"

void synthetic_view(int frame, float out[15]);
void synthetic_render(unsigned w, unsigned h, int frame, float jx, float jy, float* linear, float* depth);
float synthetic_tone(float linear);
void synthetic_jitter(int i, float* x, float* y);
void synthetic_path(int path);
void synthetic_walker(int frame, float corners[12]);

// ---- matrices, row vectors ----------------------------------------------

typedef struct { double m[16]; } matrix;

static matrix times(matrix a, matrix b)
{
    matrix o;
    int r, c, k;
    for (r = 0; r < 4; r++) for (c = 0; c < 4; c++) for (o.m[r * 4 + c] = 0, k = 0; k < 4; k++) o.m[r * 4 + c] += a.m[r * 4 + k] * b.m[k * 4 + c];
    return o;
}

static matrix inverse_of(matrix a)
{
    matrix o = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
    int i, j, k;
    for (i = 0; i < 4; i++) {
        double d;
        int best = i;
        for (k = i + 1; k < 4; k++) if (fabs(a.m[k * 4 + i]) > fabs(a.m[best * 4 + i])) best = k;
        for (j = 0; j < 4; j++) {
            d = a.m[i * 4 + j]; a.m[i * 4 + j] = a.m[best * 4 + j]; a.m[best * 4 + j] = d;
            d = o.m[i * 4 + j]; o.m[i * 4 + j] = o.m[best * 4 + j]; o.m[best * 4 + j] = d;
        }
        d = a.m[i * 4 + i];
        for (j = 0; j < 4; j++) { a.m[i * 4 + j] /= d; o.m[i * 4 + j] /= d; }
        for (k = 0; k < 4; k++) if (k != i) {
            d = a.m[k * 4 + i];
            for (j = 0; j < 4; j++) { a.m[k * 4 + j] -= d * a.m[i * 4 + j]; o.m[k * 4 + j] -= d * o.m[i * 4 + j]; }
        }
    }
    return o;
}

static void transform(const double* p, matrix m, double* o)
{
    int c, k;
    for (c = 0; c < 4; c++) for (o[c] = 0, k = 0; k < 4; k++) o[c] += p[k] * m.m[k * 4 + c];
}

// ---- a camera and the game's view of it ---------------------------------

typedef struct { double at[3], right[3], up[3], forward[3], p00, p11, p22, p32; UINT w, h; const void* state; } eye;
static int g_player, g_otherPlayer;          // addresses for the view state

static eye look_from(double x, double y, double z, double yaw, double pitch, double fov, UINT w, UINT h)
{
    eye e = { { 0 } };
    double cy = cos(yaw), sy = sin(yaw), cp = cos(pitch), sp = sin(pitch);
    // The game keeps positions as floats: far from the origin that is a coarse grid.
    e.at[0] = (float)x; e.at[1] = (float)y; e.at[2] = (float)z;
    e.right[0] = cy; e.right[2] = -sy;
    e.forward[0] = sy * cp; e.forward[1] = sp; e.forward[2] = cy * cp;
    e.up[0] = -sy * sp; e.up[1] = cp; e.up[2] = -cy * sp;
    e.p00 = 1 / tan(fov * 3.14159265358979 / 360);
    e.p11 = e.p00 * w / h;
    e.p22 = 0.999; e.p32 = -0.999 * 20;
    e.w = w; e.h = h;
    e.state = &g_player;
    return e;
}

static matrix turn_of(const eye* e)
{
    matrix v = { { 0 } };
    int i;
    for (i = 0; i < 3; i++) { v.m[i * 4] = e->right[i]; v.m[i * 4 + 1] = e->up[i]; v.m[i * 4 + 2] = e->forward[i]; }
    v.m[15] = 1;
    return v;
}

static matrix projection_of(const eye* e)
{
    matrix p = { { 0 } };
    p.m[0] = e->p00; p.m[5] = e->p11; p.m[10] = e->p22; p.m[11] = 1; p.m[14] = e->p32;
    return p;
}

static void put(char* view, UINT offset, matrix m) { int i; for (i = 0; i < 16; i++) ((float*)(view + offset))[i] = (float)m.m[i]; }
static matrix get(const char* view, UINT offset) { matrix m; int i; for (i = 0; i < 16; i++) m.m[i] = ((const float*)(view + offset))[i]; return m; }

// The view as the game makes it. What the plugin has no business with holds a pattern.
static void fill_view(char* view, const eye* e)
{
    matrix turn = turn_of(e), p = projection_of(e), move = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } }, screen = { { 0 } }, whole;
    int i;
    memset(view, 0x5A, 0x6D0);
    for (i = 0; i < 3; i++) { move.m[12 + i] = -e->at[i]; ((float*)(view + 0x230))[i] = (float)-e->at[i]; ((float*)(view + 0x380))[i] = (float)e->at[i]; }
    whole = times(move, turn);
    *(const void**)(view + 0x08) = e->state;
    ((float*)(view + 0x34))[0] = ((float*)(view + 0x34))[1] = 0;
    ((float*)(view + 0x3C))[0] = (float)e->w; ((float*)(view + 0x3C))[1] = (float)e->h;
    ((int*)(view + 0x54))[0] = ((int*)(view + 0x54))[1] = 0;
    ((int*)(view + 0x54))[2] = (int)e->w; ((int*)(view + 0x54))[3] = (int)e->h;
    for (i = 0; i < 4; i++) ((float*)(view + 0x4F0))[i] = i == 1 ? -0.5f : 0.5f;
    put(view, 0x70, whole);
    put(view, 0xB0, p);
    put(view, 0x170, turn);
    put(view, 0x1B0, times(turn, p));
    put(view, 0x1F0, inverse_of(times(turn, p)));
    put(view, 0x240, times(whole, p));
    put(view, 0x280, inverse_of(p));
    put(view, 0x300, inverse_of(times(whole, p)));
    screen.m[0] = screen.m[5] = 1; screen.m[10] = e->p22; screen.m[11] = 1; screen.m[14] = e->p32;
    put(view, 0x340, times(screen, inverse_of(times(whole, p))));
}

// Where a point relative to the camera is on the screen, in pixels (0.5 is the middle of the first).
static int on_screen(const double* rel, matrix m, UINT w, UINT h, double* x, double* y)
{
    double p[4], o[4];
    p[0] = rel[0]; p[1] = rel[1]; p[2] = rel[2]; p[3] = 1;
    transform(p, m, o);
    *x = (o[0] / o[3] + 1) * w / 2;
    *y = (1 - o[1] / o[3]) * h / 2;
    return o[3] > 0;
}

// The same point through the untouched and the changed matrices, there and back.
static int moved_by(const char* before, const char* after, double dx, double dy, double limit)
{
    static const struct { UINT forward, back; int near_origin; } pair[] = { { 0x1B0, 0x1F0, 1 }, { 0x240, 0x300, 0 }, { 0xB0, 0x280, 2 } };
    static const UINT changed[] = { 0xB0, 0x1B0, 0x1F0, 0x240, 0x280, 0x300, 0x340 };
    UINT w = (UINT)*(const float*)(before + 0x3C), h = (UINT)*(const float*)(before + 0x40);
    matrix back = inverse_of(get(before, 0x1B0));
    double worst[3] = { 0, 0, 0 }, worst_back = 0;
    int i, k, r, clean = 1;
    for (i = 0; i < 200; i++) {
        double ndc[4], rel[4], x, y, u, v;
        ndc[0] = sin(i * 1.7); ndc[1] = cos(i * 2.9); ndc[2] = 0.999 * (1 - 20 / (50.0 + i * 40)); ndc[3] = 1;
        transform(ndc, back, rel);
        for (r = 0; r < 3; r++) rel[r] /= rel[3];
        for (k = 0; k < 3; k++) {
            double p[4], clip[4], again[4];
            for (r = 0; r < 3; r++) p[r] = pair[k].near_origin == 0 ? rel[r] - ((const float*)(before + 0x230))[r] : rel[r];
            if (pair[k].near_origin == 2) { double t[4]; p[3] = 1; transform(p, get(before, 0x170), t); memcpy(p, t, sizeof t); }
            on_screen(p, get(before, pair[k].forward), w, h, &x, &y);
            on_screen(p, get(after, pair[k].forward), w, h, &u, &v);
            worst[k] = max(worst[k], max(fabs(u - x - dx), fabs(v - y - dy)));
            // The new inverse takes the new place on the screen back to the same point.
            p[3] = 1;
            transform(p, get(after, pair[k].forward), clip);
            for (r = 0; r < 4; r++) clip[r] /= clip[3] ? (r == 3 ? 1 : clip[3]) : 1;
            clip[3] = 1;
            transform(clip, get(after, pair[k].back), again);
            for (r = 0; r < 3; r++) worst_back = max(worst_back, fabs(again[r] / again[3] - p[r]) / (50.0 + i * 40));
        }
        {   // screen to world: takes (x w, y w, w, 1)
            double p[4], clip[4], again[4];
            for (r = 0; r < 3; r++) p[r] = rel[r] - ((const float*)(before + 0x230))[r];
            p[3] = 1;
            transform(p, get(after, 0x240), clip);
            clip[2] = clip[3]; clip[3] = 1;
            transform(clip, get(after, 0x340), again);
            for (r = 0; r < 3; r++) worst_back = max(worst_back, fabs(again[r] / again[3] - p[r]) / (50.0 + i * 40));
        }
    }
    for (i = 0; i < 0x6D0; i++) {
        for (k = 0; k < 7 && !((UINT)i >= changed[k] && (UINT)i < changed[k] + 64); k++) { }
        if (k == 7 && before[i] != after[i]) clean = 0;
    }
    printf("        shift wrong by at most %.5f pixels (near the camera), %.5f (world), %.5f (projection); inverse by %.6f of the distance\n",
           worst[0], worst[1], worst[2], worst_back);
    // The world matrix is only as good as the game's floats: at 70,000 units a step is 0.008 units.
    return worst[0] < limit && worst[2] < limit && worst[1] < limit + 0.02 && worst_back < 0.002 && clean;
}

// ---- the camera's part of a frame ---------------------------------------

typedef struct { char source[0x6D0]; eye e; char* view; game_scene_renderer* renderer; double jitter[2]; int made; UINT w, h; } shot;   // w, h: drawn with so many pixels

static struct {
    shot *now, *before;          // drawn in this frame, and the last one that came back
    int no_buffer, no_view, cut; // leave out the depth buffer or the camera; the game's own flag
    const char* also;            // another view that is used in the same frame
    UINT back;                   // frames that came back
    int sent;                    // this one did
    DsfDlss5Frame message;
    double worst;                // error of the motion vectors, pixels
    double largest;              // the largest one of them
    int weapon_wrong;
    ID3D11Texture2D* read;
    float* depth;
    ID3D11DepthStencilState* mark;
    int (*truth)(UINT x, UINT y, double* want);   // characters.h: another motion, or 0 to leave the pixel out
} cam;
#define WEAPON(x, y, p) ((x) >= (p)->w * 3 / 4 && (y) >= (p)->h * 3 / 4)
static eye drawn_eye(const shot* p) { eye e = p->e; e.w = p->w; e.h = p->h; return e; }

static float from_half(unsigned short h)
{
    int e = h >> 10 & 31, m = h & 1023;
    float v = e ? (float)ldexp(1024 + m, e - 25) : (float)ldexp(m, -24);
    return h & 0x8000 ? -v : v;
}
static unsigned short to_half(float f)
{
    int e;
    double m;
    if (!(f > 0)) return 0;
    if (f > 65000) f = 65000;
    m = frexp(f, &e);            // 0.5 to 1
    if (e < -13) return (unsigned short)(f * 16777216.0 + 0.5);
    return (unsigned short)(((e + 14) << 10) + (int)(m * 2048 - 1024 + 0.5));
}

// The game thread: a view, and the call that makes the renderer.
static void take_shot(shot* p, eye e)
{
    game_family f;
    game_scene_renderer* r;
    fill_view(p->source, &e);
    f.view = p->source;
    r = (game_scene_renderer*)SCENE_CALL(&g_sceneRenderer[g_viewsMade % 4], NULL, &f, (void*)0x1234, 0);
    p->view = r->views;
    p->renderer = r;
    p->e = e;
    p->w = ((UINT*)(p->view + 0x54))[2]; p->h = ((UINT*)(p->view + 0x54))[3];
    p->jitter[0] = ((float*)(p->view + 0xB0))[8] * *(const float*)(p->view + 0x3C) / 2;
    p->jitter[1] = ((float*)(p->view + 0xB0))[9] * *(const float*)(p->view + 0x40) / -2;
}

static void bind_view(const char* view) { GAME(set_view_t, 0x1AC)(&g_renderer, NULL, view, (const float*)(view + 0x1B0), (const float*)(view + 0x380)); }

// A world of hills with something far away above.
static double distance_at(double x, double y, UINT h) { return y < h / 4.0 ? 400000 : 60 + 2000 * (1 + sin(x * 0.05) * cos(y * 0.07)); }

// The point that is seen at a place on the screen, relative to the camera.
static double seen_at(const eye* e, double x, double y, double* rel)
{
    double z = distance_at(x, y, e->h), a = (2 * x / e->w - 1) / e->p00 * z, b = (1 - 2 * y / e->h) / e->p11 * z;
    int i;
    for (i = 0; i < 3; i++) rel[i] = e->right[i] * a + e->up[i] * b + e->forward[i] * z;
    return e->p22 + e->p32 / z;
}

static void draw_camera(scene* s)
{
    ID3D11DeviceContext* c = s->ctx;
    ID3D11ShaderResourceView* none[2] = { NULL, NULL };
    D3D11_VIEWPORT v = { 0 };
    UINT x, y;
    double rel[3];
    eye e = drawn_eye(cam.now);
    for (y = 0; y < s->h; y++) for (x = 0; x < s->w; x++)
        cam.depth[y * s->w + x] = x >= e.w || y >= e.h ? 0.5f : (float)seen_at(&e, x + 0.5 - cam.now->jitter[0], y + 0.5 - cam.now->jitter[1], rel);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)rt.depth, 0, NULL, cam.depth, s->w * 4, 0);
    if (cam.cut) *(int*)(cam.now->view + 0x10A0) |= 2;
    if (!cam.no_view) bind_view(cam.now->view);
    if (cam.also) bind_view(cam.also);
    // A draw of the scene, with the depth buffer, that marks the weapon.
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, none);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &s->hdr, cam.no_buffer ? NULL : s->dsv);
    ID3D11DeviceContext_OMSetDepthStencilState(c, cam.mark, 0x80);
    v.TopLeftX = (float)(e.w * 3 / 4); v.TopLeftY = (float)(e.h * 3 / 4);
    v.Width = (float)e.w - v.TopLeftX; v.Height = (float)e.h - v.TopLeftY; v.MaxDepth = 1;
    ID3D11DeviceContext_RSSetViewports(c, 1, &v);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&rt.other + 8);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);
}

static ID3D11Texture2D* cam_slot(int slot) { return ((ID3D11Texture2D* (__cdecl*)(int))(void*)GetProcAddress(g_plugin, "dlaa_roundtrip_texture"))(slot); }
static UINT cam_last(DsfDlss5Frame* f) { return ((UINT (__cdecl*)(void*, UINT))(void*)GetProcAddress(g_plugin, "dlaa_roundtrip_last"))(f, sizeof *f); }

// Every motion vector against the true one.
static void check_motion(scene* s)
{
    ID3D11Texture2D* t = cam_slot(DSF_DLSS5_SLOT_MOTION);
    matrix then = { { 0 } };
    D3D11_MAPPED_SUBRESOURCE m;
    UINT x, y;
    eye e = drawn_eye(cam.now);
    int reset = cam.message.flags & DSF_DLSS5_FRAME_RESET, i;
    if (cam.before) then = times(turn_of(&cam.before->e), projection_of(&cam.before->e));
    if (t) ID3D11DeviceContext_CopySubresourceRegion(s->ctx, (ID3D11Resource*)cam.read, 0, 0, 0, 0, (ID3D11Resource*)t, 0, NULL);
    if (!t || FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)cam.read, 0, D3D11_MAP_READ, 0, &m))) { cam.worst = 1e9; return; }
    for (y = 0; y < e.h; y++) {
        const unsigned short* row = (const unsigned short*)((const char*)m.pData + y * m.RowPitch);
        for (x = 0; x < e.w; x++) {
            double got[2], want[2] = { 0, 0 }, rel[3], sx = x + 0.5 - cam.now->jitter[0], sy = y + 0.5 - cam.now->jitter[1], px, py, size;
            got[0] = from_half(row[x * 2]); got[1] = from_half(row[x * 2 + 1]);
            if (!cam.no_buffer && WEAPON(x, y, cam.now)) { if (got[0] != 0 || got[1] != 0) cam.weapon_wrong++; continue; }
            if (!reset && cam.before) {
                seen_at(&e, sx, sy, rel);
                for (i = 0; i < 3; i++) rel[i] += cam.now->e.at[i] - cam.before->e.at[i];
                if (on_screen(rel, then, e.w, e.h, &px, &py)) { want[0] = max(-16000, min(16000, px - sx)); want[1] = max(-16000, min(16000, py - sy)); }
            }
            if (cam.truth && !cam.truth(x, y, want)) continue;
            size = max(fabs(want[0]), fabs(want[1]));
            cam.largest = max(cam.largest, size);
            // One step of a 16-bit number of this size.
            size = size > 1e-4 ? ldexp(1, (int)floor(log2(size)) - 10) : 0;
            cam.worst = max(cam.worst, max(fabs(got[0] - want[0]), fabs(got[1] - want[1])) - size);
        }
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)cam.read, 0);
}

// The drawing thread: a frame with this camera.
static void draw_shot(scene* s, shot* p)
{
    UINT n;
    cam.now = p;
    frame(s, 1, NULL);
    n = cam_last(&cam.message);
    cam.sent = n != cam.back;
    cam.back = n;
    if (!cam.sent) return;
    check_motion(s);
    cam.before = p;
}

static int jitter_fits(const shot* p) { return fabs(cam.message.jitter[0] - p->jitter[0]) < 1e-3 && fabs(cam.message.jitter[1] - p->jitter[1]) < 1e-3; }
static int has_jitter(const shot* p) { return p->jitter[0] != 0 || p->jitter[1] != 0; }

static void cam_ini(int bypass, const char* dlaa)
{
    char path[MAX_PATH];
    FILE* f;
    rt_ini(1, 1000, 100);
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    WritePrivateProfileStringA("roundtrip", "bypass", bypass ? "1" : "0", path);
    if (fopen_s(&f, path, "a")) return;
    fprintf(f, "[dlaa]\n%s\n", dlaa);
    fclose(f);
}

static void cam_scene(scene* s, UINT w, UINT h)
{
    D3D11_TEXTURE2D_DESC d = { w, h, 1, 1, DXGI_FORMAT_R16G16_FLOAT, { 1, 0 }, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0 };
    D3D11_DEPTH_STENCIL_DESC z = { 0 };
    rt_scene(s, w, h);
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &cam.read);
    z.StencilEnable = TRUE; z.StencilReadMask = z.StencilWriteMask = 0xFF; z.DepthFunc = D3D11_COMPARISON_ALWAYS;
    z.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    z.FrontFace.StencilPassOp = z.FrontFace.StencilFailOp = z.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_REPLACE;
    z.BackFace = z.FrontFace;
    ID3D11Device_CreateDepthStencilState(s->dev, &z, &cam.mark);
    cam.depth = (float*)malloc((size_t)w * h * 4);
    rt.camera = draw_camera;
}

static ULONG cam_destroy(scene* s, ULONG* a, ULONG* b)
{
    DROP(cam.read);
    DROP(cam.mark);
    return rt_destroy(s, a, b);
}

static shot g_shots[2048];
static int g_shot;
static shot* next_shot(eye e) { take_shot(&g_shots[++g_shot % 2048], e); return &g_shots[g_shot % 2048]; }

static int cam_ready(scene* s, eye e)
{
    double end = now() + 15;
    while (now() < end && rt_state() != RT_READY) { draw_shot(s, next_shot(e)); Sleep(5); }
    if (rt_state() != RT_READY) return 0;
    rt_switch(1);      // the last frame may have been the first one with the helper
    cam.before = NULL; cam.worst = cam.largest = 0; cam.weapon_wrong = 0;
    rt.exact = rt.wrong = 0;
    return 1;
}

static void cam_close(scene* s)
{
    ULONG a, b;
    int i;
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    check("everything is released", rt_state() == RT_IDLE && !cam_destroy(s, &a, &b) && !a && !b);
}

// ---- motion vectors for all kinds of movement ---------------------------

static int dlaa_motion(void)
{
    static const char* const k_what[] = { "a still camera", "turning", "walking", "aiming (field of view)", "all at once" };
    scene s;
    HANDLE h;
    eye e;
    double seen[16][2];
    double yaw = 0.4, step = 0, fov = 82;
    int i, k, n, wrong_jitter = 0, resets = 0, different = 0;
    game_build();
    cam_ini(0, "debug_copy=1");
    load_plugin();
    cam_scene(&s, 320, 180);
    check("the call and the slot for the camera are hooked", log_has("hook: make scene renderer, call at RVA 0x4A54F6") && log_has("hook: set view parameters"));
    e = look_from(70000, 300, -41000, 0.4, 0.1, 82, 320, 180);
    check("the helper gets ready", cam_ready(&s, e));
    h = open_helper();
    CloseHandle(h);
    draw_shot(&s, next_shot(e));
    check("the first picture has no jitter and no history", cam.sent && !has_jitter(cam.now) && cam.message.flags & DSF_DLSS5_FRAME_RESET);
    for (k = 0; k < 5; k++) {
        char text[96];
        cam.worst = cam.largest = 0;
        for (i = 0; i < 24; i++) {
            if (k == 1 || k == 4) yaw += 0.01;
            if (k == 2 || k == 4) step += 20;
            if (k == 3) fov -= 0.8;
            if (k == 4) fov += 0.6;
            draw_shot(&s, next_shot(look_from(70000 + step, 300 + step * 0.1, -41000 + step * 0.3, yaw, 0.1, fov, 320, 180)));
            if (!cam.sent || !jitter_fits(cam.now) || !has_jitter(cam.now)) wrong_jitter++;
            if (cam.message.flags & DSF_DLSS5_FRAME_RESET) resets++;
            if (k == 0 && i < 16) { seen[i][0] = cam.now->jitter[0]; seen[i][1] = cam.now->jitter[1]; }
            if (k == 0 && i == 16) check("after 16 pictures the jitter starts again", fabs(seen[0][0] - cam.now->jitter[0]) < 1e-4);
        }
        sprintf_s(text, sizeof text, "motion vectors: %s", k_what[k]);
        printf("        largest %.2f pixels, error %.5f\n", cam.largest, cam.worst);
        check(text, cam.worst < 0.01 && (k ? cam.largest > 1 : cam.largest < 0.01));
    }
    for (i = 0; i < 16; i++) {
        for (n = 0; n < i && fabs(seen[i][0] - seen[n][0]) + fabs(seen[i][1] - seen[n][1]) > 1e-3; n++) { }
        different += n == i;
        if (fabs(seen[i][0]) > 0.5 || fabs(seen[i][1]) > 0.5) wrong_jitter++;
    }
    check("the helper hears the jitter that is in the picture; 16 different ones", !wrong_jitter && different == 16);
    check("no history was dropped", !resets);
    check("the weapon has no motion", !cam.weapon_wrong);
    check("every bit of the picture came back", rt.exact == 121 && !rt.wrong);
    check("the context's state is untouched by the drawing of the motion vectors", rt.same_state);
    take_shot(&g_shots[0], look_from(70000, 300, -41000, 0.7, -0.2, 61, 320, 180));
    check("the seven matrices agree with the jitter, nothing else changed", has_jitter(&g_shots[0]) &&
          moved_by(g_shots[0].source, g_shots[0].view, g_shots[0].jitter[0], g_shots[0].jitter[1], 0.002));

    // The weapon without a stencil to read.
    cam.no_buffer = 1; cam.worst = 0;
    for (i = 0; i < 4; i++) draw_shot(&s, next_shot(look_from(70000 + step, 300 + step * 0.1, -41000 + step * 0.3, yaw + i * 0.01, 0.1, fov, 320, 180)));
    check("without the depth buffer the weapon moves with the world, and the log says so", cam.sent && cam.worst < 0.01 && log_has("the weapon's stencil cannot be read"));
    cam_close(&s);
    check("the summary has the frame time and the dropped history", log_has("frame time: on, ") && log_has("history dropped"));
    return g_failed;
}

// ---- the right frame, and when to forget the last one -------------------

static int reset_now(scene* s, eye e)
{
    draw_shot(s, next_shot(e));
    return cam.sent && (cam.message.flags & DSF_DLSS5_FRAME_RESET) != 0;
}

static int dlaa_frames(void)
{
    scene s;
    HANDLE h;
    shot *queue[3], *last, capture, dummy;
    game_family f;
    game_scene_renderer other = { { 0 } };
    eye e;
    UINT back;
    int i, bad, sent;
#define PATH(i) look_from(1000 + (i) * 15.0, 200, 500, 0.3 + 0.02 * sin((i) * 0.7), 0.05, 75, 320, 180)
    game_build();
    cam_ini(0, "debug_copy=1");
    load_plugin();
    cam_scene(&s, 320, 180);
    check("the helper gets ready", cam_ready(&s, PATH(0)));
    h = open_helper();
    CloseHandle(h);

    // The game thread is one, then two frames ahead.
    for (i = 0; i < 3; i++) queue[i] = next_shot(PATH(i));
    for (bad = 0, i = 0; i < 40; i++) {
        draw_shot(&s, queue[i % 3]);
        bad += !cam.sent || !jitter_fits(cam.now);
        queue[i % 3] = next_shot(PATH(i + 3));
    }
    printf("        error of the motion vectors %.5f, largest %.1f\n", cam.worst, cam.largest);
    check("the game thread two frames ahead: jitter and motion are those of the drawn frame", !bad && cam.worst < 0.01 && cam.largest > 3);

    // Every third frame is made but never drawn.
    cam.worst = 0;
    for (bad = 0, i = 0; i < 30; i++) {
        last = next_shot(PATH(50 + i));
        if (i % 3 == 2) continue;
        draw_shot(&s, last);
        bad += !cam.sent || !jitter_fits(cam.now);
    }
    check("frames that are never drawn: motion is that since the last drawn one", !bad && cam.worst < 0.01);

    // Two other views in between: one without state through the same call, one through another call.
    e = PATH(80);
    last = next_shot(e);
    e.state = NULL;
    take_shot(&dummy, e);
    check("a view without state gets no jitter", !memcmp(dummy.source, dummy.view, 0x6D0));
    e = PATH(80);
    fill_view(capture.source, &e);
    f.view = capture.source;
    ((make_scene_t)(void*)game_at(0x4951C0))(&other, NULL, &f, (void*)0x1234, 0);
    check("a scene capture gets no jitter", !memcmp(capture.source, other.views, 0x6D0) && has_jitter(last));
    cam.worst = 0;
    cam.also = other.views;
    draw_shot(&s, last);
    cam.also = NULL;
    check("and its use in the same frame changes nothing", cam.sent && jitter_fits(last) && cam.worst < 0.01 && rt_state() == RT_READY);

    // A frame whose camera is not known.
    back = cam.back;
    cam.no_view = 1;
    draw_shot(&s, next_shot(PATH(81)));
    cam.no_view = 0;
    check("a frame without a known camera is left alone", cam.back == back && !cam.sent);
    last = next_shot(PATH(82));
    draw_shot(&s, last);
    check("the one after it has no jitter and no history", cam.sent && !has_jitter(last) && cam.message.flags & DSF_DLSS5_FRAME_RESET);

    // What drops the history, and what does not.
    e = look_from(0, 0, 0, 0, 0, 82, 320, 180);
    reset_now(&s, e);
    check("the next picture keeps the history", !reset_now(&s, e));
    e = look_from(1200, 0, 0, 0.6, 0, 82, 320, 180);
    check("a fast movement keeps it", !reset_now(&s, e));
    e = look_from(1200, 0, 0, 0.6, 0, 70, 320, 180);
    check("so does aiming", !reset_now(&s, e));
    e = look_from(1200, 0, 0, 0.6, 0, 38, 320, 180);
    check("and the sniper rifle's zoom, in two steps", !reset_now(&s, e));
    e = look_from(1200, 0, 0, 0.6, 0, 16, 320, 180);
    check("the second one", !reset_now(&s, e));
    e = look_from(1200, 0, 0, 0.6, 0, 82, 320, 180);
    check("a zoom of 6 times in one frame drops it", reset_now(&s, e));
    e = look_from(1200, 0, 0, 1.8, 0, 82, 320, 180);
    check("a turn of 69 degrees drops it", reset_now(&s, e));
    e = look_from(2800, 0, 0, 1.8, 0, 82, 320, 180);
    check("a jump of 1600 units drops it", reset_now(&s, e));
    cam.cut = 1;
    check("the game's own flag drops it", reset_now(&s, e));
    cam.cut = 0;
    e.state = &g_otherPlayer;
    check("another view state drops it", reset_now(&s, e));
    e.state = &g_player;
    reset_now(&s, e);
    Sleep(400);
    check("a pause drops it", reset_now(&s, e));
    check("the log says why", log_has("history dropped: a camera cut") && log_has("history dropped: the camera moved") && log_has("history dropped: a pause"));

    // The key, with two views on their way.
    for (i = 0; i < 4; i++) draw_shot(&s, next_shot(e));
    queue[0] = next_shot(e); queue[1] = next_shot(e);
    rt_switch(0);
    sent = 0;
    for (i = 0; i < 2; i++) { bad = has_jitter(queue[i]); draw_shot(&s, queue[i]); sent += bad && cam.sent && jitter_fits(queue[i]); }
    check("switched off: the two pictures that have jitter already still get DLAA", sent == 2);
    for (bad = 0, i = 0; i < 6; i++) { last = next_shot(e); bad += has_jitter(last); draw_shot(&s, last); bad += cam.sent; }
    check("the ones after them have no jitter and are not sent", !bad);
    rt_switch(1);
    check("switched on: no history", reset_now(&s, e) && !has_jitter(cam.now));
    draw_shot(&s, next_shot(e));
    check("and then jitter again", cam.sent && has_jitter(cam.now) && !(cam.message.flags & DSF_DLSS5_FRAME_RESET));

    // The helper dies: jitter ends with it.
    {
        HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, rt_helper());
        TerminateProcess(p, 1);
        WaitForSingleObject(p, 2000);
        CloseHandle(p);
    }
    draw_shot(&s, next_shot(e));
    last = next_shot(e);
    check("without a helper there is no jitter", !cam.sent && !has_jitter(last));
    draw_shot(&s, last);
    check("the picture was right in every frame", !rt.wrong && rt.same_state);

    // A view that does not fill the screen.
    e.w = 200;
    last = next_shot(e);
    check("a smaller view is left alone", !memcmp(last->source, last->view, 0x6D0) && log_has("ScreenPercentage has to be 100"));
    rt_switch(1);
    rt_wait(&s, RT_READY, 15000);
    h = open_helper();
    if (h) CloseHandle(h);
    cam_close(&s);
    return g_failed;
}

// ---- the views for finding faults ---------------------------------------

static int dlaa_jitter(void)
{
    scene s;
    HANDLE h;
    shot* p = NULL;
    int i;
    game_build();
    cam_ini(1, "debug_jitter_x=40\ndebug_jitter_y=-25");
    load_plugin();
    cam_scene(&s, 640, 360);
    check("the helper gets ready", cam_ready(&s, look_from(500, 100, 0, 0.4, 0.1, 82, 640, 360)));
    h = open_helper();
    CloseHandle(h);
    for (i = 0; i < 5; i++) { p = next_shot(look_from(500, 100, 0, 0.4, 0.1, 82, 640, 360)); draw_shot(&s, p); }
    check("the fixed jitter moves the picture by 40, -25 pixels", moved_by(p->source, p->view, 40, -25, 0.002));
    check("and the helper only copies", cam.sent && cam.message.flags & DSF_DLSS5_FRAME_BYPASS && !rt.wrong && log_has("copies only, no DLSS"));
    rt_switch(0);
    for (i = 0; i < 5; i++) { p = next_shot(p->e); draw_shot(&s, p); }
    check("the key takes it away", !has_jitter(p));
    cam_close(&s);
    return g_failed;
}

static int dlaa_view(void)
{
    scene s;
    HANDLE h;
    D3D11_MAPPED_SUBRESOURCE m;
    eye e = look_from(0, 0, 0, 0.4, 0, 82, 320, 180), n = look_from(0, 0, 0, 0.41, 0, 82, 320, 180);
    float red = 0, green = 0, weapon = 0;
    double rel[3], x, y;
    int i;
    game_build();
    cam_ini(1, "debug_motion=1");
    load_plugin();
    cam_scene(&s, 320, 180);
    check("the helper gets ready", cam_ready(&s, e));
    h = open_helper();
    CloseHandle(h);
    for (i = 0; i < 3; i++) draw_shot(&s, next_shot(e));
    draw_shot(&s, next_shot(n));
    ID3D11DeviceContext_CopyResource(s.ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)s.hdrCopy);
    if (SUCCEEDED(ID3D11DeviceContext_Map(s.ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) {
        const unsigned short* at = (const unsigned short*)((char*)m.pData + 90 * m.RowPitch) + 160 * 4;
        red = from_half(at[0]); green = from_half(at[1]);
        weapon = from_half(((const unsigned short*)((char*)m.pData + 170 * m.RowPitch))[310 * 4]);
        ID3D11DeviceContext_Unmap(s.ctx, (ID3D11Resource*)rt.read, 0);
    }
    seen_at(&n, 160.5, 90.5, rel);
    on_screen(rel, times(turn_of(&e), projection_of(&e)), 320, 180, &x, &y);
    check("the motion is on the screen: a turn to the right is more red, the weapon grey", fabs(red - 0.18 * (1 + (x - 160.5) / 32)) < 0.001 &&
          red > 0.185 && fabs(green - 0.18 * (1 + (y - 90.5) / 32)) < 0.001 && fabs(weapon - 0.18) < 0.001);
    check("there is no jitter in it", !has_jitter(cam.now) && rt.same_state);
    cam_close(&s);
    return g_failed;
}

// ---- no DLSS ------------------------------------------------------------

static int dlaa_missing(void)
{
    cam_ini(0, "");
    gives_up("NVIDIA's nvngx_dlss.dll is missing: run install-dlss.cmd in the dlaa folder");
    check("and nothing was started", !log_has("helper: started"));
    return g_failed;
}

static int dlaa_refused(void)
{
    cam_ini(0, "");
    gives_up("DLSS does not start: it needs an RTX card");
    check("a file that is not NVIDIA's: one try", log_count("helper: started") == 1 && log_has("helper: status 2"));
    return g_failed;
}

static int dlaa_bytes(void)
{
    game_build();
    *game_at(0x4A54F3) = 0xCB;
    cam_ini(0, "");
    load_plugin();
    check("a call that is not the known one: no camera, no round trip", log_has("is not the known one") && !log_has("roundtrip: on") &&
          *game_slot_at(0x1AC) == game_at(0x652620) && *game_slot_at(0x134) == game_at(0x650CA0));
    return g_failed;
}

// ---- DLAA itself, on the card -------------------------------------------

// The right way, no anti-aliasing at all, parts left out, and faults: the numbers have to show them.
enum { RIGHT, NONE, NO_MOTION, NO_JITTER, JITTER_REVERSED, JITTER_LATE, MOTION_REVERSED, JITTER_FLIPPED, WAYS,
       PRESET_L = WAYS, PRESET_M, CAMERA_ONLY, PLAIN_EXPOSURE,
       QUALITY, STRETCHED, BALANCED, PERFORMANCE, ALL_WAYS };   // the last ones only when asked for: real 1 12 hardware (Quality), real quality hardware
static const char* const k_ways[ALL_WAYS] = { "DLAA", "no anti-aliasing", "without motion vectors", "without jitter",
    "fault: jitter reversed", "fault: jitter of the frame before", "fault: motion reversed", "fault: jitter upside down",
    "DLAA, preset L", "DLAA, preset M", "characters with the camera's motion", "DLSS's own exposure",
    "Quality", "drawn as for Quality, only stretched", "Balanced", "Performance" };
static const char* const k_paths[] = { "", "still", "turning", "sideways", "slow turn", "someone walks by", "the same, moving" };
static void walker_open(scene* s);                // character_scenarios.h
static void walker_draw(scene* s);
static void walker_close(void);
enum { REAL_W = 960, REAL_H = 540, REAL_FRAMES = 64, REAL_SAMPLES = 64 };

static float *g_linear, *g_realDepth;
static int g_way, g_path;
static double g_late[2];
static void draw_real(scene* s)
{
    ID3D11DeviceContext* c = s->ctx;
    UINT i, k, w = cam.now->w, h = cam.now->h;
    double x = cam.now->jitter[0], y = cam.now->jitter[1];
    if (g_way == JITTER_REVERSED) { x = -x; y = -y; }
    if (g_way == JITTER_FLIPPED) y = -y;
    if (g_way == JITTER_LATE) { x = g_late[0]; y = g_late[1]; }
    g_late[0] = cam.now->jitter[0]; g_late[1] = cam.now->jitter[1];
    synthetic_render(w, h, cam.now->made, (float)x, (float)y, g_linear, g_realDepth);
    // A smaller picture goes to the corner; outside it is something bright.
    for (i = 0; i < s->w * s->h * 4; i++) rt.pixels[i] = to_half(50);
    for (i = 0; i < h; i++) for (k = 0; k < w * 4; k++) rt.pixels[i * s->w * 4 + k] = to_half(g_linear[i * w * 4 + k]);
    for (i = h; i-- > 0; ) memmove(g_realDepth + i * s->w, g_realDepth + i * w, w * 4);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)s->hdrCopy, 0, NULL, rt.pixels, s->w * 8, 0);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)rt.depth, 0, NULL, g_realDepth, s->w * 4, 0);
    bind_view(cam.now->view);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &s->hdr, s->dsv);
    if (g_path >= 5) walker_draw(s);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&rt.other + 8);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);
}

static eye synthetic_eye(int at)
{
    float v[15];
    eye e = { { 0 } };
    int i;
    synthetic_view(at, v);
    for (i = 0; i < 3; i++) { e.at[i] = v[i]; e.right[i] = v[3 + i]; e.up[i] = v[6 + i]; e.forward[i] = v[9 + i]; }
    e.p11 = 1 / v[12]; e.p00 = e.p11 * REAL_H / REAL_W;
    e.p22 = v[14] / (v[14] - v[13]); e.p32 = -e.p22 * v[13];
    e.w = REAL_W; e.h = REAL_H; e.state = &g_player;
    return e;
}

static void write_picture(const char* name, const float* p)
{
    BITMAPFILEHEADER f = { 0x4D42, 54 + REAL_W * REAL_H * 3, 0, 0, 54 };
    BITMAPINFOHEADER b = { 40, REAL_W, -REAL_H, 1, 24 };
    char path[MAX_PATH];
    unsigned char* o = (unsigned char*)malloc(REAL_W * REAL_H * 3);
    FILE* file;
    int i;
    for (i = 0; i < REAL_W * REAL_H * 3; i++) o[i] = (unsigned char)(p[i / 3 * 3 + 2 - i % 3] * 255 + 0.5);
    sprintf_s(path, MAX_PATH, "%s\\%s.bmp", g_folder, name);
    if (!fopen_s(&file, path, "wb")) { fwrite(&f, 14, 1, file); fwrite(&b, 40, 1, file); fwrite(o, 3, REAL_W * REAL_H, file); fclose(file); }
    free(o);
}

// One camera, one way. Returns the error in thousandths of a step of 255, or 0 for a failure.
static int dlaa_real(int path, int way)
{
    static const char* const k_ini[ALL_WAYS] = { "", "", "no_motion=1", "no_jitter=1", "", "", "", "", "preset=L", "preset=M", "characters=0", "exposure=1",
        "mode=Quality", "small_scene=1", "mode=Balanced", "mode=Performance" };
    enum { W = REAL_W, H = REAL_H, N = REAL_W * REAL_H };
    scene s;
    char name[64], value[16] = "1", line[32];
    D3D11_MAPPED_SUBRESOURCE m;
    double error = 0, end, xx = 0, xy = 0, yy = 0, dx = 0, dy = 0, fine = 0, fine_ref = 0;
    float *reference = (float*)calloc(N * 4, 4), *one = (float*)malloc(N * 16), *z = (float*)malloc(N * 4), *got = (float*)malloc(N * 12);
    int k, x, y, c, i, missing = 0, is_small = way >= QUALITY;
    if (path < 1 || path > 6 || way < 0 || way >= ALL_WAYS || (!g_hardware && way != NONE && way != STRETCHED)) { printf("DLSS only with \"hardware\"\n"); return 0; }
    synthetic_path(path);
    g_way = way;
    g_path = path;
    for (k = 0; k < REAL_SAMPLES; k++) {
        float jx, jy;
        synthetic_jitter(k, &jx, &jy);
        synthetic_render(W, H, REAL_FRAMES - 1, jx, jy, one, z);
        for (i = 0; i < N * 4; i++) reference[i] += one[i] / REAL_SAMPLES;
    }
    if (way == NONE) {
        synthetic_render(W, H, REAL_FRAMES - 1, 0, 0, one, z);
        for (i = 0; i < N * 3; i++) got[i] = synthetic_tone(one[i / 3 * 4 + i % 3]);
    } else {
        g_linear = (float*)malloc(N * 16);
        g_realDepth = (float*)malloc(N * 4);
        game_build();
        GetEnvironmentVariableA("EXPOSURE", value, sizeof value);   // another one for "DLSS's own exposure"
        sprintf_s(line, sizeof line, "exposure=%s", value);
        cam_ini(0, way == PLAIN_EXPOSURE ? line : k_ini[way]);
        if (GetEnvironmentVariableA("SHARPNESS", value, sizeof value)) {
            char ini[MAX_PATH];
            sprintf_s(ini, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
            WritePrivateProfileStringA("dlaa", "sharpness", value, ini);
        }
        load_plugin();
        cam_scene(&s, W, H);
        rt.camera = draw_real;
        if (path >= 5) walker_open(&s);
        end = now() + 30;
        while (way != STRETCHED && now() < end && rt_state() != RT_READY && !log_has("roundtrip: off")) { shot* p = next_shot(synthetic_eye(0)); p->made = 0; cam.now = p; frame(&s, 1, NULL); }
        // The first small view comes some frames later.
        while (is_small && now() < end && next_shot(synthetic_eye(0))->w == W) { shot* p = next_shot(synthetic_eye(0)); p->made = 0; cam.now = p; frame(&s, 1, NULL); }
        if (is_small && next_shot(synthetic_eye(0))->w == W) { printf("  FAIL  the scene is not drawn small, see the log\n"); return 0; }
        if (way != STRETCHED && (rt_state() != RT_READY || log_has("copies only"))) { printf("  FAIL  DLSS does not start, see the log\n"); return 0; }
        if (way != STRETCHED) CloseHandle(open_helper());
        cam.back = cam_last(&cam.message);
        for (k = 0; k < REAL_FRAMES; k++) {
            shot* p = next_shot(synthetic_eye(way == MOTION_REVERSED ? REAL_FRAMES - 1 - k : k));
            UINT n = cam.back;
            p->made = k;
            cam.now = p;
            frame(&s, 1, NULL);
            cam.back = cam_last(&cam.message);
            if (way == STRETCHED) { missing += p->w == W; continue; }
            missing += (p->w != W) != is_small || cam.back == n || cam.message.flags & DSF_DLSS5_FRAME_BYPASS || (k && cam.message.flags & DSF_DLSS5_FRAME_RESET) ||
                       !jitter_fits(p) || (k && has_jitter(p) != (way != NO_JITTER));
        }
        if (missing) { printf("  FAIL  %d frames did not come back as they should\n", missing); return 0; }
        ID3D11DeviceContext_CopyResource(s.ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)s.hdrCopy);
        if (FAILED(ID3D11DeviceContext_Map(s.ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) return 0;
        for (i = 0; i < N * 3; i++) got[i] = synthetic_tone(from_half(((const unsigned short*)((char*)m.pData + i / 3 / W * m.RowPitch))[i / 3 % W * 4 + i % 3]));
        ID3D11DeviceContext_Unmap(s.ctx, (ID3D11Resource*)rt.read, 0);
        rt_switch(2);
        for (k = 0; k < 8; k++) { cam.now = next_shot(synthetic_eye(0)); cam.now->made = 0; frame(&s, 1, NULL); }   // until its textures are let go
        if (path >= 5) walker_close();
        cam_close(&s);
        if (g_failed) return 0;
    }
    for (i = 0; i < N * 3; i++) { one[i] = synthetic_tone(reference[i / 3 * 4 + i % 3]); error += fabs(got[i] - one[i]) * 255.0 / (N * 3); }
    // How far the picture lies beside the reference (least squares), and how much fine detail it has.
#define AT(p, x, y) (p)[((y) * W + (x)) * 3 + c]
    for (c = 0; c < 3; c++) for (y = 1; y < H - 1; y++) for (x = 1; x < W - 1; x++) {
        double gx = (AT(one, x + 1, y) - AT(one, x - 1, y)) / 2, gy = (AT(one, x, y + 1) - AT(one, x, y - 1)) / 2, d = AT(one, x, y) - AT(got, x, y);
        double hx = (AT(got, x + 1, y) - AT(got, x - 1, y)) / 2, hy = (AT(got, x, y + 1) - AT(got, x, y - 1)) / 2;
        xx += gx * gx; xy += gx * gy; yy += gy * gy; dx += gx * d; dy += gy * d;
        fine += hx * hx + hy * hy; fine_ref += gx * gx + gy * gy;
    }
    end = xx * yy - xy * xy;
    printf("        %-9s %-34s error %6.3f   beside by %+.3f, %+.3f pixels   detail %3.0f%%\n", k_paths[path], k_ways[way], error,
           (dx * yy - dy * xy) / end, (dy * xx - dx * xy) / end, 100 * fine / fine_ref);
    if (path >= 5) {         // on the walker, and where the walker has just been
        double on = 0, near_it = 0;
        int n_on = 0, n_near = 0;
        float* empty = (float*)malloc(N * 4);
        synthetic_render(W, H, REAL_FRAMES - 1, 0, 0, reference, z);
        synthetic_path(path == 5 ? 1 : 3);
        synthetic_render(W, H, REAL_FRAMES - 1, 0, 0, reference, empty);
        for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
            double d = 0;
            int beside = 0;
            for (c = 0; c < 3; c++) d += fabs(AT(got, x, y) - AT(one, x, y)) * 255 / 3;
            for (k = 1; k <= 24 && x + k < W; k++) beside |= z[y * W + x + k] < empty[y * W + x + k];
            if (z[y * W + x] < empty[y * W + x]) { on += d; n_on++; }
            else if (beside) { near_it += d; n_near++; }
        }
        printf("        %48s on the walker %6.3f (%d pixels), behind %6.3f\n", "", on / n_on, n_on, near_it / n_near);
        error = on / n_on;
    }
    sprintf_s(name, sizeof name, "real-%d-%d", path, way);
    write_picture(name, got);
    sprintf_s(name, sizeof name, "real-%d-reference", path);
    write_picture(name, one);
    return max(1, (int)(error * 1000 + 0.5));
}

// One of them in a process of its own. 0 for a failure.
static DWORD real_process(int path, int way)
{
    char exe[MAX_PATH], command[2 * MAX_PATH];
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    DWORD error = 0;
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    sprintf_s(command, sizeof command, "\"%s\" real %d %d hardware", exe, path, way);
    fflush(stdout);
    if (!CreateProcessA(exe, command, NULL, NULL, TRUE, 0, NULL, g_folder, &si, &pi)) return 0;
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 0);
    GetExitCodeProcess(pi.hProcess, &error);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return error < 100000 ? error : 0;
}

// Quality against DLAA and against the same small picture without DLSS.
static int dlaa_real_quality(void)
{
    static const int k_order[] = { RIGHT, QUALITY, BALANCED, PERFORMANCE, STRETCHED, NONE };
    int path, k;
    for (path = 1; path <= 6; path++) {
        DWORD error[ALL_WAYS] = { 0 };
        for (k = 0; k < 6; k++) error[k_order[k]] = real_process(path, k_order[k]);
        check("all ways ran", error[RIGHT] && error[QUALITY] && error[BALANCED] && error[PERFORMANCE] && error[STRETCHED] && error[NONE]);
        check("Quality is closer to the reference than the stretched picture", error[QUALITY] && error[QUALITY] < error[STRETCHED]);
    }
    return g_failed;
}

// Each in a process of its own, one after the other: there is one card.
static int dlaa_real_all(int first, int last)
{
    int path, way;
    for (path = first; path <= last; path++) {
        DWORD error[ALL_WAYS] = { 0 };
        int ran = 1, best = 1;
        for (way = 0; way < ALL_WAYS; way++) {
            if (path < 5 ? way >= WAYS : way != RIGHT && way != NONE && way != CAMERA_ONLY) continue;
            error[way] = real_process(path, way);
            ran &= error[way] > 0;
            // A still camera has no motion to get wrong. A fast one sees the points between the pixels
            // without any jitter, so there jitter is not better.
            if (way && !(path == 1 && (way == NO_MOTION || way == MOTION_REVERSED)) && !((path == 2 || path == 3) && way == NO_JITTER)) best &= error[RIGHT] < error[way];
        }
        check(k_paths[path], ran);
        check("the right way is closest to the reference", ran && best);
        if (!ran) break;
    }
    return g_failed;
}
