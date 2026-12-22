// What our own draws change in the game's context, to put it back afterwards.
#pragma once
#include <d3d11.h>

#define TARGETS D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT
#define STREAMS 8               // vertex buffers
#define VIEWPORTS D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE

// Enough for draws with one constant buffer and two textures in the pixel shader. The game uses no
// class instances, no stream output and no UAVs.
typedef struct {
    ID3D11InputLayout* layout;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    ID3D11VertexShader* vs;
    ID3D11HullShader* hs;
    ID3D11DomainShader* ds;
    ID3D11GeometryShader* gs;
    ID3D11PixelShader* ps;
    ID3D11Buffer *constants, *vs_constants[2], *stream[STREAMS], *indices;
    UINT stride[STREAMS], offset[STREAMS], index_offset;
    DXGI_FORMAT index_format;
    ID3D11ShaderResourceView* view[2];
    ID3D11RenderTargetView* target[TARGETS];
    ID3D11DepthStencilView* depth_target;
    ID3D11BlendState* blend;
    float factor[4];
    UINT mask, ref, viewports;
    ID3D11DepthStencilState* depth;
    ID3D11RasterizerState* raster;
    D3D11_VIEWPORT viewport[VIEWPORTS];
} context_state;

void context_save(ID3D11DeviceContext* c, context_state* s);
void context_restore(ID3D11DeviceContext* c, context_state* s);
