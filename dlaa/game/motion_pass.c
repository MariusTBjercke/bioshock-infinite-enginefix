#include "motion_pass.h"
#include "characters.h"
#include <string.h>
// Made from motion.hlsl by build-game.ps1
#include "motion_corner.h"
#include "motion_motion.h"
#include "motion_picture.h"

#define TARGETS D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT
#define VIEWPORTS D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE
#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)

int motion_open(motion_pass* m, ID3D11Device* device)
{
    D3D11_BUFFER_DESC b = { sizeof(motion_constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_BLEND_DESC blend = { 0 };
    D3D11_DEPTH_STENCIL_DESC depth = { 0 };
    D3D11_RASTERIZER_DESC raster = { 0 };
    blend.RenderTarget[0].SrcBlend = blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlend = blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    blend.RenderTarget[0].BlendOp = blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
    depth.FrontFace.StencilFailOp = depth.FrontFace.StencilDepthFailOp = depth.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    depth.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    depth.BackFace = depth.FrontFace;
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    return SUCCEEDED(ID3D11Device_CreateVertexShader(device, k_motion_corner, sizeof k_motion_corner, NULL, &m->corner)) &&
           SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_motion_motion, sizeof k_motion_motion, NULL, &m->motion)) &&
           SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_motion_picture, sizeof k_motion_picture, NULL, &m->picture)) &&
           SUCCEEDED(ID3D11Device_CreateBuffer(device, &b, NULL, &m->constants)) &&
           SUCCEEDED(ID3D11Device_CreateBlendState(device, &blend, &m->blend)) &&
           SUCCEEDED(ID3D11Device_CreateDepthStencilState(device, &depth, &m->depth)) &&
           SUCCEEDED(ID3D11Device_CreateRasterizerState(device, &raster, &m->raster));
}

void motion_close(motion_pass* m)
{
    DROP(m->corner); DROP(m->motion); DROP(m->picture); DROP(m->constants);
    DROP(m->blend); DROP(m->depth); DROP(m->raster);
}

// Everything motion_draw changes. The game uses no class instances, no stream output and no UAVs.
typedef struct {
    ID3D11InputLayout* layout;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    ID3D11VertexShader* vs;
    ID3D11HullShader* hs;
    ID3D11DomainShader* ds;
    ID3D11GeometryShader* gs;
    ID3D11PixelShader* ps;
    ID3D11Buffer *constants, *vs_constants, *stream[4], *indices;
    UINT stride[4], offset[4], index_offset;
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
} saved;

static void save(ID3D11DeviceContext* c, saved* s)
{
    memset(s, 0, sizeof *s);
    ID3D11DeviceContext_IAGetInputLayout(c, &s->layout);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &s->topology);
    ID3D11DeviceContext_VSGetShader(c, &s->vs, NULL, NULL);
    ID3D11DeviceContext_HSGetShader(c, &s->hs, NULL, NULL);
    ID3D11DeviceContext_DSGetShader(c, &s->ds, NULL, NULL);
    ID3D11DeviceContext_GSGetShader(c, &s->gs, NULL, NULL);
    ID3D11DeviceContext_PSGetShader(c, &s->ps, NULL, NULL);
    ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 1, &s->constants);
    ID3D11DeviceContext_VSGetConstantBuffers(c, 0, 1, &s->vs_constants);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 4, s->stream, s->stride, s->offset);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &s->indices, &s->index_format, &s->index_offset);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 2, s->view);
    ID3D11DeviceContext_OMGetRenderTargets(c, TARGETS, s->target, &s->depth_target);
    ID3D11DeviceContext_OMGetBlendState(c, &s->blend, s->factor, &s->mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &s->depth, &s->ref);
    ID3D11DeviceContext_RSGetState(c, &s->raster);
    s->viewports = VIEWPORTS;
    ID3D11DeviceContext_RSGetViewports(c, &s->viewports, s->viewport);
}

static void restore(ID3D11DeviceContext* c, saved* s)
{
    static ID3D11ShaderResourceView* const none[2] = { NULL, NULL };
    int i;
    // First our textures off, then the targets, then the game's textures: Direct3D takes a texture
    // off that is bound for reading and drawing at once.
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, none);
    ID3D11DeviceContext_OMSetRenderTargets(c, TARGETS, s->target, s->depth_target);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, s->view);
    ID3D11DeviceContext_IASetInputLayout(c, s->layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, s->topology);
    ID3D11DeviceContext_VSSetShader(c, s->vs, NULL, 0);
    ID3D11DeviceContext_HSSetShader(c, s->hs, NULL, 0);
    ID3D11DeviceContext_DSSetShader(c, s->ds, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, s->gs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, s->ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &s->constants);
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 1, &s->vs_constants);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 4, s->stream, s->stride, s->offset);
    ID3D11DeviceContext_IASetIndexBuffer(c, s->indices, s->index_format, s->index_offset);
    ID3D11DeviceContext_OMSetBlendState(c, s->blend, s->factor, s->mask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->depth, s->ref);
    ID3D11DeviceContext_RSSetState(c, s->raster);
    ID3D11DeviceContext_RSSetViewports(c, s->viewports, s->viewport);
    DROP(s->layout); DROP(s->vs); DROP(s->hs); DROP(s->ds); DROP(s->gs); DROP(s->ps); DROP(s->constants);
    DROP(s->vs_constants); DROP(s->indices);
    for (i = 0; i < 4; i++) DROP(s->stream[i]);
    DROP(s->view[0]); DROP(s->view[1]); DROP(s->depth_target); DROP(s->blend); DROP(s->depth); DROP(s->raster);
    for (i = 0; i < TARGETS; i++) DROP(s->target[i]);
}

void motion_draw(motion_pass* m, ID3D11DeviceContext* c, ID3D11RenderTargetView* to, ID3D11ShaderResourceView* depth,
                 ID3D11ShaderResourceView* stencil, motion_constants* k, const camera* now, const camera* before, int picture)
{
    static const float one[4] = { 1, 1, 1, 1 };
    saved s;
    ID3D11ShaderResourceView* view[2];
    D3D11_VIEWPORT all = { 0 };
    all.Width = k->size[0]; all.Height = k->size[1]; all.MaxDepth = 1;
    view[0] = depth; view[1] = stencil;
    k->weapon = stencil != NULL;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)m->constants, 0, NULL, k, 0, 0);
    save(c, &s);
    __try {
        ID3D11DeviceContext_OMSetRenderTargets(c, 1, &to, NULL);
        ID3D11DeviceContext_OMSetBlendState(c, m->blend, one, ~0u);
        ID3D11DeviceContext_OMSetDepthStencilState(c, m->depth, 0);
        ID3D11DeviceContext_RSSetState(c, m->raster);
        ID3D11DeviceContext_RSSetViewports(c, 1, &all);
        ID3D11DeviceContext_IASetInputLayout(c, NULL);
        ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(c, m->corner, NULL, 0);
        ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
        ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
        ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
        ID3D11DeviceContext_PSSetShader(c, picture ? m->picture : m->motion, NULL, 0);
        ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &m->constants);
        ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, view);
        ID3D11DeviceContext_Draw(c, 3, 0);
        characters_draw(c, now, before, stencil != NULL, picture);
    }
    __finally { restore(c, &s); }
}
