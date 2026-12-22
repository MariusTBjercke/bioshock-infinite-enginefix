// The scene drawn small, in the upper left corner of the game's full-size textures (docs/dlaa-upscaling.md):
// this makes full-size pictures out of the corner. It needs no helper.
#pragma once
#include "roundtrip.h"

// All from the drawing thread.
int small_scene_open(ID3D11Device* device, UINT width, UINT height);   // textures of the full size; cheap when they are there
void small_scene_close(void);
int small_scene_is_open(void);

// The game's colour (only when "from" is given: the corner is in that texture) and depth become whole.
// 0: nothing was written.
int small_scene_stretch(const scene_inputs* in, ID3D11ShaderResourceView* from, UINT width, UINT height, const float* jitter);
// The same for the light shafts, which are a quarter as large and in slot 4 when tone mapping draws.
void small_scene_shafts(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height);
