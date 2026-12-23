// Draws the game's own materials that use the place on the screen, in software, with made-up inputs: with a full-size scene, with
// the scene in the corner, and in the corner with the shader that corner_shader.c makes. The shaders come from
// dlaa\tools\game_shaders.py. All three pictures should be the same; the corner without the change shows how large
// the fault was. What is outside the corner is filled with 1000, so a read past the edge shows.
//
//     dlaa\build-game.ps1 -Materials <folder with .dxbc files>
//
// Those that corner_shader.c does not take are drawn too: they have to be right in the corner as they are. Only a
// shader that does not use the place at all is not drawn, and named.
#include <initguid.h>
#include "corner_shader.h"
#include <d3dcompiler.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FULL_W = 192, FULL_H = 108, SMALL_W = 128, SMALL_H = 72, VALUES = SMALL_W * SMALL_H * 4 };
enum { SCENE, DEPTH, OTHER };
#define LIMIT 0.003              // of the brightness, on average

static ID3D11Device* g_dev;
static ID3D11DeviceContext* g_ctx;
static ID3D11Texture2D *g_target, *g_read;
static ID3D11RenderTargetView* g_view;
static float g_picture[3][VALUES];

static void must(HRESULT h, const char* what) { if (FAILED(h)) { printf("%s: %08lx\n", what, h); exit(2); } }

static float wave(int k, float u, float v) { return 0.5f + 0.4f * sinf(3 * u + k) * cosf(2.5f * v + 0.7f * k); }

static ID3D11ShaderResourceView* texture(int w, int h, int corner, int what, int slices, int cube)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    D3D11_SUBRESOURCE_DATA data[6] = { 0 };
    ID3D11ShaderResourceView* view;
    ID3D11Texture2D* t;
    float* p = (float*)malloc((size_t)w * h * 16);
    int x, y, k;
    if (!p) exit(2);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) for (k = 0; k < 4; k++) {
        float u = (x + 0.5f) / (corner ? SMALL_W : w), v = (y + 0.5f) / (corner ? SMALL_H : h);
        p[(y * w + x) * 4 + k] = corner && (x >= SMALL_W || y >= SMALL_H) ? 1000 : what == DEPTH ? 0.2f + 0.6f * wave(9, u, v) : wave(k, u, v);
    }
    for (k = 0; k < slices; k++) { data[k].pSysMem = p; data[k].SysMemPitch = (UINT)w * 16; }
    d.Width = (UINT)w; d.Height = (UINT)h; d.MipLevels = 1; d.ArraySize = (UINT)slices; d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags = cube ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0;
    must(ID3D11Device_CreateTexture2D(g_dev, &d, data, &t), "texture");
    must(ID3D11Device_CreateShaderResourceView(g_dev, (ID3D11Resource*)t, NULL, &view), "view");
    ID3D11Texture2D_Release(t);
    free(p);
    return view;
}

static ID3D11Buffer* constants(const float* v, UINT size)
{
    D3D11_BUFFER_DESC d = { 0 };
    D3D11_SUBRESOURCE_DATA data = { 0 };
    ID3D11Buffer* b;
    d.ByteWidth = size; d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    data.pSysMem = v;
    must(ID3D11Device_CreateBuffer(g_dev, &d, &data, &b), "constants");
    return b;
}

