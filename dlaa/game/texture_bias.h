// Sharper textures while the scene is drawn small, or they would be as soft as at the small size.
#pragma once
#include "plugin.h"

// Drawing thread. The hook goes in at the first call, so with DLAA alone there is none.
void texture_bias_hook(void);
void texture_bias_set(float levels);   // for all textures set from now on; 0 is the game's own way
