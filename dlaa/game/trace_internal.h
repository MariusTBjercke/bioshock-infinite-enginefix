// Shared by the trace_*.c files. Everything here belongs to the one thread that draws.
#pragma once
#include "plugin.h"
#include "hook.h"
#include "shader_report.h"
#include "text.h"
#include <d3d11_1.h>

// ---- the trace ----------------------------------------------------------

typedef struct {
    volatile LONG active;        // hooks record
    int busy;                    // our own calls, and what they cause, are not recorded
    int faulted;
    DWORD thread;
    volatile LONG other_thread;  // calls from other threads: passed on, only counted
    int frame, frames;
    UINT event;
    char folder[MAX_PATH];
    text_file full, summary;
    const char* volatile interrupted;   // why the trace is given up at the next end of frame
    void* back_buffer_object;    // compared only: a reference would make the game's resize fail
    ID3D11Device* device;
    ID3D11DeviceContext1* ctx;   // the immediate context; has1 tells if the ...1 methods exist
    int has1;
    int back_buffer;             // resource numbers
    UINT width, height;          // of the back buffer
    UINT command_lists, indirect;
} trace_info;
extern trace_info g_t;
extern shadow g_shadow;

// Our own calls go straight to the original table, never through our hooks.
#define CTX ((const ID3D11DeviceContext1Vtbl*)g_shadow.original)

// ---- resources (trace_resources.c) --------------------------------------

typedef struct {
    ID3D11Resource* object;      // a reference is held until the trace ends (not the back buffer)
    int dimension;               // D3D11_RESOURCE_DIMENSION
    UINT format, width, height, depth, mips, samples, bind, usage, misc;
    UINT generation;             // goes up when the content changes
    UINT cap_pass, cap_generation, cap_first, cap_size;   // last constant buffer copy
    UINT target_draws, first_target;   // drawn to: how often, first event
    int back_buffer;
} resource;
int resource_of(void* object);             // number, adds it when new; -1 for NULL
int resource_known(void* object);          // number or -1
resource* resource_get(int number);
void resource_changed(void* object);
void resource_text(int number, text_span* out);      // "T12 R16G16B16A16_FLOAT 3840x2160"
const char* resource_name(int number, char* out);    // "T12", out holds 16 characters
void resources_write(void);                // resources.txt
void resources_release(void);

typedef struct { int resource; UINT sub, format, mip, slice, width, height; } target;
int target_of_rtv(ID3D11RenderTargetView* v, target* out);
int target_of_dsv(ID3D11DepthStencilView* v, target* out);

// ---- recording (trace_record.c) -----------------------------------------

typedef struct {
    int record;                  // in the shader store, -1 = not made by the game's own functions
    void* object;
    char stage;
    int has_facts;
    shader_facts facts;
    UINT64 hash;
    UINT draws, first_event, first_pass, skinned_draws;
} used_shader;
extern used_shader g_used[];
extern int g_usedCount;
#define MAX_USED 4096

void record_begin(void);
void record_frame_begin(void);             // the second and later frames
void record_frame_end(void);
void record_end(void);
void record_draw(const char* kind, UINT elements, UINT instances, const char* args, void* from);
void record_dispatch(const char* args, void* from);
void record_targets(UINT uavs, ID3D11UnorderedAccessView* const* uav, void* from);
void record_clear_color(ID3D11RenderTargetView* v, const FLOAT c[4], void* from);
void record_clear_depth(ID3D11DepthStencilView* v, UINT flags, FLOAT depth, UINT8 stencil, void* from);
void record_copy(const char* kind, void* to, UINT to_sub, void* source, UINT source_sub, const char* args, void* from);
void record_update(const char* kind, void* to, UINT sub, const D3D11_BOX* box, void* from);
void record_map(void* to, UINT type);
void record_note(const char* kind, const char* args, void* from);

// ---- constant buffers (trace_constants.c) -------------------------------

typedef struct { UINT event, pass, offset, size, first; int frame, resource, shader; char stage; UCHAR slot; } capture;
typedef struct { capture* list; int count; unsigned char* data; UINT used, skipped; } capture_set;
void constants_begin(void);
int constants_take(char stage, int shader, int slot, ID3D11Buffer* b, UINT first, UINT pass);
void constants_end(capture_set* out);      // reads the copies back
void constants_write(const char* folder, const capture_set* set, const shader_names* names);   // any thread

// ---- pictures (trace_pictures.c) ----------------------------------------

void pictures_begin(void);
void pictures_take(const target* t, int depth, UINT pass);
void pictures_end(void);

// ---- hooks (trace_context.c) --------------------------------------------

int context_hook(void);
void context_unhook(void);
