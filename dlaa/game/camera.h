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
    float width, height;   // pixels the view is drawn with
    float jitter[2];       // pixels, +x right, +y down; 0,0 when the picture has none
    const void* state;     // the game's object for this player's view
} camera;

int camera_install(void);                          // both of its hooks or none
void camera_jitter(int on);                        // for the views made from now on
void camera_scene(UINT width, UINT height);        // the same: drawn with so many pixels; 0, 0 is the whole screen
int camera_seen(void);                             // drawing thread: a known camera is in use
int camera_current(camera* out, int* cut);         // drawing thread: 0 when this frame has none
void camera_frame_end(UINT width, UINT height);    // drawing thread; size of the back buffer

// Drawing thread. The view in use was made small: it draws in the upper left corner of full-size textures.
// Before anything reads the finished picture it has to be put back.
int camera_small(UINT* width, UINT* height, float jitter[2]);
int camera_restore(void);                          // 0: it was not where it should be. 1 also when nothing is small

// The matrix the game draws this frame with, jitter included; only after camera_seen().
const float* camera_bound(void);
const float* camera_shift(void);
int camera_is_bound(const float* vp);              // these 64 bytes are that matrix

// Clip position in the current picture to clip position in the earlier one, for row vectors.
int camera_reproject(const camera* now, const camera* before, float out[16]);
// A movement no player makes in one frame. Says which one in "why".
int camera_jumped(const camera* now, const camera* before, const char** why);
