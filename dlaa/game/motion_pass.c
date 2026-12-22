#include "motion_pass.h"
#include "characters.h"
#include "things.h"
#include "context_state.h"
#include <string.h>
// Made from motion.hlsl by build-game.ps1
#include "motion_corner.h"
#include "motion_motion.h"
#include "motion_picture.h"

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

void motion_draw(motion_pass* m, ID3D11DeviceContext* c, ID3D11RenderTargetView* to, ID3D11ShaderResourceView* depth,
                 ID3D11ShaderResourceView* stencil, motion_constants* k, const camera* now, const camera* before, int picture)
{
    static const float one[4] = { 1, 1, 1, 1 };
    context_state s;
    ID3D11ShaderResourceView* view[2];
    D3D11_VIEWPORT all = { 0 };
    all.Width = k->size[0]; all.Height = k->size[1]; all.MaxDepth = 1;
    view[0] = depth; view[1] = stencil;
    k->weapon = stencil != NULL;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)m->constants, 0, NULL, k, 0, 0);
    context_save(c, &s);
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
        things_draw(c, to, m->corner, depth, now, before, picture);   // last: it changes the targets
    }
    __finally { context_restore(c, &s); }
}
