// The scene goes to the 64-bit helper and comes back, once per frame. For now the helper only
// copies it (bypass), so nothing may change on the screen.
#pragma once
#include "plugin.h"
#include <d3d11.h>

// What the insert point found (insert_point.c). Only valid during the call.
typedef struct {
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11Texture2D *color, *depth;   // RGBA16F and R32_FLOAT, both width x height
    UINT width, height;
} scene_inputs;

int roundtrip_enabled(void);          // [roundtrip] enabled, and everything it needs was found
void roundtrip_enable(void);          // from DllMain, when the hooks are in place
int roundtrip_wanted(void);           // enabled, switched on and not given up
void roundtrip_frame(const scene_inputs* in);   // drawing thread, before the game reads the picture
void roundtrip_frame_end(void);       // drawing thread: looks at the key
void roundtrip_resize(void);          // any thread
void roundtrip_compare(void);         // compares the picture before and after, in the next frame
void roundtrip_note(const char* why); // logs a reason why a frame was left alone, each one once

// For tests: switching on and off like the key does (2 also ends the helper), and
// 0 idle, 1 starting, 2 running, 3 closing. The helper's process id, 0 when there is none.
__declspec(dllexport) void __cdecl dlaa_roundtrip_switch(int on);
__declspec(dllexport) int __cdecl dlaa_roundtrip_state(void);
__declspec(dllexport) DWORD __cdecl dlaa_roundtrip_helper(void);
