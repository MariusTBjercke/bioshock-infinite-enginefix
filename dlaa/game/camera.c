// Two places in the exe:
//
// 1. Game thread: the call in BeginRenderingViewFamily that makes the scene renderer. The renderer
//    gets its own copy of the view, and the copy is what the drawing thread uses later. After the
//    call and before the renderer is handed over nobody else knows the copy, so this is where the
//    jitter goes in. The game's own view keeps its matrices: HUD, aiming and streaming see nothing.
//    Only this one call is redirected. Scene captures and shadows make their views elsewhere.
//    Here the copy can also get a smaller rectangle (docs/dlaa-upscaling.md): then the scene is drawn in
//    the upper left corner of the game's textures. The insert point puts the whole rectangle back.
//
// 2. Drawing thread: the slot of the game's renderer table that hands a view's matrix to the shaders.
//
// The game thread may be a frame ahead of the drawing thread. So nothing is counted: a view made in 1
// is written down with its address and its matrix with jitter, and a frame belongs to it when 2 is
// called with that address and those same 64 bytes. A frame without such a call gets no DLAA. Two
// views with the same address and the same matrix are the same camera, so there it does not matter
// which one is taken.

#include "camera.h"
#include "game_build.h"
#include "roundtrip.h"
#include "texture_bias.h"
#include <float.h>
#include <math.h>
#include <string.h>

#pragma warning(disable: 4054)   // function pointers as void*

// FViewInfo, which begins with the fields of FSceneView
#define VIEW_STATE 0x08
#define VIEW_PLACE 0x34           // x, y, width, height, four floats; see VIEW_SIZE
#define VIEW_SIZE 0x3C            // two floats
#define VIEW_RECT 0x54            // x, y in the target, width, height, four ints
#define VIEW_PROJECTION 0xB0
#define VIEW_TURN 0x170           // view matrix without translation
#define VIEW_VP 0x1B0             // translated view-projection
#define VIEW_SHIFT 0x230
#define VIEW_ORIGIN 0x380
#define VIEW_SCREEN 0x4F0         // place on the screen to place in the texture, x, y scale, y, x middle
#define VIEW_FLAGS 0x10A0         // 2: the game itself does not trust the last camera
#define RENDERER_VIEWS 0x50
#define RENDERER_VIEW_COUNT 0x54
#define RENDERER_SIZE 0xB0        // of all views together, two ints

typedef struct { float size[2]; int rect[2]; float screen[4]; int all[2]; } view_size;

typedef struct {
    const char* view;             // only compared, never followed, but for a small one that is in use
    char* renderer;               // the same
    UINT corner[2];               // 0: the whole screen
    view_size full;               // what a small one had before
    float bound[16];              // vp as the game will hand it to the shaders
    camera c;
} made_view;

#define KEPT 8                    // the game is at most one or two frames ahead
static SRWLOCK g_lock = SRWLOCK_INIT;
static made_view g_made[KEPT];
static UINT g_next, g_phase;
static volatile LONG g_jitter, g_width, g_height, g_scene;   // g_scene: width << 16 | height

// Only the drawing thread:
static made_view g_now;
static int g_have, g_cut, g_small;

// ---- game thread --------------------------------------------------------

static float halton(UINT i, UINT base)
{
    float f = 1, r = 0;
    for (; i; i /= base) { f /= (float)base; r += f * (float)(i % base); }
    return r;
}

// "times": how many times fewer pixels the picture has than the screen. NVIDIA: 8 places for each pixel of the screen.
static void choose_jitter(float* j, double times)
{
    j[0] = j[1] = 0;
    if (!g_jitter) return;
    if (g_cfg.fixed_jitter[0] != 0 || g_cfg.fixed_jitter[1] != 0) memcpy(j, g_cfg.fixed_jitter, sizeof g_cfg.fixed_jitter);
    else if (g_cfg.jitter) {
        g_phase = g_phase % (times > 1 ? (UINT)(8 * times + 0.5) : 16) + 1;
        j[0] = halton(g_phase, 2) - 0.5f;
        j[1] = halton(g_phase, 3) - 0.5f;
    }
}

// Row vectors: moving the picture is adding jx, jy times w to x, y after the projection. In the
// inverse matrices the same is taken off before.
static void after_projection(float* m, float jx, float jy)
{
    int r;
    for (r = 0; r < 16; r += 4) { m[r] += jx * m[r + 3]; m[r + 1] += jy * m[r + 3]; }
}
static void before_inverse(float* m, int row, float jx, float jy)
{
    int c;
    for (c = 0; c < 4; c++) m[row * 4 + c] -= jx * m[c] + jy * m[4 + c];
}

