// Where this plugin gets into the drawing.
//
// Nothing in dxgi.dll or d3d11.dll is hooked. The hooks are slots in the function table of the
// game's own Direct3D 11 renderer, in the exe's data (docs/dlaa-present-device.md): the end of a
// frame, resizing, and making shaders and input layouts. During a trace there is one more hook,
// see below. With [roundtrip] enabled=1 insert_point.c hooks three more slots of the same table, and with
// DLAA camera.c another one and a call in the exe.
//
// Why not Present or the device, where everybody hooks? The first version put its function in the
// Present slot of the swap chain's table. Steam's overlay hooks two things when a swap chain is
// made: the real Present and whatever the slot points at. Both of its hooks go on to the same
// "original". With our function in the slot that is a circle: Steam, ours, the real Present
// (Steam again), ours... until the stack is full; the game stopped 15 s after its start. Chaining
// politely does not help, the circle is made by the program that comes later. Steam does the same
// to the device's table. So: a function of ours is never where a graphics overlay looks for
// Direct3D or DXGI functions. No overlay knows the game's own table.
//
// All shaders are seen: the slots are changed when the plugin is loaded, before the game has made
// its device. Device and context are read from the renderer object at the end of a frame.
//
// The context (trace_context.c) is hooked only while a trace runs, by giving this one object a
// table of ours, and never while Present runs: the hooks go before the game's end-of-frame
// function is called, and come back after it has returned. Overlays draw and look around inside
// Present; they find Direct3D's own table. Why a table: Windows changes slots in the context's
// table while it draws, so a hook in a slot is lost, and jumps in the functions would also catch
// deferred contexts and other devices.
//
// If somebody makes a circle all the same, the depth counters here and in trace_context.c break it.

#include "d3d_hooks.h"
#include "camera.h"
#include "characters.h"
#include "things.h"
#include "game_build.h"
#include "shadow_size.h"
#include "insert_point.h"
#include "panel.h"
#include "roundtrip.h"
#include "shader_store.h"
#include "trace.h"
#include <d3d11.h>
#include <stddef.h>

#pragma warning(disable: 4054)   // function pointers as void*

// ---- the game's objects -------------------------------------------------

typedef struct {
    char unknown[0x48];
    ID3D11Device* device;
    ID3D11DeviceContext* context;    // the immediate context
} renderer;

// What the game passes around points 8 bytes into the object.
typedef struct {
    void* owner;                     // object + 0x08, the renderer
    HWND window;
    UINT width, height;              // object + 0x10
    int fullscreen, fullscreen_ok;
    IDXGISwapChain* swap;            // object + 0x20
} viewport;

typedef struct { const void* data; int size, capacity; } byte_array;

typedef struct {
    D3D11_INPUT_ELEMENT_DESC element[16];
    UINT count;                      // + 0x1C0
} vertex_declaration;

C_ASSERT(offsetof(renderer, context) == 0x4C);
C_ASSERT(offsetof(viewport, swap) == 0x18);
C_ASSERT(offsetof(vertex_declaration, count) == 0x1C0);

// ---- the way out of a circle --------------------------------------------

// None of these functions calls itself, so a second level is already strange and a third is a
// circle. It ends by not calling on.
#define DEEPEST 2
static __declspec(thread) int g_depth;

static int too_deep(const char* what)
{
    if (g_depth <= DEEPEST) return 0;
    trace_off(what);
    return 1;
}

// ---- end of a frame, and resizing ---------------------------------------

typedef void (__fastcall *end_frame_t)(renderer*, void*, viewport*, int present, int vsync);
typedef void (__fastcall *resize_t)(renderer*, void*, viewport*, UINT w, UINT h, int fullscreen);
static end_frame_t o_end_frame;
static resize_t o_resize;

// The game unbinds everything in here, then calls Present (unless "present" is 0).
static void __fastcall end_frame(renderer* r, void* edx, viewport* v, int present, int vsync)
{
    static int seen;
    g_depth++;
    __try {
        if (!too_deep("the end of a frame")) {
            int ours = present && v && g_depth == 1;
            if (ours && !seen) {
                seen = 1;
                logf_("frame: the first one ends, %ux%u, thread %lu", v->width, v->height, GetCurrentThreadId());
            }
            if (ours) {
                trace_frame_end();
                panel_frame(r->device, r->context, v->swap);
            }
            o_end_frame(r, edx, v, present, vsync);
            if (ours) {
                roundtrip_frame_end();
                insert_point_frame_end(v->width, v->height);
            }
            if (ours) trace_frame_begin(r->device, r->context, v->swap);
        }
    }
    __finally { g_depth--; }
}

