// Writes down what the game draws in one frame. Driven by the hook on the end of a frame.
#pragma once
#include "plugin.h"
#include <d3d11.h>

void trace_frame_end(void);     // before the game's end-of-frame function: takes our hooks away
void trace_frame_begin(ID3D11Device* device, ID3D11DeviceContext* ctx, IDXGISwapChain* swap);   // after it
void trace_interrupt(const char* why);   // any thread: nothing more is recorded
void trace_off(const char* where);       // any thread: a circle of hooks; no trace until the next start

void address_space(UINT* free_mb, UINT* largest_mb);   // free, and the largest free block, in MB

// For tests: the same as pressing the key, and 0 idle, 1 asked for, 2 tracing, 3 writing files.
__declspec(dllexport) void __cdecl dlaa_trace_request(void);
__declspec(dllexport) int __cdecl dlaa_trace_state(void);
