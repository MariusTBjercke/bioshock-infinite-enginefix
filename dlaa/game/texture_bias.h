// Sharper textures while the scene is drawn small, or they would be as soft as at the small size.
#pragma once
#include "plugin.h"

// Cube maps are left alone (texture_bias.c). Drawing thread. The hook goes in at the first call, so with DLAA alone there is none.
void texture_bias_hook(void);
float texture_bias_now(void);
void texture_bias_set(float levels);   // for all flat textures set from now on; 0 is the game's own way
