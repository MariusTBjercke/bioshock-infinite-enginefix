// The game's materials that use the place on the screen, made to fit a scene in the corner of the texture.
#pragma once
#include <d3d11.h>

// Is it one that is wrong in the corner? For every new pixel shader.
int corner_shader_fits(const void* code, UINT size);
// New bytecode, to be freed, for a scene of width x height in a texture of full_width x full_height. NULL when
// something in the shader is not as expected.
// Tears: things that the game covers with TV static, new in every frame. "find" gives where in the bytecode, 0 for any
// other shader. "clean" is the same shader without the static, to be freed, for a corner when the sizes differ.
UINT corner_static_find(const void* code, UINT size);
// The same for a draw that is blended by its alpha: only when the static is in the color alone. Other materials too.
UINT corner_static_blended(const void* code, UINT size);
void* corner_static_clean(const void* code, UINT size, UINT width, UINT height, UINT full_width, UINT full_height, UINT* new_size);
// Light shafts with sliding dust: where in the bytecode mist and dust come together, 0 for any other shader. The parts are
// the same shader with the mist alone (dust 0) or the dust alone (1), as long as the original, to be freed.
UINT corner_dust_find(const void* code, UINT size);
void* corner_dust_part(const void* code, UINT size, int dust);
// The same for the game's ambient occlusion. HDAO: compute shaders that take the scene's size for the texture's and look a
// number of pixels away. SSAO: a pixel shader that looks away by parts of the texture. As long as the original, to be freed.
void* corner_occlusion_code(const void* code, UINT size, float grow_x, float grow_y);
void* corner_simple_occlusion_code(const void* code, UINT size, float grow_x, float grow_y);
void* corner_shader_code(const void* code, UINT size, UINT width, UINT height, UINT full_width, UINT full_height, UINT* new_size);