static void move_view(char* v, const float* jitter, const float* size)
{
    float jx = 2 * jitter[0] / size[0], jy = -2 * jitter[1] / size[1];
    after_projection((float*)(v + VIEW_PROJECTION), jx, jy);
    after_projection((float*)(v + VIEW_VP), jx, jy);
    after_projection((float*)(v + 0x240), jx, jy);     // view-projection
    before_inverse((float*)(v + 0x1F0), 3, jx, jy);    // inverse of VIEW_VP
    before_inverse((float*)(v + 0x280), 3, jx, jy);    // inverse projection
    before_inverse((float*)(v + 0x300), 3, jx, jy);    // inverse view-projection
    before_inverse((float*)(v + 0x340), 2, jx, jy);    // screen to world, takes (x w, y w, w, 1)
}

static void take_size(char* renderer, char* v, view_size* o)
{
    memcpy(o->size, v + VIEW_SIZE, sizeof o->size);
    memcpy(o->rect, v + VIEW_RECT + 8, sizeof o->rect);
    memcpy(o->screen, v + VIEW_SCREEN, sizeof o->screen);
    memcpy(o->all, renderer + RENDERER_SIZE, sizeof o->all);
}
static void put_size(char* renderer, char* v, const view_size* s)
{
    memcpy(v + VIEW_SIZE, s->size, sizeof s->size);
    memcpy(v + VIEW_RECT + 8, s->rect, sizeof s->rect);
    memcpy(v + VIEW_SCREEN, s->screen, sizeof s->screen);
    memcpy(renderer + RENDERER_SIZE, s->all, sizeof s->all);
}

static view_size smaller(const view_size* full, UINT width, UINT height)
{
    view_size s;
    float x = (float)width / full->rect[0], y = (float)height / full->rect[1];
    s.size[0] = (float)width; s.size[1] = (float)height;
    s.rect[0] = s.all[0] = (int)width; s.rect[1] = s.all[1] = (int)height;
    s.screen[0] = full->screen[0] * x; s.screen[1] = full->screen[1] * y;
    s.screen[2] = full->screen[2] * y; s.screen[3] = full->screen[3] * x;
    return s;
}

// The rectangle of a view that fills the screen, written small. All of it has to be as it is known.
static int make_small(char* renderer, char* v, made_view* m, UINT width, UINT height)
{
    static const float whole[4] = { 0.5f, -0.5f, 0.5f, 0.5f };
    view_size s;
    int i;
    take_size(renderer, v, &m->full);
    if (m->full.rect[0] != g_width || m->full.rect[1] != g_height || m->full.all[0] != g_width || m->full.all[1] != g_height) return 0;
    for (i = 0; i < 4; i++) if (fabs(m->full.screen[i] - whole[i]) > 1e-4) return 0;   // the textures are larger than the screen
    s = smaller(&m->full, width, height);
    put_size(renderer, v, &s);
    m->corner[0] = width; m->corner[1] = height;
    return 1;
}

static void view_made(char* renderer)
{
    char* v = *(char**)(renderer + RENDERER_VIEWS);
    const float *p, *size;
    const int* corner;
    made_view m;
    LONG scene = g_scene;
    int i;
    if (!v || !*(void**)(v + VIEW_STATE)) return;      // the 1x1 dummy view has no state
    if (*(int*)(renderer + RENDERER_VIEW_COUNT) != 1) { roundtrip_note("the game draws more than one view"); return; }
    p = (const float*)(v + VIEW_PROJECTION);
    size = (const float*)(v + VIEW_SIZE);
    corner = (const int*)(v + VIEW_RECT);
    if (p[11] != 1 || p[15] != 0 || p[8] != 0 || p[9] != 0 || !(p[0] > 0) || !(p[5] > 0)) {
        roundtrip_note("the camera's projection is not the usual one");
        return;
    }
    if (corner[0] || corner[1] || size[0] != (float)g_width || size[1] != (float)g_height) {
        if (g_width) roundtrip_note("the view does not fill the screen (ScreenPercentage has to be 100)");
        return;
    }
    memset(&m, 0, sizeof m);
    m.view = v;
    m.renderer = renderer;
    memcpy(m.c.vp, v + VIEW_VP, sizeof m.c.vp);
    memcpy(m.c.shift, v + VIEW_SHIFT, sizeof m.c.shift);
    memcpy(m.c.origin, v + VIEW_ORIGIN, sizeof m.c.origin);
    for (i = 0; i < 9; i++) m.c.turn[i] = ((const float*)(v + VIEW_TURN))[i / 3 * 4 + i % 3];
    m.c.p00 = p[0]; m.c.p11 = p[5];
    m.c.state = *(void**)(v + VIEW_STATE);
    if (scene && !make_small(renderer, v, &m, (UINT)scene >> 16, scene & 0xFFFF)) {
        g_scene = 0;
        roundtrip_small_off("the view or the size of the scene's textures is not as expected");
    }
    m.c.width = size[0]; m.c.height = size[1];
    choose_jitter(m.c.jitter, (double)g_width * g_height / ((double)size[0] * size[1]));
    if (m.c.jitter[0] != 0 || m.c.jitter[1] != 0) move_view(v, m.c.jitter, size);
    memcpy(m.bound, v + VIEW_VP, sizeof m.bound);
    AcquireSRWLockExclusive(&g_lock);
    g_made[g_next++ % KEPT] = m;
    ReleaseSRWLockExclusive(&g_lock);
}

