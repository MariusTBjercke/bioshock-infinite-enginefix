// Compares two textures of the same size and format, pixel by pixel. Slow: only on request.
#pragma once
#include "plugin.h"
#include <d3d11.h>

typedef struct { UINT pixels, different; double worst; } comparison;
// RGBA16F or R32_FLOAT. "worst" is the largest difference in one channel.
int pictures_compare(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* a, ID3D11Texture2D* b, comparison* out);
