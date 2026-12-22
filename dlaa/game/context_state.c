#include "context_state.h"
#include <string.h>

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)

void context_save(ID3D11DeviceContext* c, context_state* s)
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
    ID3D11DeviceContext_VSGetConstantBuffers(c, 0, 2, s->vs_constants);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, STREAMS, s->stream, s->stride, s->offset);
    ID3D11DeviceContext_IAGetIndexBuffer(c, &s->indices, &s->index_format, &s->index_offset);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 2, s->view);
    ID3D11DeviceContext_OMGetRenderTargets(c, TARGETS, s->target, &s->depth_target);
    ID3D11DeviceContext_OMGetBlendState(c, &s->blend, s->factor, &s->mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &s->depth, &s->ref);
    ID3D11DeviceContext_RSGetState(c, &s->raster);
    s->viewports = VIEWPORTS;
    ID3D11DeviceContext_RSGetViewports(c, &s->viewports, s->viewport);
}

void context_restore(ID3D11DeviceContext* c, context_state* s)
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
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 2, s->vs_constants);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, STREAMS, s->stream, s->stride, s->offset);
    ID3D11DeviceContext_IASetIndexBuffer(c, s->indices, s->index_format, s->index_offset);
    ID3D11DeviceContext_OMSetBlendState(c, s->blend, s->factor, s->mask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->depth, s->ref);
    ID3D11DeviceContext_RSSetState(c, s->raster);
    ID3D11DeviceContext_RSSetViewports(c, s->viewports, s->viewport);
    DROP(s->layout); DROP(s->vs); DROP(s->hs); DROP(s->ds); DROP(s->gs); DROP(s->ps); DROP(s->constants);
    DROP(s->vs_constants[0]); DROP(s->vs_constants[1]); DROP(s->indices);
    for (i = 0; i < STREAMS; i++) DROP(s->stream[i]);
    DROP(s->view[0]); DROP(s->view[1]); DROP(s->depth_target); DROP(s->blend); DROP(s->depth); DROP(s->raster);
    for (i = 0; i < TARGETS; i++) DROP(s->target[i]);
}
