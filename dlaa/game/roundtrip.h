// The scene goes to the 64-bit helper and comes back, once per frame: with DLAA, or with bypass=1
// only copied, so that nothing may change on the screen.
#pragma once
#include "plugin.h"
#include <d3d11.h>

// What the insert point found (insert_point.c). Only valid during the call.
typedef struct {
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11Texture2D *color, *depth;   // RGBA16F and R32_FLOAT, both width x height
    ID3D11ShaderResourceView *color_view, *depth_view;   // of these two
    ID3D11Texture2D* depth_buffer;    // the real one, for its stencil; NULL when it was not found
    UINT width, height;
} scene_inputs;

int roundtrip_enabled(void);          // [roundtrip] enabled, and everything it needs was found
void roundtrip_enable(void);          // from DllMain, when the hooks are in place
int roundtrip_wanted(void);           // enabled, switched on and not given up
void roundtrip_frame(const scene_inputs* in);   // drawing thread, before the game reads the picture
void roundtrip_frame_end(void);       // drawing thread
void roundtrip_small_off(const char* why);   // any thread: the scene is drawn whole again, until somebody switches
void roundtrip_resize(void);          // any thread
void roundtrip_compare(void);         // compares the picture before and after, in the next frame
// For the menu, all from the drawing thread.
typedef struct {
    int on, ready, came_back;          // came_back: this frame did
    UINT width, height;                // of the scene when it is drawn small, 0 otherwise
    const char* no_small;              // why the scene is not drawn small, NULL when nothing is wrong
    int model;                         // 11 is K; what Auto stands for now
    const char* why;                   // it was given up, NULL when somebody switched it off
    float exposure;
    double wait_ms, helper_ms;         // of this frame
} roundtrip_state_now;
roundtrip_state_now roundtrip_look(void);
#define MODES 4
const char* roundtrip_mode_name(int mode);   // of g_cfg.mode; 0 is DLAA, the others draw the scene small
void roundtrip_set_mode(int mode);
void roundtrip_set_exposure(float to);
void roundtrip_restart(void);          // for settings the helper reads only at its start
void roundtrip_note(const char* why); // logs a reason why a frame was left alone, each one once

// For tests: switching on and off like the key does (2 also ends the helper), and
// 0 idle, 1 starting, 2 running, 3 closing. The helper's process id, 0 when there is none.
// The last frame message that was sent (the result is how many frames came back in all), and
// the shared texture of a slot, not referenced.
__declspec(dllexport) void __cdecl dlaa_roundtrip_switch(int on);
__declspec(dllexport) int __cdecl dlaa_roundtrip_state(void);
__declspec(dllexport) DWORD __cdecl dlaa_roundtrip_helper(void);
__declspec(dllexport) UINT __cdecl dlaa_roundtrip_last(void* frame, UINT size);
__declspec(dllexport) ID3D11Texture2D* __cdecl dlaa_roundtrip_texture(int slot);
