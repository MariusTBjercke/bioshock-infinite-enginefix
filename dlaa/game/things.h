// Motion vectors for rigid things that move: floating buildings with their signs, doors, gondolas, props.
#pragma once
#include "camera.h"
#include <d3d11.h>

int things_install(void);                      // checks the code it relies on

// Drawing thread, from the hooks in insert_point.c:
void things_shader(void* vertex_shader);       // the next draws use this one
int things_expected(void);                     // it is one for rigid things
void things_drawn(void* renderer, ID3D11DeviceContext* c, const void* index_buffer, int base, UINT start, UINT triangles);

// At the insert point, inside motion_draw (which puts the state back and sets target, blending and
// viewport again). "depth" is the finished one, "width" x "height" the picture in its corner.
int things_open(ID3D11Device* device);         // any thread
void things_close(void);
void things_draw(ID3D11DeviceContext* c, ID3D11RenderTargetView* to, ID3D11VertexShader* corner, ID3D11ShaderResourceView* depth,
                 const camera* now, const camera* before, int picture);

void things_keep(void);                        // this frame came back: the next one is compared with it
void things_forget(void);
void things_frame_end(void);

typedef struct { UINT frames, seen, moved, drawn, unclear, full, kb, pixel_frames, gpu_frames; double pixels, cpu_ms, gpu_ms; } things_count;
void things_counted(things_count* out);        // since the last call
