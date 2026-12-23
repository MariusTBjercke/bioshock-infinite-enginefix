// The scene drawn small, in the upper left corner of the game's full-size textures (docs/dlaa-upscaling.md):
// this makes full-size pictures out of the corner. It needs no helper. It also sharpens the whole picture.
#pragma once
#include "roundtrip.h"

// All from the drawing thread.
int small_scene_open(ID3D11Device* device, UINT width, UINT height);   // textures of the full size; cheap when they are there
void small_scene_close(void);
int small_scene_is_open(void);

// The game's colour (only when "from" is given: the corner is in that texture) and depth become whole.
// 0: nothing was written.
int small_scene_stretch(const scene_inputs* in, ID3D11ShaderResourceView* from, UINT width, UINT height, const float* jitter);
// Sharpens the game's colour, which is whole. 0 to 1. 0 as the result: nothing was written.
int small_scene_sharpen(const scene_inputs* in, float sharpness);
// Tone mapping is the last to come after everything of the game that reads the depth. What reads it later is
// Advanced Configurator's SSGI, which knows the small rectangle and wants the depth in the corner, as the game
// drew it. With the whole one it lights a ghost of everything, too large by full / small.
void small_scene_depth_back(ID3D11DeviceContext* c);
// The game's shader that applies distortion, for a scene in the corner. NULL when nothing is open.
ID3D11PixelShader* small_scene_distortion(void);
// A material of the game that is wrong in the corner (its number in shader_store.h), for a scene of this size in the corner.
// NULL when it could not be made.
ID3D11PixelShader* small_scene_material(int record, UINT width, UINT height);
void* small_scene_occlusion(int which, void* game_shader, UINT width, UINT height);   // 0 and 1: compute shaders, 2: a pixel shader
// For the game's first pass of the light shafts, after it has set its shaders: the vertex shader for a scene of this
// size in the corner, with a constant of its own in slot 13, which the game does not use.
void small_scene_rays(ID3D11DeviceContext* c, UINT width, UINT height);
// The stretch for the light shafts, which are a quarter as large and in slot 4 when tone mapping draws.
void small_scene_shafts(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height);
