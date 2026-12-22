#pragma once
#include "plugin.h"

// Hooks the game's renderer (d3d_hooks.c explains which functions and why). Called once, from
// DllMain: patches memory only.
void d3d_hooks_install(void);