// Gives every input a place on the screen, in clip coordinates, a little different for each. All stay inside the
// picture, as a thing's own place always is.
static ID3D11VertexShader* vertex_shader(ID3D11ShaderReflection* r)
{
    static char text[16000];
    char body[6000] = "", *t = text, *b = body;
    const char* end = text + sizeof text;
    D3D11_SHADER_DESC d;
    ID3D11VertexShader* v = NULL;
    ID3DBlob *code = NULL, *errors = NULL;
    UINT i, reg = 0;
    r->lpVtbl->GetDesc(r, &d);
    t += sprintf_s(t, end - t, "struct O {");
    for (i = 0; i < d.InputParameters; i++) {
        D3D11_SIGNATURE_PARAMETER_DESC p;
        int n;
        r->lpVtbl->GetInputParameterDesc(r, i, &p);
        if (p.SystemValueType) continue;
        for (; reg < p.Register; reg++) {
            t += sprintf_s(t, end - t, " float4 d%u : PAD%u;", reg, reg);
            b += sprintf_s(b, body + sizeof body - b, " o.d%u = 0;", reg);
        }
        n = p.Mask > 7 ? 4 : p.Mask > 3 ? 3 : p.Mask > 1 ? 2 : 1;
        t += sprintf_s(t, end - t, " float%d i%u : %s%u;", n, i, p.SemanticName, p.SemanticIndex);
        b += sprintf_s(b, body + sizeof body - b, " o.i%u = (a + %u * float4(0.01, 0.02, 0, 0)).%.*s;", i, i, n, "xyzw");
        reg = p.Register + 1;
    }
    sprintf_s(t, end - t, " float4 p : SV_Position; };\nO main(uint n : SV_VertexID) { O o; float2 at = float2(n == 1 ? 3 : -1, n == 2 ? -3 : 1);\n"
              "float4 a = float4(at * 0.85 * 1.3, 0.3, 1.3);%s o.p = float4(at, 0, 1); return o; }", body);
    if (FAILED(D3DCompile(text, strlen(text), NULL, NULL, NULL, "main", "vs_5_0", 0, 0, &code, &errors))) {
        printf("%s\n", errors ? (char*)ID3D10Blob_GetBufferPointer(errors) : "no vertex shader");
        return NULL;
    }
    must(ID3D11Device_CreateVertexShader(g_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &v), "vertex shader");
    ID3D10Blob_Release(code);
    return v;
}

static void draw(ID3D11PixelShader* ps, float* out)
{
    static const float black[4] = { 0 };
    D3D11_MAPPED_SUBRESOURCE m;
    int y;
    ID3D11DeviceContext_ClearRenderTargetView(g_ctx, g_view, black);
    ID3D11DeviceContext_PSSetShader(g_ctx, ps, NULL, 0);
    ID3D11DeviceContext_Draw(g_ctx, 3, 0);
    ID3D11DeviceContext_CopyResource(g_ctx, (ID3D11Resource*)g_read, (ID3D11Resource*)g_target);
    must(ID3D11DeviceContext_Map(g_ctx, (ID3D11Resource*)g_read, 0, D3D11_MAP_READ, 0, &m), "read");
    for (y = 0; y < SMALL_H; y++) memcpy(out + y * SMALL_W * 4, (const char*)m.pData + y * m.RowPitch, SMALL_W * 16);
    ID3D11DeviceContext_Unmap(g_ctx, (ID3D11Resource*)g_read, 0);
}

static double difference(const float* a, const float* b)
{
    double sum = 0;
    int i;
    for (i = 0; i < VALUES; i++) {
        if (!_finite(a[i]) && !_finite(b[i])) continue;
        if (!_finite(a[i]) || !_finite(b[i])) return 1e9;
        sum += fabs(a[i] - b[i]) / (0.05 + fabs(a[i]));
    }
    return sum / VALUES;
}

// Everything that materials read with the scene in the corner, as in corner_shader.c.
static int is_screen(const char* name)
{
    static const char* const k_names[] = { "SceneColorTexture", "SceneDepthTexture", "SceneDepthTextureSmall", "DiffuseLightingTexture", "SpecularLightingTexture",
                                           "MaterialBufferTexture", "LightAttenuationTexture", "LightAttenuationTextureL" };
    int i;
    for (i = 0; i < (int)(sizeof k_names / sizeof *k_names); i++) if (!strcmp(name, k_names[i])) return 1;
    return 0;
}

