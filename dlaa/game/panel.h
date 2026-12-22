// The keys, a short message when something is switched, and a small menu on the number pad.
#pragma once
#include "plugin.h"
#include <d3d11.h>

void panel_frame(ID3D11Device* device, ID3D11DeviceContext* context, IDXGISwapChain* swap);   // drawing thread, before the frame ends
__declspec(dllexport) void __cdecl dlaa_panel_press(int key);   // for tests: as if this key had been pressed