typedef char* (__fastcall *make_renderer_t)(void* memory, void*, void* family, void* canvas, void* x);
static make_renderer_t o_make_renderer;
static char* __fastcall make_renderer(void* memory, void* edx, void* family, void* canvas, void* x)
{
    char* r = o_make_renderer(memory, edx, family, canvas, x);
    if (r && roundtrip_wanted()) {
        __try { view_made(r); }
        __except (EXCEPTION_EXECUTE_HANDLER) { roundtrip_note("an exception while reading the camera"); }
    }
    return r;
}

// ---- drawing thread -----------------------------------------------------

// While the small picture is drawn, textures get the sharpness of the large one.
static void small_begins(void)
{
    g_small = 1;
    if (!g_cfg.small_scene) texture_bias_set((float)(log((double)g_now.corner[0] / g_now.full.rect[0]) / log(2.0)) + g_cfg.texture_bias);
}

// The game uses the memory of old views again, and views it makes while this is switched off are not in
// the list. So an entry only counts when the size in the view is the one that was written.
static int is_this_view(const made_view* m, const char* view)
{
    const int* rect = (const int*)(view + VIEW_RECT + 8);
    return m->view == view && (!m->corner[0] || (rect[0] == (int)m->corner[0] && rect[1] == (int)m->corner[1]));
}

static void matrix_bound(const char* view, const float* vp)
{
    const made_view* same = NULL;
    int i;
    if (g_have && view == g_now.view && !memcmp(vp, g_now.bound, sizeof g_now.bound)) return;
    AcquireSRWLockShared(&g_lock);
    for (i = 1; i <= KEPT; i++) {   // newest first
        const made_view* m = &g_made[(g_next - (UINT)i) % KEPT];
        if (!is_this_view(m, view)) continue;
        if (!same) same = m;
        if (memcmp(vp, m->bound, sizeof m->bound)) continue;
        g_now = *m;
        g_have++;                   // more than one is not a frame we understand
        g_cut = *(const int*)(view + VIEW_FLAGS) & 2;
        if (g_now.corner[0]) small_begins();
        break;
    }
    // Another matrix, but the view was made small: this frame has no known camera and still has to be made whole.
    if (i > KEPT && !g_have && same && same->corner[0]) { g_now = *same; small_begins(); }
    ReleaseSRWLockShared(&g_lock);
}

typedef void (__fastcall *set_view_t)(void* renderer, void*, const char* view, const float* vp, const float* origin);
static set_view_t o_set_view;
static void __fastcall set_view(void* r, void* edx, const char* view, const float* vp, const float* origin)
{
    if (view && vp && roundtrip_wanted()) {
        __try { matrix_bound(view, vp); }
        __except (EXCEPTION_EXECUTE_HANDLER) { roundtrip_note("an exception while finding the camera"); }
    }
    o_set_view(r, edx, view, vp, origin);
}

void camera_jitter(int on) { g_jitter = on; }
void camera_scene(UINT width, UINT height) { g_scene = (LONG)(width << 16 | height); }

int camera_small(UINT* width, UINT* height, float jitter[2])
{
    if (!g_small) return 0;
    *width = g_now.corner[0]; *height = g_now.corner[1];
    memcpy(jitter, g_now.c.jitter, sizeof g_now.c.jitter);
    return 1;
}