static int uses_place(ID3D11ShaderReflection* r)
{
    ID3D11ShaderReflectionConstantBuffer* b = r->lpVtbl->GetConstantBufferByName(r, "PSOffsetConstants");
    ID3D11ShaderReflectionVariable* v = b->lpVtbl->GetVariableByName(b, "ScreenPositionScaleBias");
    D3D11_SHADER_VARIABLE_DESC d;
    return SUCCEEDED(v->lpVtbl->GetDesc(v, &d)) && d.uFlags & D3D_SVF_USED;
}

static int is_flat(const float* a)
{
    int i;
    for (i = 4; i < VALUES; i++) if (a[i] != a[i % 4]) return 0;
    return 1;
}

int main(int argc, char** argv)
{
    static unsigned char code[1 << 20];
    ID3D11ShaderResourceView *scene[2], *depth[2], *flat, *cube, *layers;
    ID3D11Buffer *place[2], *all[14];
    ID3D11SamplerState *sampler, *samplers[16];
    ID3D11RasterizerState* raster;
    D3D11_TEXTURE2D_DESC t = { 0 };
    D3D11_VIEWPORT port = { 0, 0, SMALL_W, SMALL_H, 0, 1 };
    D3D11_SAMPLER_DESC sd = { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, { 0 }, 0, D3D11_FLOAT32_MAX };
    D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    static float numbers[4096];
    WIN32_FIND_DATAA f;
    HANDLE find;
    char path[MAX_PATH];
    int i, seen = 0, left = 0, wrong = 0, before = 0, flats = 0;
    double worst = 0;
    if (argc != 2) { printf("give the folder with the .dxbc files\n"); return 2; }
    must(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &g_dev, NULL, &g_ctx), "device");
    t.Width = SMALL_W; t.Height = SMALL_H; t.MipLevels = t.ArraySize = t.SampleDesc.Count = 1;
    t.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; t.BindFlags = D3D11_BIND_RENDER_TARGET;
    must(ID3D11Device_CreateTexture2D(g_dev, &t, NULL, &g_target), "target");
    must(ID3D11Device_CreateRenderTargetView(g_dev, (ID3D11Resource*)g_target, NULL, &g_view), "target");
    t.BindFlags = 0; t.Usage = D3D11_USAGE_STAGING; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    must(ID3D11Device_CreateTexture2D(g_dev, &t, NULL, &g_read), "target");
    for (i = 0; i < 2; i++) {
        // ScreenPositionScaleBias, then MinZ_MaxZRatio
        float s = i ? (float)SMALL_W / FULL_W : 1, v[8] = { 0.5f * s, -0.5f * s, 0.5f * s, 0.5f * s, 0, 1, -0.1f, -0.101f };
        place[i] = constants(v, sizeof v);
        scene[i] = texture(FULL_W, FULL_H, i, SCENE, 1, 0);
        depth[i] = texture(FULL_W, FULL_H, i, DEPTH, 1, 0);
    }
    flat = texture(64, 64, 0, OTHER, 1, 0); cube = texture(32, 32, 0, OTHER, 6, 1); layers = texture(32, 32, 0, OTHER, 4, 0);
    srand(5);
    for (i = 0; i < 4096; i++) numbers[i] = 0.02f + 0.2f * rand() / RAND_MAX;
    all[0] = constants(numbers, sizeof numbers);
    for (i = 1; i < 14; i++) all[i] = all[0];
    must(ID3D11Device_CreateSamplerState(g_dev, &sd, &sampler), "sampler");
    for (i = 0; i < 16; i++) samplers[i] = sampler;
    must(ID3D11Device_CreateRasterizerState(g_dev, &rd, &raster), "raster state");
    ID3D11DeviceContext_PSSetSamplers(g_ctx, 0, 16, samplers);
    ID3D11DeviceContext_RSSetState(g_ctx, raster);
    ID3D11DeviceContext_RSSetViewports(g_ctx, 1, &port);
    ID3D11DeviceContext_OMSetRenderTargets(g_ctx, 1, &g_view, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(g_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    sprintf_s(path, sizeof path, "%s\\*.dxbc", argv[1]);
    find = FindFirstFileA(path, &f);
    if (find == INVALID_HANDLE_VALUE) { printf("no .dxbc files there\n"); return 2; }
    do {
        ID3D11PixelShader *game = NULL, *ours = NULL;
        ID3D11ShaderReflection* r = NULL;
        ID3D11VertexShader* vs;
        D3D11_SHADER_DESC d;
        UINT size, new_size = 0, k;
        void* changed;
        int taken;
        double was, is;
        FILE* file;
        sprintf_s(path, sizeof path, "%s\\%s", argv[1], f.cFileName);
        if (fopen_s(&file, path, "rb")) continue;
        size = (UINT)fread(code, 1, sizeof code, file);
        fclose(file);
        seen++;
        must(D3DReflect(code, size, &IID_ID3D11ShaderReflection, (void**)&r), "reflection");
        if (!uses_place(r)) { printf("not drawn   %s\n", f.cFileName); r->lpVtbl->Release(r); continue; }
        taken = corner_shader_fits(code, size);
        changed = taken ? corner_shader_code(code, size, SMALL_W, SMALL_H, FULL_W, FULL_H, &new_size) : NULL;
        if (taken && !changed) { printf("NOT MADE    %s\n", f.cFileName); wrong++; continue; }
        left += !taken;
        r->lpVtbl->GetDesc(r, &d);
        must(ID3D11Device_CreatePixelShader(g_dev, code, size, NULL, &game), f.cFileName);
        vs = vertex_shader(r);
        if (!vs || (taken && FAILED(ID3D11Device_CreatePixelShader(g_dev, changed, new_size, NULL, &ours)))) { printf("REFUSED     %s\n", f.cFileName); wrong++; continue; }
        ID3D11DeviceContext_VSSetShader(g_ctx, vs, NULL, 0);
        for (i = 0; i < 3; i++) {
            for (k = 0; k < d.BoundResources; k++) {
                D3D11_SHADER_INPUT_BIND_DESC b;
                ID3D11ShaderResourceView* v;
                r->lpVtbl->GetResourceBindingDesc(r, k, &b);
                if (b.Type != D3D_SIT_TEXTURE) continue;
                v = !strncmp(b.Name, "SceneDepthTexture", 17) ? depth[i > 0] : is_screen(b.Name) ? scene[i > 0] :
                    b.Dimension == D3D_SRV_DIMENSION_TEXTURECUBE ? cube : b.Dimension == D3D_SRV_DIMENSION_TEXTURE2DARRAY ? layers : flat;
                ID3D11DeviceContext_PSSetShaderResources(g_ctx, b.BindPoint, 1, &v);
            }
            all[2] = place[i > 0];
            ID3D11DeviceContext_PSSetConstantBuffers(g_ctx, 0, 14, all);
            draw(i == 2 && taken ? ours : game, g_picture[i]);
        }
        was = difference(g_picture[0], g_picture[1]);
        is = difference(g_picture[0], g_picture[2]);
        before += was > LIMIT; wrong += is > LIMIT; flats += is_flat(g_picture[0]);
        if (is > worst) worst = is;
        if (is > LIMIT) printf("%s %s: %.4f, without the change %.4f\n", taken ? "DIFFERS    " : "LEFT, WRONG", f.cFileName, is, was);
        ID3D11PixelShader_Release(game); if (ours) ID3D11PixelShader_Release(ours); ID3D11VertexShader_Release(vs);
        r->lpVtbl->Release(r);
        free(changed);
    } while (FindNextFileA(find, &f));
    FindClose(find);
    printf("%d shaders, %d left alone; %d wrong in the corner without the change, %d with it, largest difference %.4f; %d drew one flat colour and show little\n",
           seen, left, before, wrong, worst, flats);
    return wrong != 0;
}
