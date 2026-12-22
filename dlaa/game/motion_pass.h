// Draws the motion vectors (motion.hlsl) with the game's context, and leaves the context as it was.
#pragma once
#include "plugin.h"
#include <d3d11.h>

typedef struct {
    float reproject[16];
    float size[2], jitter[2];
    UINT weapon, unused[3];
} motion_constants;

typedef struct {
    ID3D11VertexShader* corner;
    ID3D11PixelShader *motion, *picture;
    ID3D11Buffer* constants;
    ID3D11BlendState* blend;
    ID3D11DepthStencilState* depth;
    ID3D11RasterizerState* raster;
} motion_pass;

int motion_open(motion_pass* m, ID3D11Device* device);   // any thread
void motion_close(motion_pass* m);
// "picture" draws colours to look at instead of numbers. "stencil" may be NULL.
void motion_draw(motion_pass* m, ID3D11DeviceContext* c, ID3D11RenderTargetView* to, ID3D11ShaderResourceView* depth,
                 ID3D11ShaderResourceView* stencil, motion_constants* k, int picture);