int camera_restore(void)
{
    char* v = (char*)g_now.view;
    view_size now, want;
    if (!g_small) return 1;
    g_small = 0;
    texture_bias_set(0);
    // The game deletes a renderer when its frame is drawn. During that frame it is still there.
    __try {
        want = smaller(&g_now.full, g_now.corner[0], g_now.corner[1]);
        take_size(g_now.renderer, v, &now);
        if (*(char**)(g_now.renderer + RENDERER_VIEWS) != v || memcmp(&now, &want, sizeof now)) return 0;
        put_size(g_now.renderer, v, &g_now.full);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return 1;
}

int camera_seen(void) { return g_have != 0; }

const float* camera_bound(void) { return g_now.bound; }
const float* camera_shift(void) { return g_now.c.shift; }
int camera_is_bound(const float* vp) { return g_have == 1 && !memcmp(vp, g_now.bound, sizeof g_now.bound); }

int camera_current(camera* out, int* cut)
{
    if (g_have != 1) return 0;
    *out = g_now.c;
    *cut = g_cut;
    return 1;
}

void camera_frame_end(UINT width, UINT height)
{
    g_have = g_small = 0;
    texture_bias_set(0);
    g_width = (LONG)width;
    g_height = (LONG)height;
}

// ---- arithmetic, in double ----------------------------------------------

static int invert(const double* m, double* out)
{
    double a[4][8];
    int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { a[i][j] = m[i * 4 + j]; a[i][j + 4] = i == j; }
    for (i = 0; i < 4; i++) {
        int best = i;
        for (k = i + 1; k < 4; k++) if (fabs(a[k][i]) > fabs(a[best][i])) best = k;
        if (!(fabs(a[best][i]) > 1e-30)) return 0;
        for (j = 0; j < 8; j++) { double t = a[i][j]; a[i][j] = a[best][j]; a[best][j] = t; }
        for (j = 7; j >= i; j--) a[i][j] /= a[i][i];
        for (k = 0; k < 4; k++) if (k != i) for (j = 7; j >= i; j--) a[k][j] -= a[k][i] * a[i][j];
    }
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) out[i * 4 + j] = a[i][j + 4];
    return 1;
}

int camera_reproject(const camera* now, const camera* before, float out[16])
{
    double a[16], b[16], inverse[16];
    int r, c, k;
    for (k = 0; k < 16; k++) { a[k] = now->vp[k]; b[k] = before->vp[k]; }
    if (!invert(a, inverse)) return 0;
    // translation(before.shift - now.shift) * before.vp only changes the last row
    for (c = 0; c < 4; c++) for (k = 0; k < 3; k++) b[12 + c] += ((double)before->shift[k] - now->shift[k]) * b[k * 4 + c];
    for (r = 0; r < 4; r++) for (c = 0; c < 4; c++) {
        double sum = 0;
        for (k = 0; k < 4; k++) sum += inverse[r * 4 + k] * b[k * 4 + c];
        out[r * 4 + c] = (float)sum;
        if (!_finite(out[r * 4 + c])) return 0;
    }
    return 1;
}

int camera_jumped(const camera* now, const camera* before, const char** why)
{
    static const double degree = 3.14159265358979 / 180;
    double distance2 = 0, turn = 0, zoom;
    int i;
    for (i = 0; i < 3; i++) distance2 += ((double)now->origin[i] - before->origin[i]) * ((double)now->origin[i] - before->origin[i]);
    for (i = 0; i < 9; i++) turn += (double)now->turn[i] * before->turn[i];   // 1 + 2 cos(angle)
    // The motion vectors have the zoom in them, so only a jump counts. The sniper rifle goes from 82 to 16 degrees in
    // three or four frames, by up to 2.5 times in one.
    zoom = now->p00 > before->p00 ? now->p00 / before->p00 : before->p00 / now->p00;
    *why = now->state != before->state ? "another view" :
           !(distance2 < 1500.0 * 1500.0) ? "the camera moved more than 1500 units" :
           !((turn - 1) / 2 > cos(60 * degree)) ? "the camera turned more than 60 degrees" :
           !(zoom < 3) ? "the picture was zoomed more than 3 times" : NULL;
    return *why != NULL;
}

// ---- install ------------------------------------------------------------

// 4A54F2: mov ecx,edx  push eax  push edi  call 4951C0
static const game_call k_call = { "make scene renderer", 0x4A54F2, 4, 0x4951C0,
    { 0x8B, 0xCA, 0x50, 0x57 }, { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4 }, (void*)make_renderer, (void**)&o_make_renderer };
static const game_slot k_slot[] = {
    { "set view parameters", 0xF6B7DC + 0x1AC, 0x652620, 8, { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x81, 0xEC }, (void*)set_view, (void**)&o_set_view },
};

// Until roundtrip_enable both only pass on, so one without the other does nothing.
int camera_install(void) { return game_call_known(&k_call) && game_slots_patch(k_slot, 1) && game_call_patch(&k_call); }
