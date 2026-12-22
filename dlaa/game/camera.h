// The game's camera: its matrices, the jitter in them, and which camera the frame that is being
// drawn belongs to (docs/dlaa-view-matrices.md).
#pragma once
#include "plugin.h"

typedef struct {
    float vp[16];          // translated view-projection, row vectors, without jitter
    float shift[3];        // PreViewTranslation: translated position = position + shift
    float origin[3];
    float turn[9];         // rotation part of the view matrix
    float p00, p11;        // projection
    float width, height;   // of the view on the screen
    float jitter[2];       // pixels, +x right, +y down; 0,0 when the picture has none
    const void* state;     // the game's object for this player's view
} camera;

int camera_install(void);                          // both of its hooks or none
void camera_jitter(int on);                        // for the views made from now on
int camera_seen(void);                             // drawing thread: a known camera is in use
int camera_current(camera* out, int* cut);         // drawing thread: 0 when this frame has none
void camera_frame_end(UINT width, UINT height);    // drawing thread; size of the back buffer

// The matrix the game draws this frame with, jitter included; only after camera_seen().
const float* camera_bound(void);
const float* camera_shift(void);
int camera_is_bound(const float* vp);              // these 64 bytes are that matrix

// Clip position in the current picture to clip position in the earlier one, for row vectors.
int camera_reproject(const camera* now, const camera* before, float out[16]);
// A movement no player makes in one frame. Says which one in "why".
int camera_jumped(const camera* now, const camera* before, const char** why);
