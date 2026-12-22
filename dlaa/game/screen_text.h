// Lines of text in the upper left corner of the picture.
#pragma once
#include "plugin.h"
#include <d3d11.h>

// Drawing thread, just before the frame ends. Lines end with \n; one that starts with > is marked.
// Leaves the context as it was. Holds nothing of the swap chain.
void screen_text_draw(ID3D11Device* device, ID3D11DeviceContext* context, IDXGISwapChain* swap, const char* text);
