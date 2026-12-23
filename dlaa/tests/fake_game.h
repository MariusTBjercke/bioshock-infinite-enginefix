// The parts of the game the plugin looks at, for the stand-in: the renderer's function table and
// the start of its functions, at the game's own addresses (RVAs) inside the stand-in's image, and
// a file header that says it is the known build. So the plugin that is tested is the one that is
// shipped, with all of its checks and without a switch for tests.
#pragma once
#include <windows.h>
#include <d3d11_1.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_IMAGE 0x14BB000
#define GAME_STAMP 0x6AF67D46
#define TABLE_RVA 0xF6B7DC
#pragma warning(disable: 4054 4055)

static unsigned char g_space[GAME_IMAGE];     // makes the image large enough

// Constants of the vertex shader: the game writes to "data", and the next draw gives it to Direct3D.
typedef struct { char unknown[0x2C]; UINT size, dirty; void* data; char more[0x10]; ID3D11Buffer* buffer; } game_constants;
typedef struct {
    void** table; char unknown[0x44]; ID3D11Device* device; ID3D11DeviceContext* context;
    char unknown2[0x78]; UINT instances; char unknown3[0x30C]; game_constants** constants;
} game_renderer;
typedef struct { void* owner; HWND window; UINT width, height; int fullscreen, ok; IDXGISwapChain* swap; } game_viewport;
typedef struct { const void* data; int size, capacity; } game_bytes;
typedef struct { D3D11_INPUT_ELEMENT_DESC element[16]; UINT count; } game_declaration;
// Handles point 8 bytes into these two.
typedef struct { void* table; int refs; ID3D11VertexShader* shader; void* code; int size; } game_vertex_shader;
typedef struct { void* table; int refs; char unknown[0x2C]; ID3D11InputLayout* layout; ID3D11VertexShader* vs; ID3D11PixelShader* ps; } game_state;

static game_renderer g_renderer;
static HRESULT g_resized;
static int g_endCalls;

static unsigned char* game_at(UINT rva) { return (unsigned char*)GetModuleHandleA(NULL) + rva; }
static void** game_slot_at(UINT offset) { return (void**)game_at(TABLE_RVA + offset); }

// What the functions do in the game (docs/dlaa-present-device.md), without the rest.
static void __fastcall game_end_frame(game_renderer* r, void* edx, game_viewport* v, int present, int vsync)
{
    ID3D11ShaderResourceView* none = NULL;
    (void)edx;
    g_endCalls++;
    ID3D11DeviceContext_PSSetShaderResources(r->context, 0, 1, &none);
    ID3D11DeviceContext_OMSetRenderTargets(r->context, 0, NULL, NULL);
    ID3D11DeviceContext_PSSetShader(r->context, NULL, NULL, 0);
    if (present) IDXGISwapChain_Present(v->swap, vsync != 0, 0);
}

static void __fastcall game_resize(game_renderer* r, void* edx, game_viewport* v, UINT w, UINT h, int fullscreen)
{
    (void)r; (void)edx; (void)fullscreen;
    g_resized = IDXGISwapChain_ResizeBuffers(v->swap, 1, w, h, DXGI_FORMAT_R8G8B8A8_UNORM, 2);
}

static void** __fastcall game_make_vertex(game_renderer* r, void* edx, void** out, const game_bytes* code)
{
    game_vertex_shader* o = (game_vertex_shader*)calloc(1, sizeof *o);
    (void)edx;
    r->device->lpVtbl->CreateVertexShader(r->device, code->data, (SIZE_T)code->size, NULL, &o->shader);
    o->code = malloc((size_t)code->size);
    memcpy(o->code, code->data, (size_t)code->size);
    o->size = code->size;
    *out = (char*)o + 8;
    return out;
}

static void** __fastcall game_make_pixel(game_renderer* r, void* edx, void** out, const game_bytes* code)
{
    ID3D11PixelShader* p = NULL;
    (void)edx;
    r->device->lpVtbl->CreatePixelShader(r->device, code->data, (SIZE_T)code->size, NULL, &p);
    *out = p ? (char*)p + 4 : NULL;
    return out;
}

