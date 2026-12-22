// Finds the game's Direct3D 11 device and swap chain, whichever comes first: this plugin or they.
#pragma once
#include "plugin.h"

void d3d_hooks_install(void);
int d3d_deferred_contexts(void);   // how many the program has made so far
