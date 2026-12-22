// The place in the frame where the scene is ready and nothing has read it yet: right before the
// first draw with the pixel shader that makes the half-size picture for bloom (docs/dlaa-frame.md,
// section 3).
#pragma once
#include "plugin.h"

int insert_point_install(void);                      // all of its hooks or none
void insert_point_frame_end(UINT width, UINT height);   // size of the back buffer