static void** __fastcall game_make_state(game_renderer* r, void* edx, void** out, const game_declaration* d, void* strides,
                                         void* vs, void* a, void* b, void* c, void* e)
{
    game_state* o = (game_state*)calloc(1, sizeof *o);
    game_vertex_shader* v = (game_vertex_shader*)((char*)vs - 8);
    (void)edx; (void)strides; (void)a; (void)b; (void)c; (void)e;
    r->device->lpVtbl->CreateInputLayout(r->device, d->element, d->count, v->code, (SIZE_T)v->size, &o->layout);
    *out = (char*)o + 8;
    return out;
}

static void __fastcall game_set_state(game_renderer* r, void* edx, void* state)
{
    game_state* o = (game_state*)((char*)state - 8);
    (void)edx;
    ID3D11DeviceContext_IASetInputLayout(r->context, o->layout);
    ID3D11DeviceContext_VSSetShader(r->context, o->vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(r->context, o->ps, NULL, 0);
}

static void game_commit(game_renderer* r)
{
    UINT i;
    for (i = 0; r->constants && i < 6; i++) {
        game_constants* c = r->constants[i];
        if (!c || !c->dirty) continue;
        c->dirty = 0;
        ID3D11DeviceContext_UpdateSubresource(r->context, (ID3D11Resource*)c->buffer, 0, NULL, c->data, 0, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(r->context, i, 1, &c->buffer);
    }
}

// Both draw a triangle over everything, or a mesh when they get a number of triangles (g) of type 0
// (b). The arguments come through or the stack is wrong.
static void (*g_atDraw)(void);       // sees the context as the game's own function does
static UINT g_drawArguments;
static void __fastcall game_draw(game_renderer* r, void* edx, UINT a, UINT b, UINT c, UINT d, UINT e, UINT f, UINT g, UINT h, UINT i)
{
    (void)edx;
    g_drawArguments = a + b * 10 + c * 100 + d * 1000 + e * 10000 + f * 100000 + g * 1000000 + h * 10000000 + i * 100000000;
    game_commit(r);
    if (g_atDraw) g_atDraw();
    if (g && !b && r->instances > 1) ID3D11DeviceContext_DrawIndexedInstanced(r->context, g * 3, r->instances, f, (int)c, 0);
    else if (g && !b) ID3D11DeviceContext_DrawIndexed(r->context, g * 3, f, (int)c);
    else ID3D11DeviceContext_Draw(r->context, 3, 0);
}
static void __fastcall game_draw_up(game_renderer* r, void* edx, UINT a, UINT b, UINT c, UINT d, UINT e, UINT f, UINT g, UINT h)
{
    game_draw(r, edx, a, b, c, d, e, f, g, h, 0);
}

// The scene renderer's constructor: copies the view (docs/dlaa-view-matrices.md). A few places in
// memory take turns, as in the game, so a new view may have the address of an old one.
#define VIEW_BYTES 0x11A0
typedef struct { const char* view; } game_family;
typedef struct { char unknown[0x50]; char* views; int count; char unknown2[0x58]; int width, height; } game_scene_renderer;
static char g_viewMemory[4][VIEW_BYTES];
static game_scene_renderer g_sceneRenderer[4];
static int g_viewsMade, g_viewsBound;
static void* __fastcall game_make_scene_renderer(game_scene_renderer* r, void* edx, game_family* family, void* canvas, UINT x)
{
    (void)edx;
    if (canvas != (void*)0x1234 || x != 0) { printf("  FAIL  the constructor's arguments\n"); ExitProcess(1); }
    r->views = g_viewMemory[g_viewsMade++ % 4];
    r->count = 1;
    memset(r->views, 0, VIEW_BYTES);
    memcpy(r->views, family->view, 0x6D0);
    r->width = (int)*(const float*)(family->view + 0x3C);
    r->height = (int)*(const float*)(family->view + 0x40);
    return r;
}
static void __fastcall game_set_view(game_renderer* r, void* edx, const char* view, const float* vp, const float* origin)
{
    (void)r; (void)edx; (void)view; (void)vp; (void)origin;
    g_viewsBound++;
}
// Set a texture: only the bias of the sampler and that the arguments come through.
static struct { float bias; int calls, wrong; void* given; } g_texture;
static void __fastcall game_set_texture(game_renderer* r, void* edx, void* shader, UINT slot, UINT sampler_slot, const char* state,
                                        void* texture, float bias, float largest, float smallest)
{
    (void)r; (void)edx;
    g_texture.calls++;
    g_texture.bias = state ? *(const float*)(state + 0x10) : 99;
    g_texture.wrong += shader != (void*)1 || slot != 2 || sampler_slot != 3 || texture != g_texture.given || bias != 0 || largest != -1 || smallest != -1 ||
                       (state && (*(const UINT*)state != 0x55 || *(const UINT*)(state + 0x30) != 0x77));
}
typedef void* (__fastcall *make_scene_t)(void*, void*, void* family, void* canvas, UINT x);
// The game's call, with the code in front of it: push edi, mov edi,[esp+8], mov edx,ecx,
// mov eax,[esp+0Ch], push [esp+10h], 3 x nop, mov ecx,edx, push eax, push edi, call, pop edi, ret 0Ch
#define SCENE_CALL ((make_scene_t)(void*)game_at(0x4A54E0))
static void game_scene_call(void)
{
    static const char code[] = "\x57\x8B\x7C\x24\x08\x8B\xD1\x8B\x44\x24\x0C\xFF\x74\x24\x10\x90\x90\x90"
                               "\x8B\xCA\x50\x57\xE8\xC5\xFC\xFE\xFF\x5F\xC2\x0C";
    DWORD old;
    VirtualProtect(game_at(0x4A54E0), 64, PAGE_EXECUTE_READWRITE, &old);
    memcpy(game_at(0x4A54E0), code, sizeof code);
}

// The handle of a compute shader is the shader itself plus 4.
static void** __fastcall game_make_compute(game_renderer* r, void* edx, void** out, const game_bytes* code)
{
    ID3D11ComputeShader* s = NULL;
    (void)edx;
    ID3D11Device_CreateComputeShader(r->device, code->data, (SIZE_T)code->size, NULL, &s);
    *out = s ? (char*)s + 4 : NULL;
    return out;
}

static void __fastcall game_dispatch(game_renderer* r, void* edx, char* handle, UINT x, UINT y, UINT z)
{
    (void)edx;
    ID3D11DeviceContext_CSSetShader(r->context, handle ? (ID3D11ComputeShader*)(handle - 4) : NULL, NULL, 0);
    ID3D11DeviceContext_Dispatch(r->context, x, y, z);
    ID3D11DeviceContext_CSSetShader(r->context, NULL, NULL, 0);
}

static void game_unused(void) { printf("  FAIL  a function was called that the stand-in does not have\n"); ExitProcess(1); }

// The first bytes of the game's function, something that undoes them, and a jump to ours.
static void game_code(UINT rva, const char* start, size_t length, void* does)
{
    unsigned char* at = game_at(rva);
    DWORD old;
    VirtualProtect(at, 64, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, start, length);
    at += length;
    *at = 0xE9;
    *(int*)(at + 1) = (int)((char*)does - (char*)(at + 5));
}
static void game_function(UINT slot, UINT rva, const char* start, size_t length, void* does)
{
    game_code(rva, start, length, does);
    *game_slot_at(slot) = game_at(rva);
}

static void game_build(void)
{
    static const char plain[] = "\x55\x8B\xEC\x6A\xFF\x68\0\0\0\0" "\x8B\xE5\x5D";
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)game_at((UINT)((IMAGE_DOS_HEADER*)game_at(0))->e_lfanew);
    DWORD old;
    int i;
    if (game_at(0x495000) < g_space || game_at(TABLE_RVA + 0x1000) > g_space + sizeof g_space) {
        printf("  FAIL  the game's addresses are not inside the stand-in\n");
        ExitProcess(1);
    }
    C_ASSERT(offsetof(game_renderer, context) == 0x4C && offsetof(game_viewport, swap) == 0x18);
    C_ASSERT(offsetof(game_scene_renderer, width) == 0xB0);
    C_ASSERT(offsetof(game_renderer, instances) == 0xC8 && offsetof(game_renderer, constants) == 0x3D8);
    C_ASSERT(offsetof(game_constants, size) == 0x2C && offsetof(game_constants, data) == 0x34);
    C_ASSERT(offsetof(game_state, layout) == 0x34 && offsetof(game_declaration, count) == 0x1C0);
    VirtualProtect(nt, sizeof *nt, PAGE_READWRITE, &old);
    nt->FileHeader.TimeDateStamp = GAME_STAMP;
    nt->OptionalHeader.SizeOfImage = GAME_IMAGE;
    VirtualProtect(nt, sizeof *nt, old, &old);

    for (i = 0; i < 0x340; i += 4) *game_slot_at((UINT)i) = (void*)game_unused;
    game_function(0x0EC, 0x647DB0, "\x55\x8B\xEC\x83\xE4\xF0\x83\xEC\x48\x8B\xE5\x5D", 12, (void*)game_end_frame);
    game_function(0x114, 0x650420, "\x8B\x4C\x24\x04\xFF\x74\x24\x10\x83\xC4\x04", 11, (void*)game_resize);
    game_function(0x020, 0x644E00, plain, 13, (void*)game_make_pixel);
    game_function(0x024, 0x646340, plain, 13, (void*)game_make_vertex);
    game_function(0x030, 0x644370, plain, 13, (void*)game_make_state);
    game_function(0x03C, 0x644A80, plain, 13, (void*)game_unused);
    game_function(0x040, 0x644450, plain, 13, (void*)game_make_compute);
    game_function(0x044, 0x646C10, "\x8B\x54\x24\x04\x53\x56\x8B\xD9\x5E\x5B", 10, (void*)game_dispatch);
    game_function(0x134, 0x650CA0, "\x53\x55\x56\x8B\x74\x24\x10\x57\x5F\x5E\x5D\x5B", 12, (void*)game_set_state);
    game_function(0x1FC, 0x6471E0, "\x53\x55\x56\x8B\x74\x24\x10\x8B\xE9\x5E\x5D\x5B", 12, (void*)game_draw);
    game_function(0x218, 0x6472C0, "\x83\xEC\x0C\x53\x55\x8B\x6C\x24\x18\x5D\x5B\x83\xC4\x0C", 14, (void*)game_draw_up);
    game_function(0x1AC, 0x652620, "\x55\x8B\xEC\x83\xE4\xF0\x81\xEC\xD8\0\0\0\x8B\xE5\x5D", 15, (void*)game_set_view);
    game_function(0x168, 0x651CA0, "\x51\x53\x8B\x5C\x24\x1C\x8D\x54\x24\x18\x5B\x59", 12, (void*)game_set_texture);
    game_code(0x4951C0, "\x53\x8B\xDC\x83\xEC\x08\x83\xE4\xF0\x8B\xE3\x5B", 12, (void*)game_make_scene_renderer);
    game_scene_call();
    // Pieces of the two functions that use the constants. The stand-in never runs these.
    memcpy(game_at(0x6438E0), "\x8B\x86\xD8\x03\0\0\x8B\x1C", 8);
    memcpy(game_at(0x643859), "\x8B\x4E\x2C\x8B\x56\x44\xD1\xE9", 8);
    memcpy(game_at(0x643894), "\x51\xFF\x76\x34\x8B\x3A\x6A\0", 8);
    memcpy(game_at(0x64727C), "\x8B\x95\xC8\0\0\0\x8B\x08", 8);
    // Read-only, like the game's.
    // The four instructions that read ShadowTexelsPerPixel.
    for (i = 0; i < 4; i++) {
        static const UINT k_at[] = { 0x59FB12, 0x5A0654, 0x5A1122, 0x5ACE32 };
        const void* setting = game_at(0x131921C);
        memcpy(game_at(k_at[i]), i == 3 ? "\xF3\x0F\x10\x0D" : "\xF3\x0F\x59\x0D", 4);
        memcpy(game_at(k_at[i]) + 4, &setting, 4);
    }
    *(float*)game_at(0x131921C) = 1.25f;
    {
        const void* number = game_at(0xF417E8);        // characters: size in pixels / 320
        memcpy(game_at(0x44F3D2), "\xF3\x0F\x5E\x15", 4);
        memcpy(game_at(0x44F3D2) + 4, &number, 4);
        *(float*)game_at(0xF417E8) = 320;
    }
    VirtualProtect(game_at(TABLE_RVA), 0x340, PAGE_READONLY, &old);
    g_renderer.table = game_slot_at(0);
}

// How the game calls them: through the table.
typedef void (__fastcall *end_frame_t)(game_renderer*, void*, game_viewport*, int, int);
typedef void (__fastcall *resize_t)(game_renderer*, void*, game_viewport*, UINT, UINT, int);
typedef void** (__fastcall *make_shader_t)(game_renderer*, void*, void**, const game_bytes*);
typedef void** (__fastcall *make_state_t)(game_renderer*, void*, void**, const game_declaration*, void*, void*, void*, void*, void*, void*);
typedef void (__fastcall *set_state_t)(game_renderer*, void*, void*);
typedef void (__fastcall *dispatch_t)(game_renderer*, void*, char*, UINT, UINT, UINT);
typedef void (__fastcall *game_draw_t)(game_renderer*, void*, UINT, UINT, UINT, UINT, UINT, UINT, UINT, UINT, UINT);
typedef void (__fastcall *game_draw_up_t)(game_renderer*, void*, UINT, UINT, UINT, UINT, UINT, UINT, UINT, UINT);
typedef void (__fastcall *set_view_t)(game_renderer*, void*, const char* view, const float* vp, const float* origin);
typedef void (__fastcall *set_texture_t)(game_renderer*, void*, void* shader, UINT, UINT, const char* state, void* texture, float, float, float);
#define GAME(type, offset) ((type)g_renderer.table[(offset) / 4])

static void* make_shader(UINT offset, const void* code, SIZE_T size)
{
    void* out = NULL;
    game_bytes b;
    b.data = code; b.size = b.capacity = (int)size;
    GAME(make_shader_t, offset)(&g_renderer, NULL, &out, &b);
    return out;
}

static float character_number(void)
{
    const float* from;
    memcpy((void*)&from, game_at(0x44F3D2) + 4, 4);
    return *from;
}

// What the game's shadow code gets for ShadowTexelsPerPixel: the four have to agree.
static float shadow_texels(void)
{
    static const UINT k_at[] = { 0x59FB12, 0x5A0654, 0x5A1122, 0x5ACE32 };
    const float* from[4];
    int i;
    for (i = 0; i < 4; i++) memcpy((void*)&from[i], game_at(k_at[i]) + 4, 4);
    return from[0] == from[1] && from[0] == from[2] && from[0] == from[3] ? *from[0] : -1;
}

static ID3D11InputLayout* make_layout(const D3D11_INPUT_ELEMENT_DESC* e, UINT n, void* vs)
{
    game_declaration d = { 0 };
    void* out = NULL;
    memcpy(d.element, e, n * sizeof *e);
    d.count = n;
    GAME(make_state_t, 0x30)(&g_renderer, NULL, &out, &d, NULL, vs, NULL, NULL, NULL, NULL);
    return ((game_state*)((char*)out - 8))->layout;
}
