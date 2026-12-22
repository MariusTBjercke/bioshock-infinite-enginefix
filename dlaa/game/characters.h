// Motion vectors for animated characters: their own movement instead of the camera's.
#pragma once
#include "camera.h"
#include <d3d11.h>

int characters_install(void);         // checks the code it relies on; patches nothing. 0: not this time

// Drawing thread, from the hooks in insert_point.c:
void characters_shader(void* vertex_shader);   // the next draws use this one
int characters_expected(void);        // it is one for characters
void characters_drawn(void* renderer, ID3D11DeviceContext* c, int base, UINT start, UINT triangles);

// At the insert point, inside motion_draw (which puts the state back). The target, viewport, depth (t0)
// and stencil (t1) are set. "before" is the camera of the last picture that came back.
int characters_open(ID3D11Device* device);     // any thread
void characters_close(void);
void characters_draw(ID3D11DeviceContext* c, const camera* now, const camera* before, int stencil, int picture);

void characters_keep(void);           // this frame came back: the next one is compared with it
void characters_forget(void);
void characters_frame_end(void);

// seen: in the picture, other: shadows, depth alone and what is not understood. Since the last call; the drawing thread may be adding to it, a number may be off by one.
// held: draws of the weapon and the arms with their own motion; held_pixels: how many pixels got it, in held_frames of the frames.
typedef struct { UINT frames, seen, other, drawn, fresh, unclear, full, kb; double cpu_ms, gpu_ms; UINT gpu_frames, held, held_frames; double held_pixels; } characters_count;
void characters_counted(characters_count* out);
