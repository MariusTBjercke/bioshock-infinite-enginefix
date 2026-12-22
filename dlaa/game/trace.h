// Writes down what the game draws in one frame. Driven by the present hook.
#pragma once
#include "plugin.h"
#include <dxgi.h>

void trace_before_present(IDXGISwapChain* swap, UINT flags);
void trace_after_present(IDXGISwapChain* swap, UINT flags);
void trace_abort(const char* why);

// For tests: the same as pressing the key, and 0 idle, 1 asked for, 2 tracing, 3 writing files.
__declspec(dllexport) void __cdecl dlaa_trace_request(void);
__declspec(dllexport) int __cdecl dlaa_trace_state(void);