static void __fastcall resize(renderer* r, void* edx, viewport* v, UINT w, UINT h, int fullscreen)
{
    g_depth++;
    __try {
        if (!too_deep("resizing")) {
            trace_interrupt("the swap chain is resized");
            roundtrip_resize();
            insert_point_frame_end(0, 0);   // not known until the next frame has ended
            o_resize(r, edx, v, w, h, fullscreen);
        }
    }
    __finally { g_depth--; }
}

// ---- shaders and input layouts ------------------------------------------

typedef void** (__fastcall *make_shader_t)(renderer*, void*, void** out, const byte_array* code);
typedef void** (__fastcall *make_state_t)(renderer*, void*, void** out, const vertex_declaration*, void* strides,
                                          void* vs, void* a, void* b, void* c, void* d);
static make_shader_t o_make_vertex, o_make_pixel, o_make_geometry, o_make_compute;
static make_state_t o_make_state;

static void keep_shader(void* const* out, const byte_array* code, char stage)
{
    __try {
        char* handle = (char*)*out;
        if (!handle || !code || !code->data || code->size <= 0 || code->size > 16 << 20) return;
        // A vertex shader is in an object of the game's that begins with it. For the others the
        // handle is the shader itself plus 4.
        shaders_add(stage == 'v' ? *(void**)handle : handle - 4, stage, code->data, (SIZE_T)code->size);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

static void keep_layout(void* const* out, const vertex_declaration* d)
{
    __try {
        // The game keeps the shaders and the input layout they belong to in one object.
        void* layout = *out ? *(void**)((char*)*out + 0x2C) : NULL;
        if (layout && d && d->count <= 16 && layouts_find(layout) < 0) layouts_add(layout, d->element, d->count);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { }
}

static void** make_shader(make_shader_t original, renderer* r, void* edx, void** out, const byte_array* code, char stage)
{
    g_depth++;
    __try {
        if (too_deep("making a shader")) *out = NULL;
        else {
            original(r, edx, out, code);
            keep_shader(out, code, stage);
        }
    }
    __finally { g_depth--; }
    return out;
}

static void** __fastcall make_vertex(renderer* r, void* edx, void** out, const byte_array* code) { return make_shader(o_make_vertex, r, edx, out, code, 'v'); }
static void** __fastcall make_pixel(renderer* r, void* edx, void** out, const byte_array* code) { return make_shader(o_make_pixel, r, edx, out, code, 'p'); }
static void** __fastcall make_geometry(renderer* r, void* edx, void** out, const byte_array* code) { return make_shader(o_make_geometry, r, edx, out, code, 'g'); }
static void** __fastcall make_compute(renderer* r, void* edx, void** out, const byte_array* code) { return make_shader(o_make_compute, r, edx, out, code, 'c'); }

static void** __fastcall make_state(renderer* r, void* edx, void** out, const vertex_declaration* d, void* strides,
                                    void* vs, void* a, void* b, void* c, void* e)
{
    g_depth++;
    __try {
        if (too_deep("making an input layout")) *out = NULL;
        else {
            o_make_state(r, edx, out, d, strides, vs, a, b, c, e);
            keep_layout(out, d);
        }
    }
    __finally { g_depth--; }
    return out;
}

// ---- install ------------------------------------------------------------

#define TABLE 0xF6B7DC
static const game_slot k_slots[] = {
    { "end of frame", TABLE + 0x0EC, 0x647DB0, 8, { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC }, (void*)end_frame, (void**)&o_end_frame },
    { "resize", TABLE + 0x114, 0x650420, 8, { 0x8B, 0x4C, 0x24, 0x04, 0xFF, 0x74, 0x24, 0x10 }, (void*)resize, (void**)&o_resize },
    { "make pixel shader", TABLE + 0x020, 0x644E00, 6, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 }, (void*)make_pixel, (void**)&o_make_pixel },
    { "make vertex shader", TABLE + 0x024, 0x646340, 6, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 }, (void*)make_vertex, (void**)&o_make_vertex },
    { "make shader state", TABLE + 0x030, 0x644370, 6, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 }, (void*)make_state, (void**)&o_make_state },
    { "make geometry shader", TABLE + 0x03C, 0x644A80, 6, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 }, (void*)make_geometry, (void**)&o_make_geometry },
    { "make compute shader", TABLE + 0x040, 0x644450, 6, { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 }, (void*)make_compute, (void**)&o_make_compute },
};

void d3d_hooks_install(void)
{
    if (!game_build_known()) return;
    shaders_init();
    if (!game_slots_patch(k_slots, sizeof k_slots / sizeof k_slots[0])) return;
    if (!g_cfg.rt_enabled || (g_cfg.camera && !camera_install())) return;
    if (g_cfg.characters && !characters_install()) g_cfg.characters = 0;   // the rest works without
    if (g_cfg.things && !things_install()) g_cfg.things = 0;
    if (!insert_point_install()) return;
    roundtrip_enable();
    if (g_cfg.camera && g_cfg.shadows) shadow_size_install();
}
