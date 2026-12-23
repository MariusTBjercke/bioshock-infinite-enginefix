// A copy of a game shader in which one written-in distance is scaled.
#pragma once
#include <d3d11.h>

// Finds the one place in the bytecode with "value" twice in a row (a distance in x and y), multiplies it by x and y
// and signs the copy again. NULL when the place is not there exactly once or the shader is not known well enough.
ID3D11PixelShader* shader_scaled(ID3D11Device* device, void* game_shader, float value, float x, float y);
