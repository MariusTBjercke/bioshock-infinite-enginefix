// The TV static on the things that a tear brings, which DLSS would smooth away.
#pragma once
#include <d3d11.h>

// Drawing thread, from the hooks in insert_point.c.
void tear_shader(int record);         // the next draws use this pixel shader (its number in shader_store.h), or -1
int tear_expected(void);
// Around the game's draw of such a thing. 0: draw it as always. Otherwise draw it three times, with tear_next before
// the second and the third, and tear_end after that. The scene is width x height in textures of full_width x full_height.
int tear_begin(ID3D11DeviceContext* c, UINT width, UINT height, UINT full_width, UINT full_height);
void tear_next(void);
void tear_end(void);

// At the insert point, when the picture is finished: puts the static of this frame on it.
void tear_add(ID3D11DeviceContext* c, ID3D11Texture2D* color);
void tear_frame_end(void);
void tear_close(void);
unsigned tear_counted(void);          // things since the last call
