// How long some draws take on the card, without waiting for the answer. One for each user, zeroed at first.
#pragma once
#include <d3d11.h>

#define GPU_TIMERS 4
typedef struct {
    struct { ID3D11Query *whole, *from, *to; int used; } t[GPU_TIMERS];
    UINT next;
} gpu_timer;

void gpu_timer_open(gpu_timer* g, ID3D11Device* device);   // without its queries it only cannot tell the time
void gpu_timer_close(gpu_timer* g);
// Starts a measurement when one is free, and adds the one that is free by now to ms and frames.
int gpu_timer_start(gpu_timer* g, ID3D11DeviceContext* c, double* ms, UINT* frames);
void gpu_timer_stop(gpu_timer* g, ID3D11DeviceContext* c, int i);
