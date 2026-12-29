// The dust in light shafts, which DLSS would wash out.
#pragma once
#include <d3d11.h>

// Drawing thread, from the hooks in insert_point.c.
void dust_shader(int record);         // the next draws use this pixel shader (its number in shader_store.h), or -1
int dust_expected(void);
// Around the game's draw of a light shaft. 0: draw it as always. Otherwise draw it twice, with dust_next in between
// and dust_end after that. The scene is width x height in textures of full_width x full_height, moved by the jitter.
int dust_begin(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height, const float jitter[2]);
void dust_next(void);
void dust_end(void);

// At the insert point, when the picture is finished: puts the dust of this frame on it.
void dust_add(ID3D11DeviceContext* c, ID3D11Texture2D* color);
void dust_frame_end(void);
void dust_close(void);
unsigned dust_counted(void);          // light shafts since the last call
