// Scenarios for the scene drawn small (game/small_scene.c, camera.c), part of game_standin.c. The
// stand-in does what the game does: it draws with the rectangle that is in the view at that moment, in
// the upper left corner of full-size textures. What is outside the corner is poison.
#pragma once

static struct {
    ID3D11Texture2D *shafts, *read_shafts, *read_depth;
    ID3D11ShaderResourceView* shafts_view;
    game_state tone;
    float *color, *depth;
    int w, h;                    // the corner of this frame
    int restored;                // at the draw of the insert point the view had its whole rectangle
    int whole, broken;           // frames
    float bias_scene, bias_after;   // of the sampler that reaches the game's function
    float bias_cube;                // the same for a cube map, in the scene
    ID3D11ShaderResourceView *cube, *flat;
    int depth_whole;                       // between the insert point and tone mapping
    int no_insert_point, other_function, no_depth, other_matrix;
    game_state distort, lens, shafts_like, ssao_like;              // the game's shaders that apply distortion and read the scene beside its place, as the rifle's lens does
    ID3D11VertexShader* corner_vs;
    game_state rays;                       // the first pass of the light shafts
    int ray, ray_ours;                     // draw with it; the shader was not the game's
    game_state tear;                       // a thing from a tear, with its static
    ID3D11ShaderResourceView* noise;
    unsigned char grain[64 * 64 * 4];
    float jump[4];
    int tears;                             // draw with it, from HINT on translucent ones, that are not open yet
    game_state hint, unstable, unstable2;
    game_state dust;                       // a light shaft with sliding dust
    ID3D11ShaderResourceView *specks, *mist;
    unsigned char speck[2][64 * 64 * 4];   // two sizes of the picture of dust, not alike
    float slide[4];
    int dusty;                             // draw with it
    char* occlusion;                       // the handle of the game's ambient occlusion
    double occlusion_off;                  // how far its places in the view are off
    double occlusion_far;                  // how many pixels away it looks
    double ray_off;                        // how far its direction into the world is off
    int bend, bend_ours;                   // draw with 1: distort, 2: lens, 3: shafts_like, 4: ssao_like; the shader was not the game's
    double moved[2];                       // how far the picture moved, 1 is its whole width or height
    double off;                  // worst difference in the colour, away from the edges
} sm;

static int view_is(const shot* p, int w, int h)
{
    const float *f = (const float*)(p->view + 0x34), *s = (const float*)(p->view + 0x4F0);
    const int* n = (const int*)(p->view + 0x54);
    float x = (float)w / p->e.w / 2, y = (float)h / p->e.h / 2;
    return f[0] == 0 && f[1] == 0 && f[2] == w && f[3] == h && n[0] == 0 && n[1] == 0 && n[2] == w && n[3] == h &&
           p->renderer->width == w && p->renderer->height == h && fabs(s[0] - x) < 1e-6 && fabs(s[1] + y) < 1e-6 &&
           fabs(s[2] - y) < 1e-6 && fabs(s[3] - x) < 1e-6;
}
static int view_is_whole(const shot* p) { return view_is(p, (int)p->e.w, (int)p->e.h) && !memcmp(p->view + 0x4F0, p->source + 0x4F0, 16); }

static float set_texture(ID3D11ShaderResourceView* view)
{
    static UINT state[15];       // 8 bytes, then the description of the sampler
    ID3D11ShaderResourceView* texture[2] = { view, NULL };   // the game's texture starts with its view
    state[2] = 0x55; state[14] = 0x77;
    *(float*)&state[6] = 0.25f;
    GAME(set_texture_t, 0x168)(&g_renderer, NULL, (void*)1, 2, 3, (const char*)&state[2], g_texture.given = texture, 0, -1, -1);
    return g_texture.bias;
}

// What the game's shader does (318c5000c6939479), and a corner for it.
static const char k_distort[] =
    "float4 SceneColorRect; Texture2D AccumulatedDistortionTexture : register(t0); Texture2D SceneColorTexture : register(t1);\n"
    "SamplerState S : register(s0); SamplerState A : register(s1);\n"
    "float4 ps(float2 at : TEXCOORD0) : SV_Target { float4 m = AccumulatedDistortionTexture.Sample(A, at); float2 to = at + (m.xy - m.zw) * float2(0.25, -0.25);\n"
    "  if (any(to < SceneColorRect.xy) || any(to > SceneColorRect.zw)) to = at; return float4(SceneColorTexture.Sample(S, to).rgb, 0); }\n"
    "cbuffer PSOffsetConstants : register(b2) { float4 ScreenPositionScaleBias; float4 MinZ_MaxZRatio; }\n"
    "float4 lens(float2 at : TEXCOORD0) : SV_Target { float4 m = AccumulatedDistortionTexture.Sample(A, at);\n"
    "  float2 clip = at / SceneColorRect.zw * float2(2, -2) + float2(-1, 1); float2 own = clip * ScreenPositionScaleBias.xy + ScreenPositionScaleBias.wz;\n"
    "  return float4(SceneColorTexture.Sample(S, own + m.xy * 0.08).rgb, 0); }\n"
    "float4 shafts_like(float2 at : TEXCOORD0) : SV_Target { return float4(SceneColorTexture.Sample(S, at).rgb, MinZ_MaxZRatio.x); }\n"
    "float4 ssao_like(float2 at : TEXCOORD0) : SV_Target { float4 m = AccumulatedDistortionTexture.Sample(A, at) * 2 - 1;\n"
    "  return float4(SceneColorTexture.Sample(S, at + m.xy * 0.1 + m.zw * 0.02).rgb, 0); }\n"
    "void vs(uint i : SV_VertexID, out float2 at : TEXCOORD0, out float4 p : SV_Position)\n"
    "{ float2 c = float2(i == 1 ? 2 : 0, i == 2 ? 2 : 0); at = c * SceneColorRect.zw; p = float4(c.x * 2 - 1, 1 - c.y * 2, 0, 1); }\n";

static ID3DBlob* distort_code(const char* entry, const char* model)
{
    ID3DBlob* b = NULL;
    if (FAILED(D3DCompile(k_distort, sizeof k_distort - 1, NULL, NULL, NULL, entry, model, 0, 0, &b, NULL))) exit(1);
    return b;
}

// A thing from a tear: the static is a noise by the place on the screen that jumps in every frame. A half of the green
// has no static, as something that glows.
static const char k_tear[] =
    "cbuffer PSOffsetConstants : register(b2) { float4 ScreenPositionScaleBias; float4 MinZ_MaxZRatio; }\n"
    "float4 Jump; Texture2D Noise : register(t0); SamplerState S : register(s0);\n"
    "void vs(uint i : SV_VertexID, out float4 clip : TEXCOORD0, out float4 p : SV_Position) { p = clip = float4(i == 1 ? 0.8 : -0.8, i == 2 ? -0.8 : 0.8, 0.3, 1); }\n"
    "float4 ps(float4 clip : TEXCOORD0) : SV_Target { float2 place = clip.xy / clip.w * ScreenPositionScaleBias.xy + ScreenPositionScaleBias.wz;\n"
    "  float n = (Noise.Sample(S, place * 5 + Jump.xy).g - 0.5) * 2 + 1; return float4(0.5 * n, 0.3 * n + 0.1, 0.2, 1); }\n"
    "float4 hint(float4 clip : TEXCOORD0) : SV_Target { float2 place = clip.xy / clip.w * ScreenPositionScaleBias.xy + ScreenPositionScaleBias.wz;\n"
    "  float n = Noise.Sample(S, place * 5 + Jump.xy).g * 3.5 + 0.5; return float4(0.5 * n, 0.3 * n + 0.1, 0.2, Jump.z); }\n"
    "float4 unstable(float4 clip : TEXCOORD0) : SV_Target { float2 place = clip.xy / clip.w * ScreenPositionScaleBias.xy + ScreenPositionScaleBias.wz;\n"
    "  float n = Noise.Sample(S, place * 5 + Jump.xy).g * 3.5 + 0.5; return float4(0.5 * n, 0.3 * n + 0.1, 0.2, Jump.z * min(n, 1)); }\n"
    "float4 unstable2(float4 clip : TEXCOORD0) : SV_Target { float2 place = clip.xy / clip.w * ScreenPositionScaleBias.xy + ScreenPositionScaleBias.wz;\n"
    "  float n = (Noise.Sample(S, place * 5 + Jump.xy).g - 0.5) * 2 + 1; return float4(0.5 * n, 0.3 * n + 0.1, 0.2, Jump.z * min(n, 1)); }\n";
enum { TEAR = 1, HINT, HINTS, UNSTABLE, UNSTABLE2 };       // HINTS: two on top of each other; UNSTABLE: with static in the alpha too, in both forms
#define HINT_ALPHA 0.6f
#define HINT_UNDER 0.25f

static ID3DBlob* tear_code(const char* entry, const char* model)
{
    ID3DBlob* b = NULL;
    if (FAILED(D3DCompile(k_tear, sizeof k_tear - 1, NULL, NULL, NULL, entry, model, 0, 0, &b, NULL))) exit(1);
    return b;
}

// A light shaft: a mist, and two layers of dust that slide. It fades in front of what is there by reading the depth.
static const char k_dust[] =
    "cbuffer PSOffsetConstants : register(b2) { float4 ScreenPositionScaleBias; float4 MinZ_MaxZRatio; }\n"
    "float4 Jitter; float4 Tiles; float4 Slide; float4 Strong; float4 Color;\n"
    "Texture2D Dust : register(t0); Texture2D Mist : register(t1); Texture2D SceneDepthTexture : register(t2); SamplerState S : register(s0); SamplerState P : register(s1);\n"
    "void vs(uint i : SV_VertexID, out float2 at : TEXCOORD0, out float4 clip : TEXCOORD1, out float4 p : SV_Position)\n"
    "{ float2 c = float2(i == 1 ? 2 : 0, i == 2 ? 2 : 0); at = c; p = clip = float4(c.x * 2 - 1 + Jitter.x, 1 - c.y * 2 + Jitter.y, 0.3, 1); }\n"
    "float4 ps(float2 at : TEXCOORD0, float4 clip : TEXCOORD1) : SV_Target {\n"
    "  float3 c = (Dust.Sample(S, at * Tiles.xy + Slide.xy).rgb + Dust.Sample(S, at * Tiles.zw + Slide.zw).rgb) * Strong.z;\n"
    "  c = Mist.Sample(S, at).x * Mist.Sample(S, at * 0.5).w + c; c *= Color.rgb;\n"
    "  float d = SceneDepthTexture.SampleLevel(P, clip.xy / clip.w * ScreenPositionScaleBias.xy + ScreenPositionScaleBias.wz, 0).r;\n"
    "  return float4(c * saturate((d - clip.z) / 0.01), 0); }\n";
static const float k_tiles[4] = { 20.9f, 11.75f, 19.0f, 10.7f }, k_dust_color[4] = { 0.1f, 0.08f, 0.06f, 0 };   // 1.6 to 1.7 specks a pixel: the smaller picture
#define DUST_STRONG 3.0f
#define DUST_UNDER 0.125f        // the picture before the shaft
#define DUST_MIST (128 / 255.0 * 128 / 255.0)

static ID3DBlob* dust_code(const char* entry, const char* model)
{
    ID3DBlob* b = NULL;
    if (FAILED(D3DCompile(k_dust, sizeof k_dust - 1, NULL, NULL, NULL, entry, model, 0, 0, &b, NULL))) exit(1);
    return b;
}

static ID3D11ShaderResourceView* picture_of(ID3D11Device* dev, UINT w, UINT h, UINT mips, DXGI_FORMAT format, const D3D11_SUBRESOURCE_DATA* data)
{
    D3D11_TEXTURE2D_DESC d = { w, h, mips, 1, format, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    ID3D11ShaderResourceView* v = NULL;
    ID3D11Texture2D* t;
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, data, &t)) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource*)t, NULL, &v))) exit(1);
    ID3D11Texture2D_Release(t);
    return v;
}

static void dust_open(scene* s)
{
    static const unsigned char grey[4] = { 128, 128, 128, 128 };
    D3D11_SUBRESOURCE_DATA specks[2] = { { sm.speck[0], 64 * 4, 0 }, { sm.speck[1], 32 * 4, 0 } }, mist = { grey, 4, 0 };
    ID3DBlob *v = dust_code("vs", "vs_5_0"), *p = dust_code("ps", "ps_5_0");
    int i;
    srand(7);
    for (i = 0; i < (int)sizeof sm.speck; i++) ((unsigned char*)sm.speck)[i] = rand() % 5 ? 0 : (unsigned char)(rand() >> 4);
    sm.specks = picture_of(s->dev, 64, 64, 2, DXGI_FORMAT_R8G8B8A8_UNORM, specks);
    sm.mist = picture_of(s->dev, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, &mist);
    sm.dust.vs = *(ID3D11VertexShader**)make_shader(0x24, CODE(v));
    sm.dust.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(p)) - 4);
    ID3D10Blob_Release(v); ID3D10Blob_Release(p);
}

// What the next draws of the stand-in need as it was.
typedef struct { ID3D11Buffer *vs[3], *ps[3]; ID3D11ShaderResourceView* view[3]; ID3D11SamplerState* sampler[2]; ID3D11DepthStencilState* state; ID3D11BlendState* blend; float factor[4]; UINT mask, ref, n; D3D11_VIEWPORT port; } context_kept;

static void keep_context(ID3D11DeviceContext* c, context_kept* k)
{
    k->n = 1;
    ID3D11DeviceContext_VSGetConstantBuffers(c, 0, 3, k->vs); ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 3, k->ps);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 3, k->view); ID3D11DeviceContext_PSGetSamplers(c, 0, 2, k->sampler);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &k->state, &k->ref); ID3D11DeviceContext_OMGetBlendState(c, &k->blend, k->factor, &k->mask);
    ID3D11DeviceContext_RSGetViewports(c, &k->n, &k->port);
}

static void give_context_back(ID3D11DeviceContext* c, context_kept* k)
{
    int i;
    ID3D11DeviceContext_VSSetConstantBuffers(c, 0, 3, k->vs); ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 3, k->ps);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 3, k->view); ID3D11DeviceContext_PSSetSamplers(c, 0, 2, k->sampler);
    ID3D11DeviceContext_OMSetDepthStencilState(c, k->state, k->ref); ID3D11DeviceContext_OMSetBlendState(c, k->blend, k->factor, k->mask);
    if (k->n) ID3D11DeviceContext_RSSetViewports(c, 1, &k->port);
    for (i = 0; i < 3; i++) { DROP(k->vs[i]); DROP(k->ps[i]); DROP(k->view[i]); }
    DROP(k->sampler[0]); DROP(k->sampler[1]); DROP(k->state); DROP(k->blend);
}

// Something stands before the left half of the shaft.
static void dust(scene* s, int w, int h)
{
    D3D11_SAMPLER_DESC sd = { D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, 0, 1, D3D11_COMPARISON_NEVER, { 0 }, 0, D3D11_FLOAT32_MAX };
    D3D11_DEPTH_STENCIL_DESC zd = { TRUE, D3D11_DEPTH_WRITE_MASK_ZERO, D3D11_COMPARISON_LESS_EQUAL };
    D3D11_BLEND_DESC bd = { 0 };
    D3D11_VIEWPORT all = { 0, 0, (float)w, (float)h, 0, 1 };
    const float under[4] = { DUST_UNDER, DUST_UNDER, DUST_UNDER, 1 };
    float place[8] = { 0 }, own[20] = { 0 }, *depth = (float*)malloc((size_t)s->w * s->h * 4);
    D3D11_SUBRESOURCE_DATA data = { depth, s->w * 4, 0 };
    ID3D11RenderTargetView* target;
    ID3D11Buffer* b[3] = { NULL, NULL, NULL };
    ID3D11ShaderResourceView* view[3];
    ID3D11SamplerState* sampler[2];
    ID3D11DepthStencilState* state;
    ID3D11BlendState* blend;
    static context_kept kept;
    int x, y, i;
    for (y = 0; y < (int)s->h; y++) for (x = 0; x < (int)s->w; x++) depth[y * s->w + x] = x >= w / 2 && x < w && y < h ? 0.9f : 0.2f;
    place[0] = place[3] = (float)w / s->w / 2; place[1] = -(float)h / s->h / 2; place[2] = (float)h / s->h / 2;
    for (i = 0; i < 4; i++) sm.slide[i] = (rand() % 1000) / 1000.0f;
    own[0] = (float)(2 * cam.now->jitter[0] / w); own[1] = (float)(-2 * cam.now->jitter[1] / h);
    memcpy(own + 4, k_tiles, 16); memcpy(own + 8, sm.slide, 16); own[14] = DUST_STRONG; memcpy(own + 16, k_dust_color, 16);
    b[0] = buffer(s, 80, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, own);
    b[2] = buffer(s, 32, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, place);
    view[0] = sm.specks; view[1] = sm.mist; view[2] = picture_of(s->dev, s->w, s->h, 1, DXGI_FORMAT_R32_FLOAT, &data);
    free(depth);
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bd.RenderTarget[0].RenderTargetWriteMask = 15;
    if (FAILED(ID3D11Device_CreateSamplerState(s->dev, &sd, &sampler[1]))) exit(1);
    sd.MipLODBias = (float)(log((double)w / s->w) / log(2.0));          // what the plugin gives the textures of a small scene
    if (FAILED(ID3D11Device_CreateSamplerState(s->dev, &sd, &sampler[0])) || FAILED(ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)s->hdrCopy, NULL, &target)) ||
        FAILED(ID3D11Device_CreateDepthStencilState(s->dev, &zd, &state)) || FAILED(ID3D11Device_CreateBlendState(s->dev, &bd, &blend))) exit(1);
    keep_context(s->ctx, &kept);
    ID3D11DeviceContext_ClearRenderTargetView(s->ctx, target, under);
    ID3D11DeviceContext_ClearDepthStencilView(s->ctx, s->dsv, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &target, s->dsv);
    ID3D11DeviceContext_OMSetDepthStencilState(s->ctx, state, 0);
    ID3D11DeviceContext_OMSetBlendState(s->ctx, blend, NULL, ~0u);
    ID3D11DeviceContext_RSSetViewports(s->ctx, 1, &all);
    ID3D11DeviceContext_VSSetConstantBuffers(s->ctx, 0, 3, b);
    ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 0, 3, b);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 3, view);
    ID3D11DeviceContext_PSSetSamplers(s->ctx, 0, 2, sampler);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&sm.dust + 8);
    look(s->ctx, &g_before);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    look(s->ctx, &g_seen);
    if (memcmp(&g_before, &g_seen, sizeof g_before)) rt.same_state = 0;
    give_context_back(s->ctx, &kept);
    DROP(b[0]); DROP(b[2]); DROP(view[2]); DROP(sampler[0]); DROP(sampler[1]); DROP(state); DROP(blend); DROP(target);
}

static void tear(scene* s, int w, int h)
{
    static const D3D11_SAMPLER_DESC sd = { D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, 0, 1, D3D11_COMPARISON_NEVER, { 0 }, 0, D3D11_FLOAT32_MAX };
    float place[8] = { 0 };
    D3D11_VIEWPORT all = { 0, 0, (float)w, (float)h, 0, 1 }, old[1];
    ID3D11RenderTargetView* target;
    ID3D11Buffer *b[3] = { NULL, NULL, NULL }, *old_b[3];
    ID3D11ShaderResourceView* old_view;
    ID3D11SamplerState *sampler, *old_sampler;
    ID3D11DepthStencilState *old_state, *state = NULL;
    ID3D11BlendState *blend = NULL, *old_blend;
    float factor[4];
    UINT ref, mask, n = 1;
    place[0] = place[3] = (float)w / s->w / 2; place[1] = -(float)h / s->h / 2; place[2] = (float)h / s->h / 2;
    sm.jump[0] = (rand() % 64) / 64.0f; sm.jump[1] = (rand() % 64) / 64.0f; sm.jump[2] = HINT_ALPHA;
    b[0] = buffer(s, 16, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, sm.jump);
    b[2] = buffer(s, 32, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, place);
    if (FAILED(ID3D11Device_CreateSamplerState(s->dev, &sd, &sampler)) || FAILED(ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)s->hdrCopy, NULL, &target))) exit(1);
    ID3D11DeviceContext_RSGetViewports(s->ctx, &n, old);
    ID3D11DeviceContext_PSGetConstantBuffers(s->ctx, 0, 3, old_b);
    ID3D11DeviceContext_PSGetShaderResources(s->ctx, 0, 1, &old_view);
    ID3D11DeviceContext_PSGetSamplers(s->ctx, 0, 1, &old_sampler);
    ID3D11DeviceContext_OMGetDepthStencilState(s->ctx, &old_state, &ref);
    ID3D11DeviceContext_ClearDepthStencilView(s->ctx, s->dsv, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &target, s->dsv);
    ID3D11DeviceContext_OMSetDepthStencilState(s->ctx, s->zWrite, 0);
    ID3D11DeviceContext_OMGetBlendState(s->ctx, &old_blend, factor, &mask);
    if (sm.tears >= HINT) {                    // mixed with what is there, and without a depth of its own
        static const D3D11_DEPTH_STENCIL_DESC zd = { TRUE, D3D11_DEPTH_WRITE_MASK_ZERO, D3D11_COMPARISON_LESS_EQUAL };
        const float under[4] = { HINT_UNDER, HINT_UNDER, HINT_UNDER, 1 };
        D3D11_BLEND_DESC bd = { 0 };
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO; bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bd.RenderTarget[0].RenderTargetWriteMask = 15;
        if (FAILED(ID3D11Device_CreateDepthStencilState(s->dev, &zd, &state)) || FAILED(ID3D11Device_CreateBlendState(s->dev, &bd, &blend))) exit(1);
        ID3D11DeviceContext_ClearRenderTargetView(s->ctx, target, under);
        ID3D11DeviceContext_OMSetDepthStencilState(s->ctx, state, 0);
        ID3D11DeviceContext_OMSetBlendState(s->ctx, blend, NULL, ~0u);
    }
    ID3D11DeviceContext_RSSetViewports(s->ctx, 1, &all);
    ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 0, 3, b);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 1, &sm.noise);
    ID3D11DeviceContext_PSSetSamplers(s->ctx, 0, 1, &sampler);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)(sm.tears == UNSTABLE2 ? &sm.unstable2 : sm.tears == UNSTABLE ? &sm.unstable : sm.tears >= HINT ? &sm.hint : &sm.tear) + 8);
    look(s->ctx, &g_before);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    if (sm.tears == HINTS) GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    look(s->ctx, &g_seen);
    if (memcmp(&g_before, &g_seen, sizeof g_before)) rt.same_state = 0;
    ID3D11DeviceContext_OMSetDepthStencilState(s->ctx, old_state, ref);
    ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 0, 3, old_b);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 1, &old_view);
    ID3D11DeviceContext_PSSetSamplers(s->ctx, 0, 1, &old_sampler);
    if (n) ID3D11DeviceContext_RSSetViewports(s->ctx, n, old);
    DROP(b[0]); DROP(b[2]); DROP(old_b[0]); DROP(old_b[1]); DROP(old_b[2]); DROP(old_view); DROP(old_sampler); DROP(old_state); DROP(sampler); DROP(target);
    ID3D11DeviceContext_OMSetBlendState(s->ctx, old_blend, factor, mask);
    DROP(old_blend); DROP(state); DROP(blend);
}

// The game's ambient occlusion works out where a pixel is in the view with place * 2 - 1, and looks some pixels away: 6 * a sine.
static const char k_occlusion[] =
    "cbuffer C : register(b0) { float4 Size; }; RWTexture2D<float4> To : register(u0);\n"
    "[numthreads(32, 32, 1)] void cs(uint2 id : SV_DispatchThreadID) { To[id] = float4((id + 0.5) * Size.zw * 2 - 1, sin(Size.x * Size.z * 1.5707963) * 6, 1); }\n";

static ID3DBlob* occlusion_code(void)
{
    ID3DBlob* b = NULL;
    if (FAILED(D3DCompile(k_occlusion, sizeof k_occlusion - 1, NULL, NULL, NULL, "cs", "cs_5_0", 0, 0, &b, NULL))) exit(1);
    return b;
}

static void occlude(scene* s, int w, int h)
{
    float size[4];
    D3D11_TEXTURE2D_DESC d = { 0 };
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11UnorderedAccessView *view, *none = NULL;
    ID3D11Texture2D* to;
    ID3D11Buffer *b, *no_buffer = NULL;
    int i;
    size[0] = (float)s->w; size[1] = (float)s->h; size[2] = 1 / size[0]; size[3] = 1 / size[1];
    b = buffer(s, sizeof size, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, size);
    d.Width = s->w; d.Height = s->h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &to)) || FAILED(ID3D11Device_CreateUnorderedAccessView(s->dev, (ID3D11Resource*)to, NULL, &view))) exit(1);
    ID3D11DeviceContext_CSSetConstantBuffers(s->ctx, 0, 1, &b);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(s->ctx, 0, 1, &view, NULL);
    GAME(dispatch_t, 0x044)(&g_renderer, NULL, sm.occlusion, (s->w + 31) / 32, (s->h + 31) / 32, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(s->ctx, 0, 1, &none, NULL);
    ID3D11DeviceContext_CSSetConstantBuffers(s->ctx, 0, 1, &no_buffer);
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)to);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    sm.occlusion_off = 0;
    for (i = 1; i < 8; i++) {
        int px = w * i / 8, py = h * (8 - i) / 8;
        const unsigned short* c = (const unsigned short*)((const char*)m.pData + py * m.RowPitch) + px * 4;
        sm.occlusion_off = max(sm.occlusion_off, fabs(from_half(c[0]) - (2 * (px + 0.5) / w - 1)));
        sm.occlusion_far = from_half(c[2]);
        sm.occlusion_off = max(sm.occlusion_off, fabs(from_half(c[1]) - (2 * (py + 0.5) / h - 1)));
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    DROP(b); DROP(view); DROP(to);
}

// The light shafts: a quad over the scene's part of a target, and the place in the world from that.
static const char k_rays[] =
    "float4 AlongX, AlongY, Middle;\n"
    "void vs(float2 at : POSITION, float2 uv : TEXCOORD0, out float2 to : TEXCOORD0, out float4 d : TEXCOORD1, out float4 p : SV_Position)\n"
    "{ to = uv; d = AlongX * at.x + AlongY * at.y + Middle; p = float4(at, 0, 1); }\n"
    "float4 ps(float2 uv : TEXCOORD0, float4 d : TEXCOORD1) : SV_Target { return float4(d.xyz, uv.x); }\n";

static ID3DBlob* rays_code(const char* entry, const char* model)
{
    ID3DBlob* b = NULL;
    if (FAILED(D3DCompile(k_rays, sizeof k_rays - 1, NULL, NULL, NULL, entry, model, 0, 0, &b, NULL))) exit(1);
    return b;
}

// The direction has to be 2x - 1, 1 - 2y and 3 of the place in the scene.
static void rays(scene* s, int w, int h)
{
    static const float into[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 3, 0 };
    float x = 2.0f * w / s->w - 1, y = 1 - 2.0f * h / s->h, u = (float)w / s->w, v = (float)h / s->h;
    float quad[4][6] = { { -1, 1, 0, 1, 0, 0 }, { 0 }, { 0 }, { 0 } };
    D3D11_TEXTURE2D_DESC d = { 0 };
    D3D11_VIEWPORT all = { 0, 0, (float)s->w, (float)s->h, 0, 1 }, old[1];
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Buffer *b, *q, *old_vs, *old_vb;
    ID3D11Texture2D* to;
    ID3D11RenderTargetView* target;
    ID3D11VertexShader* bound;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    UINT n = 1, stride = 24, zero = 0, old_stride, old_offset;
    int i;
    quad[1][0] = x; quad[1][1] = 1; quad[1][3] = 1; quad[1][4] = u;
    quad[2][0] = -1; quad[2][1] = y; quad[2][3] = 1; quad[2][5] = v;
    quad[3][0] = x; quad[3][1] = y; quad[3][3] = 1; quad[3][4] = u; quad[3][5] = v;
    b = buffer(s, sizeof into, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, into);
    q = buffer(s, sizeof quad, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, quad);
    d.Width = s->w; d.Height = s->h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &to)) || FAILED(ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)to, NULL, &target))) exit(1);
    ID3D11DeviceContext_RSGetViewports(s->ctx, &n, old);
    ID3D11DeviceContext_VSGetConstantBuffers(s->ctx, 0, 1, &old_vs);
    ID3D11DeviceContext_IAGetVertexBuffers(s->ctx, 0, 1, &old_vb, &old_stride, &old_offset);
    ID3D11DeviceContext_IAGetPrimitiveTopology(s->ctx, &topology);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&sm.rays + 8);
    ID3D11DeviceContext_VSGetShader(s->ctx, &bound, NULL, NULL);
    sm.ray_ours = bound != sm.rays.vs;
    DROP(bound);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &target, NULL);
    ID3D11DeviceContext_RSSetViewports(s->ctx, 1, &all);
    ID3D11DeviceContext_VSSetConstantBuffers(s->ctx, 0, 1, &b);
    ID3D11DeviceContext_IASetVertexBuffers(s->ctx, 0, 1, &q, &stride, &zero);
    ID3D11DeviceContext_IASetPrimitiveTopology(s->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_Draw(s->ctx, 4, 0);
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)to);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    sm.ray_off = 0;
    for (i = 1; i < 8; i++) {
        int px = w * i / 8, py = h * (8 - i) / 8;
        const unsigned short* c = (const unsigned short*)((const char*)m.pData + py * m.RowPitch) + px * 4;
        sm.ray_off = max(sm.ray_off, fabs(from_half(c[0]) - (2 * (px + 0.5) / w - 1)));
        sm.ray_off = max(sm.ray_off, fabs(from_half(c[1]) - (1 - 2 * (py + 0.5) / h)));
        sm.ray_off = max(sm.ray_off, fabs(from_half(c[2]) - 3) + fabs(from_half(c[3]) - (px + 0.5) / s->w));
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s->ctx, 0, 1, &old_vs);
    ID3D11DeviceContext_IASetVertexBuffers(s->ctx, 0, 1, &old_vb, &old_stride, &old_offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(s->ctx, topology);
    if (n) ID3D11DeviceContext_RSSetViewports(s->ctx, n, old);
    DROP(old_vs); DROP(old_vb); DROP(b); DROP(q); DROP(to); DROP(target);
}

// Everything is moved by 0.4 to the right and 0.2 up, as the game writes it: a tenth and a twentieth of the picture.
static void bend(scene* s, int w, int h)
{
    static const D3D11_SAMPLER_DESC sd = { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, { 0 }, 0, D3D11_FLOAT32_MAX };
    D3D11_TEXTURE2D_DESC d = { 1, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    static const unsigned char move[4] = { 102, 51, 0, 0 };
    D3D11_SUBRESOURCE_DATA data = { move, 4, 4 };
    float rect[4] = { 0 }, place[8] = { 0 };
    D3D11_VIEWPORT all = { 0, 0, (float)w, (float)h, 0, 1 }, old[1];
    ID3D11Texture2D *moves, *to;
    ID3D11ShaderResourceView *view[2], *none[2] = { NULL, NULL }, *old_view[2];
    ID3D11RenderTargetView* target;
    ID3D11SamplerState *sampler, *two[2], *old_sampler[2];
    ID3D11Buffer *b, *b2, *old_ps, *old_vs, *old_place;
    ID3D11PixelShader* ps;
    D3D11_MAPPED_SUBRESOURCE m;
    UINT n = 1;
    game_state* use = sm.bend == 4 ? &sm.ssao_like : sm.bend == 3 ? &sm.shafts_like : sm.bend == 2 ? &sm.lens : &sm.distort;
    const unsigned short* c;
    rect[2] = (float)w / s->w; rect[3] = (float)h / s->h;
    b = buffer(s, 16, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, rect);
    place[0] = place[3] = rect[2] / 2; place[1] = -rect[3] / 2; place[2] = rect[3] / 2;   // ScreenPositionScaleBias
    b2 = buffer(s, 32, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_IMMUTABLE, place);
    if (FAILED(ID3D11Device_CreateTexture2D(s->dev, &d, &data, &moves)) || FAILED(ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)moves, NULL, &view[0]))) exit(1);
    d.Width = s->w; d.Height = s->h; d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &to)) || FAILED(ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)to, NULL, &target)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)s->hdrCopy, NULL, &view[1])) || FAILED(ID3D11Device_CreateSamplerState(s->dev, &sd, &sampler))) exit(1);
    two[0] = two[1] = sampler;
    ID3D11DeviceContext_RSGetViewports(s->ctx, &n, old);
    ID3D11DeviceContext_PSGetConstantBuffers(s->ctx, 0, 1, &old_ps); ID3D11DeviceContext_PSGetConstantBuffers(s->ctx, 2, 1, &old_place); ID3D11DeviceContext_VSGetConstantBuffers(s->ctx, 0, 1, &old_vs);
    ID3D11DeviceContext_PSGetShaderResources(s->ctx, 0, 2, old_view); ID3D11DeviceContext_PSGetSamplers(s->ctx, 0, 2, old_sampler);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)use + 8);
    ID3D11DeviceContext_PSGetShader(s->ctx, &ps, NULL, NULL);
    sm.bend_ours = ps != use->ps;
    DROP(ps);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &target, NULL);
    ID3D11DeviceContext_RSSetViewports(s->ctx, 1, &all);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 2, view); ID3D11DeviceContext_PSSetSamplers(s->ctx, 0, 2, two);
    ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 0, 1, &b); ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 2, 1, &b2); ID3D11DeviceContext_VSSetConstantBuffers(s->ctx, 0, 1, &b);
    ID3D11DeviceContext_Draw(s->ctx, 3, 0);
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)to);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    c = (const unsigned short*)((const char*)m.pData + h / 2 * m.RowPitch) + w / 2 * 4;
    sm.moved[0] = from_half(c[0]) - (w / 2 + 0.5 - cam.now->jitter[0]) / w;
    sm.moved[1] = from_half(c[1]) - (h / 2 + 0.5 - cam.now->jitter[1]) / h;
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 2, none);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 2, old_view); ID3D11DeviceContext_PSSetSamplers(s->ctx, 0, 2, old_sampler);
    ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 0, 1, &old_ps); ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 2, 1, &old_place); ID3D11DeviceContext_VSSetConstantBuffers(s->ctx, 0, 1, &old_vs);
    if (n) ID3D11DeviceContext_RSSetViewports(s->ctx, n, old);
    DROP(old_view[0]); DROP(old_view[1]); DROP(old_sampler[0]); DROP(old_sampler[1]); DROP(old_ps); DROP(old_vs);
    DROP(moves); DROP(view[0]); DROP(view[1]); DROP(to); DROP(target); DROP(sampler); DROP(b); DROP(b2); DROP(old_place);
}

// The picture: red grows to the right, green down. The depth says which pixel it is.
static void small_draw(scene* s)
{
    const int* n = (const int*)(cam.now->view + 0x5C);
    double jx = cam.now->jitter[0], jy = cam.now->jitter[1];
    int x, y, w = n[0], h = n[1], W = (int)s->w;
    sm.w = w; sm.h = h;
    for (y = 0; y < (int)s->h; y++) for (x = 0; x < W; x++) {
        unsigned short* c = rt.pixels + (y * W + x) * 4;
        int in = x < w && y < h;
        double u = (x + 0.5 - jx) / w, v = (y + 0.5 - jy) / h;
        c[0] = to_half(in ? (float)u : 1000); c[1] = to_half(in ? (float)v : 1000);
        c[2] = to_half(in ? (float)(u * v) : 1000); c[3] = to_half(1);
        sm.depth[y * W + x] = in ? (float)(y * w + x) / (w * h) : 7;
    }
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->hdrCopy, 0, NULL, rt.pixels, s->w * 8, 0);
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)rt.depth, 0, NULL, sm.depth, s->w * 4, 0);
    {
        // Light shafts, a quarter of it.
        int qw = W / 4, qh = (int)s->h / 4, cw = w / 4, ch = h / 4;
        unsigned short* q = (unsigned short*)malloc((size_t)qw * qh * 8);
        for (y = 0; y < qh; y++) for (x = 0; x < qw; x++) {
            int in = x < cw && y < ch;
            q[(y * qw + x) * 4] = (unsigned short)(in ? 20000 + 20000 * (x + 0.5) / cw : 65535);
            q[(y * qw + x) * 4 + 1] = (unsigned short)(in ? 20000 + 20000 * (y + 0.5) / ch : 65535);
            q[(y * qw + x) * 4 + 2] = q[(y * qw + x) * 4 + 3] = 9;
        }
        ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)sm.shafts, 0, NULL, q, (UINT)qw * 8, 0);
        free(q);
    }
    if (sm.other_matrix) *(float*)(cam.now->view + 0x1B0) += 1;
    bind_view(cam.now->view);
    sm.bias_scene = set_texture(sm.flat);
    sm.bias_cube = set_texture(sm.cube);
    g_texture.wrong += set_texture(NULL) != sm.bias_scene;
    if (sm.bend) bend(s, w, h);
    if (sm.ray) { rays(s, w, h); occlude(s, w, h); }
    if (sm.tears) tear(s, w, h);
    if (sm.dusty) dust(s, w, h);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &s->hdr, s->dsv);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&rt.other + 8);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);
}

static void small_seen(void) { sm.restored = view_is_whole(cam.now); }

static int depth_whole(scene* s)
{
    D3D11_MAPPED_SUBRESOURCE m;
    int x, y, wrong = 0;
    double sx = (double)sm.w / s->w, sy = (double)sm.h / s->h;
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)sm.read_depth, (ID3D11Resource*)rt.depth);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)sm.read_depth, 0, D3D11_MAP_READ, 0, &m))) return 0;
    for (y = 0; y < (int)s->h; y++) for (x = 0; x < (int)s->w; x++) {
        double at = ((const float*)((const char*)m.pData + y * m.RowPitch))[x] * sm.w * sm.h;
        int id = (int)(at + 0.5), gx = id % sm.w, gy = id / sm.w;
        double px = max(0.5, min(sm.w - 0.5, (x + 0.5) * sx + cam.now->jitter[0])), py = max(0.5, min(sm.h - 0.5, (y + 0.5) * sy + cam.now->jitter[1]));
        // A real depth of one pixel, never a mix, and the pixel that is there. The number itself is up to 0.03 off.
        wrong += fabs(at - id) > 0.05 || fabs(gx + 0.5 - px) > 0.502 || fabs(gy + 0.5 - py) > 0.502;
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)sm.read_depth, 0);
    return !wrong;
}

// After tone mapping the depth has to be as the game drew it, for a mod that knows the small rectangle.
static int depth_small_again(scene* s)
{
    D3D11_MAPPED_SUBRESOURCE m;
    int y, wrong = 0;
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)sm.read_depth, (ID3D11Resource*)rt.depth);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)sm.read_depth, 0, D3D11_MAP_READ, 0, &m))) return 0;
    for (y = 0; y < sm.h; y++) wrong += memcmp((const char*)m.pData + y * m.RowPitch, sm.depth + (size_t)y * s->w, (size_t)sm.w * 4) != 0;
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)sm.read_depth, 0);
    return !wrong;
}

static int color_whole(scene* s)
{
    D3D11_MAPPED_SUBRESOURCE m;
    int x, y, W = (int)s->w, H = (int)s->h;
    double edge = 0, off = 0;
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)s->hdrCopy);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) return 0;
    for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
        const unsigned short* c = (const unsigned short*)((const char*)m.pData + y * m.RowPitch) + x * 4;
        double want[3], d;
        int i;
        want[0] = (x + 0.5) / W; want[1] = (y + 0.5) / H; want[2] = want[0] * want[1];
        for (i = 0; i < 3; i++) {
            d = fabs(from_half(c[i]) - want[i]);
            edge = max(edge, d);
            // The rounding of 16-bit floats, going in and coming out, grows with the value.
            if (x > 3 && y > 3 && x < W - 4 && y < H - 4) off = max(off, d - want[i] / 500);
        }
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    sm.off = max(sm.off, off);
    // At the edge at most a pixel of the corner is missing. A full-size picture keeps its jitter here.
    return off < (sm.w == W ? 0.0002 + 0.5 / H : 0.0002) && edge < 1.0 / sm.h;
}

static int shafts_whole(scene* s)
{
    D3D11_MAPPED_SUBRESOURCE m;
    int x, y, W = (int)s->w / 4, H = (int)s->h / 4;
    double worst = 0;
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)sm.read_shafts, (ID3D11Resource*)sm.shafts);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)sm.read_shafts, 0, D3D11_MAP_READ, 0, &m))) return 0;
    for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
        const unsigned short* c = (const unsigned short*)((const char*)m.pData + y * m.RowPitch) + x * 4;
        worst = max(worst, max(fabs(c[0] - 20000 - 20000 * (x + 0.5) / W), fabs(c[1] - 20000 - 20000 * (y + 0.5) / H)));
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)sm.read_shafts, 0);
    return worst < 200;          // half a pixel at the edge
}

// The insert point, and later tone mapping, which reads the light shafts.
static __declspec(noinline) void small_part(scene* s)
{
    ID3D11ShaderResourceView *none = NULL, *depth = rt.view[1];
    volatile uintptr_t return_to[8] = { 0 };
    if (sm.other_function) return_to[3] = (uintptr_t)game_at(0x2EF379);
    if (sm.no_insert_point) { small_draw(s); return; }
    if (sm.no_depth) rt.view[1] = rt.view[0];
    rt_part(s);
    rt.view[1] = depth;
    sm.bias_after = set_texture(sm.flat);
    sm.depth_whole = depth_whole(s);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 4, 1, &sm.shafts_view);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&sm.tone + 8);
    look(s->ctx, &g_before);
    g_atDraw = at_draw;
    rt.seen = NULL;
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    rt.seen = small_seen;
    g_atDraw = NULL;
    if (memcmp(&g_before, &g_seen, sizeof g_before)) rt.same_state = 0;
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 4, 1, &none);
    if (return_to[3] == 1) printf(" ");
}

// Returns what is on the back buffer: the HUD's part, which has nothing to do with the scene here.
static UINT small_frame(scene* s, shot* p)
{
    UINT hud, n;
    int good;
    cam.now = p;
    sm.restored = sm.depth_whole = 0;
    frame(s, 1, &hud);
    n = cam_last(&cam.message);
    cam.sent = n != cam.back;
    cam.back = n;
    good = sm.restored && view_is_whole(p) && sm.bias_after == 0.25f && color_whole(s) && sm.depth_whole && depth_small_again(s) && shafts_whole(s);
    if (good) sm.whole++; else sm.broken++;
    return hud;
}

static unsigned long long hash_of(ID3DBlob* b)
{
    unsigned long long hash = 14695981039346656037ull;
    const unsigned char* p = (const unsigned char*)ID3D10Blob_GetBufferPointer(b);
    SIZE_T n;
    for (n = ID3D10Blob_GetBufferSize(b); n--; p++) hash = (hash ^ *p) * 1099511628211ull;
    ID3D10Blob_Release(b);
    return hash;
}

static void small_ini(int bypass, const char* dlaa)
{
    char text[320];
    sprintf_s(text, sizeof text, "occlusion_shader_3=%016llx\nlight_shafts_shader=%016llx\ndistortion_shader=%016llx\nlight_shafts_vertex_shader=%016llx\nocclusion_shader=%016llx\n%s", hash_of(distort_code("ssao_like", "ps_5_0")), hash_of(compile("psTone", "ps_5_0")), hash_of(distort_code("ps", "ps_5_0")), hash_of(rays_code("vs", "vs_5_0")), hash_of(occlusion_code()), dlaa);
    cam_ini(bypass, text);
}

// A cube map with 0, 60, 120, 180 in its levels, as a reflection probe has softer and softer ones.
static ID3D11ShaderResourceView* make_probe(ID3D11Device* dev)
{
    D3D11_TEXTURE2D_DESC d = { 8, 8, 4, 6, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_TEXTURECUBE };
    D3D11_SUBRESOURCE_DATA data[24];
    static unsigned char level[4][8 * 8 * 4];
    ID3D11Texture2D* t;
    ID3D11ShaderResourceView* v;
    int i;
    for (i = 0; i < 4; i++) memset(level[i], 60 * i, sizeof level[i]);
    for (i = 0; i < 24; i++) { data[i].pSysMem = level[i % 4]; data[i].SysMemPitch = (8 >> i % 4) * 4; data[i].SysMemSlicePitch = 0; }
    if (FAILED(ID3D11Device_CreateTexture2D(dev, &d, data, &t)) || FAILED(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource*)t, NULL, &v))) exit(1);
    ID3D11Texture2D_Release(t);
    return v;
}

// What a material gets that asks for level 2 of the probe, through a sampler with this bias: 120 is right.
static double read_probe(scene* s, float bias)
{
    static const char text[] = "TextureCube Probe : register(t0); SamplerState S : register(s0); RWTexture2D<float> To : register(u0);\n"
        "[numthreads(1, 1, 1)] void main() { To[uint2(0, 0)] = Probe.SampleLevel(S, float3(1, 0.2, 0.3), 2).r * 255; }";
    D3D11_SAMPLER_DESC sd = { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, { 0 }, 0, D3D11_FLOAT32_MAX };
    D3D11_TEXTURE2D_DESC d = { 1, 1, 1, 1, DXGI_FORMAT_R32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, 0 };
    ID3D11UnorderedAccessView *to, *none = NULL;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11ComputeShader* cs;
    ID3D11SamplerState* sampler;
    ID3D11Texture2D *t, *read;
    ID3DBlob* code;
    double value;
    sd.MipLODBias = bias;
    if (FAILED(D3DCompile(text, sizeof text - 1, NULL, NULL, NULL, "main", "cs_5_0", 0, 0, &code, NULL)) ||
        FAILED(ID3D11Device_CreateComputeShader(s->dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &cs)) || FAILED(ID3D11Device_CreateSamplerState(s->dev, &sd, &sampler)) ||
        FAILED(ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &t)) || FAILED(ID3D11Device_CreateUnorderedAccessView(s->dev, (ID3D11Resource*)t, NULL, &to))) exit(1);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &read))) exit(1);
    ID3D11DeviceContext_CSSetShader(s->ctx, cs, NULL, 0);
    ID3D11DeviceContext_CSSetShaderResources(s->ctx, 0, 1, &sm.cube);
    ID3D11DeviceContext_CSSetSamplers(s->ctx, 0, 1, &sampler);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(s->ctx, 0, 1, &to, NULL);
    ID3D11DeviceContext_Dispatch(s->ctx, 1, 1, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(s->ctx, 0, 1, &none, NULL);
    ID3D11DeviceContext_CSSetShader(s->ctx, NULL, NULL, 0);
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)read, (ID3D11Resource*)t);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    value = *(float*)m.pData;
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)read, 0);
    ID3D11Texture2D_Release(read); ID3D11UnorderedAccessView_Release(to); ID3D11Texture2D_Release(t);
    ID3D11SamplerState_Release(sampler); ID3D11ComputeShader_Release(cs); ID3D10Blob_Release(code);
    return value;
}

static void small_open(scene* s, UINT w, UINT h)
{
    D3D11_TEXTURE2D_DESC d = { w / 4, h / 4, 1, 1, DXGI_FORMAT_R16G16B16A16_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    cam_scene(s, w, h);
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &sm.shafts);
    ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)sm.shafts, NULL, &sm.shafts_view);
    sm.cube = make_probe(s->dev);
    sm.flat = sm.shafts_view;
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &sm.read_shafts);
    d.Width = w; d.Height = h; d.Format = DXGI_FORMAT_R32_FLOAT;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &sm.read_depth);
    sm.depth = (float*)malloc((size_t)w * h * 4);
    sm.tone.vs = s->vsQuad;
    sm.tone.ps = s->psTone;
    {
        ID3DBlob *v = distort_code("vs", "vs_5_0"), *p = distort_code("ps", "ps_5_0"), *l = distort_code("lens", "ps_5_0"), *k = distort_code("shafts_like", "ps_5_0"), *o = distort_code("ssao_like", "ps_5_0");
        ID3DBlob *tv = tear_code("vs", "vs_5_0"), *tp = tear_code("ps", "ps_5_0"), *th = tear_code("hint", "ps_5_0"), *tu = tear_code("unstable", "ps_5_0"), *t2 = tear_code("unstable2", "ps_5_0");
        static const D3D11_INPUT_ELEMENT_DESC k_quad[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
        ID3DBlob *rv = rays_code("vs", "vs_5_0"), *rp = rays_code("ps", "ps_5_0");
        void* made = make_shader(0x24, CODE(rv));
        sm.rays.vs = *(ID3D11VertexShader**)made;
        sm.rays.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(rp)) - 4);
        sm.rays.layout = make_layout(k_quad, 2, made);
        ID3D10Blob_Release(rv); ID3D10Blob_Release(rp);
        sm.tear.vs = *(ID3D11VertexShader**)make_shader(0x24, CODE(tv));
        sm.tear.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(tp)) - 4);
        sm.hint.vs = sm.unstable.vs = sm.unstable2.vs = sm.tear.vs;
        sm.unstable2.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(t2)) - 4);
        ID3D10Blob_Release(t2);
        sm.hint.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(th)) - 4);
        sm.unstable.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(tu)) - 4);
        ID3D10Blob_Release(tv); ID3D10Blob_Release(tp); ID3D10Blob_Release(th); ID3D10Blob_Release(tu);
        {
            D3D11_TEXTURE2D_DESC nd = { 64, 64, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
            D3D11_SUBRESOURCE_DATA data = { sm.grain, 64 * 4, 0 };
            ID3D11Texture2D* t;
            int q;
            srand(3);
            for (q = 0; q < (int)sizeof sm.grain; q++) sm.grain[q] = (unsigned char)(rand() >> 4);
            if (FAILED(ID3D11Device_CreateTexture2D(s->dev, &nd, &data, &t)) || FAILED(ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)t, NULL, &sm.noise))) exit(1);
            ID3D11Texture2D_Release(t);
        }
        dust_open(s);
        rv = occlusion_code();
        sm.occlusion = (char*)make_shader(0x40, CODE(rv));
        ID3D10Blob_Release(rv);
        sm.corner_vs = *(ID3D11VertexShader**)make_shader(0x24, CODE(v));
        sm.distort.vs = sm.corner_vs;
        sm.distort.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(p)) - 4);
        sm.lens.vs = sm.corner_vs;
        sm.lens.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(l)) - 4);
        ID3D10Blob_Release(v); ID3D10Blob_Release(p); ID3D10Blob_Release(l);
        sm.shafts_like.vs = sm.corner_vs;
        sm.ssao_like.vs = sm.corner_vs;
        sm.ssao_like.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(o)) - 4);
        ID3D10Blob_Release(o);
        sm.shafts_like.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(k)) - 4);
        ID3D10Blob_Release(k);
    }
    rt.camera = small_draw;
    rt.seen = small_seen;
    s->before_tone = small_part;
}

static void small_close(scene* s)
{
    int i;
    rt_switch(2);
    for (i = 0; i < 6; i++) { draw_shot(s, next_shot(cam.now->e)); }
    DROP(sm.shafts); DROP(sm.shafts_view); DROP(sm.read_shafts); DROP(sm.read_depth); DROP(sm.cube); DROP(sm.corner_vs); DROP(sm.distort.ps); DROP(sm.lens.ps); DROP(sm.shafts_like.ps); DROP(sm.ssao_like.ps); DROP(sm.rays.vs); DROP(sm.rays.ps); DROP(sm.rays.layout); DROP(sm.tear.vs); DROP(sm.tear.ps); DROP(sm.hint.ps); DROP(sm.unstable.ps); DROP(sm.unstable2.ps); DROP(sm.noise); DROP(sm.dust.vs); DROP(sm.dust.ps); DROP(sm.specks); DROP(sm.mist); if (sm.occlusion) IUnknown_Release((IUnknown*)(sm.occlusion - 4)); sm.occlusion = NULL;
    cam_close(s);
}

static int is_small(const shot* p, int w, int h) { return view_is(p, w, h); }

// Some frames as the game makes them, the views two frames ahead. Returns how many of them were small.
static int small_run(scene* s, eye e, int frames, int w, int h, UINT hud)
{
    static shot* queue[2];
    int i, n = 0;
    for (i = 0; i < 2; i++) queue[i] = next_shot(e);
    for (i = 0; i < frames; i++) {
        shot* p = queue[i % 2];
        queue[i % 2] = next_shot(e);
        n += is_small(p, w, h);
        if (hud != small_frame(s, p) && hud) sm.broken++;
        if (*(float*)(p->source + 0x3C) != (float)e.w || *(int*)(p->source + 0x5C) != (int)e.w) sm.broken++;
    }
    // The two that are still on their way.
    for (i = 0; i < 2; i++) { n += is_small(queue[i], w, h); if (hud != small_frame(s, queue[i]) && hud) sm.broken++; }
    return n;
}

static int all_whole(void) { int ok = sm.whole && !sm.broken && rt.same_state; sm.whole = sm.broken = 0; return ok; }

// [dlaa] small_scene=1: no helper, no jitter, only the stretch.
static int small_plain(void)
{
    enum { W = 768, H = 432, SMALL_W = 512, SMALL_H = 288 };
    scene s;
    eye e = look_from(500, 100, 0, 0.4, 0.1, 82, W, H);
    shot *a, *b;
    UINT hud;
    int i, n;
    game_build();
    small_ini(1, "small_scene=1");
    load_plugin();
    small_open(&s, W, H);
    a = next_shot(e);
    sm.bend = sm.ray = 1;
    hud = small_frame(&s, a);
    check("ambient occlusion at full size: the game's shader has the right places in the view, 6 pixels away", sm.occlusion_off < 0.002 && fabs(sm.occlusion_far - 6) < 0.01);
    check("light shafts at full size: the game's shader has the right directions", !sm.ray_ours && sm.ray_off < 0.002);
    check("distortion at full size: the game's shader moves the picture by 0.1 and -0.05", !sm.bend_ours && fabs(sm.moved[0] - 0.1) < 0.002 && fabs(sm.moved[1] + 0.05) < 0.002);
    a = next_shot(e);
    check("the first views are whole", view_is_whole(a));
    sm.bend = 2;
    hud = small_frame(&s, a);
    check("a material that reads the scene, at full size: the game's shader moves the picture by 0.032 and 0.016", !sm.bend_ours && fabs(sm.moved[0] - 0.032) < 0.002 && fabs(sm.moved[1] - 0.016) < 0.002);
    sm.bend = 1;
    check("a view after a frame that reached the insert point is small", is_small(next_shot(e), SMALL_W, SMALL_H) && log_has("small scene: 512x288 for 768x432"));
    sm.whole = sm.broken = 0;
    n = small_run(&s, e, 40, SMALL_W, SMALL_H, hud);
    printf("        %d of 42 views small, colour wrong by at most %.5f away from the edges\n", n, sm.off);
    check("40 frames: view restored before the draw; colour, depth and light shafts whole, then the small depth back; HUD and context untouched", n == 42 && all_whole());
    check("without Advanced Configurator: not a word about it", !log_has("configurator"));
    check("the game's own view is untouched and there is no jitter and no helper", !has_jitter(cam.now) && !log_has("helper: started") && rt_state() == RT_IDLE);

    {
        D3D11_QUERY_DESC q = { D3D11_QUERY_OCCLUSION_PREDICATE, 0 };
        ID3D11Device_CreatePredicate(s.dev, &q, &rt.predicate);
        ID3D11DeviceContext_Begin(s.ctx, (ID3D11Asynchronous*)rt.predicate);
        ID3D11DeviceContext_End(s.ctx, (ID3D11Asynchronous*)rt.predicate);
    }
    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    printf("        distortion moves the small picture by %.4f and %.4f of its size\n", sm.moved[0], sm.moved[1]);
    check("distortion in a small scene: as far as at full size", sm.bend_ours && fabs(sm.moved[0] - 0.1) < 0.002 && fabs(sm.moved[1] + 0.05) < 0.002);
    sm.bend = 2;
    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    printf("        the material moves the small picture by %.4f and %.4f of its size\n", sm.moved[0], sm.moved[1]);
    check("a material that reads the scene, in a small scene: as far as at full size", sm.bend_ours && log_has("fits the small scene now") && !log_has("left as it is") && fabs(sm.moved[0] - 0.032) < 0.002 && fabs(sm.moved[1] - 0.016) < 0.002);
    check("shadow maps: 1.5 times as many texels a pixel, and the setting itself is untouched", fabs(shadow_texels() - 1.875f) < 1e-5 && *(float*)game_at(0x131921C) == 1.25f);
    check("characters far away: the number follows the picture's size, the game's own is untouched", fabs(character_number() - 320 / 1.5f) < 1e-3 && *(float*)game_at(0xF417E8) == 320);
    *(float*)game_at(0x131921C) = 2;
    small_run(&s, e, 2, SMALL_W, SMALL_H, hud);
    check("shadow maps: another setting of the player's is followed", fabs(shadow_texels() - 3) < 1e-5);
    sm.bend = 3;
    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    check("a shader that names the constant but does not use it, as for the light shafts, is left alone", !sm.bend_ours && fabs(sm.moved[0]) < 0.002 && fabs(sm.moved[1]) < 0.002);
    sm.bend = 4;
    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    printf("        simple ambient occlusion looks %.4f and %.4f of the small picture away\n", sm.moved[0], sm.moved[1]);
    check("simple ambient occlusion in a small scene: as far away as at full size", sm.bend_ours && fabs(sm.moved[0] + 0.04) < 0.002 && fabs(sm.moved[1] + 0.08) < 0.002);
    printf("        directions of the light shafts are off by %.4f\n", sm.ray_off);
    printf("        places of the ambient occlusion are off by %.4f, it looks %.3f pixels away\n", sm.occlusion_off, sm.occlusion_far);
    check("ambient occlusion in a small scene: the right places too, and 2/3 as many pixels away", sm.occlusion_off < 0.002 && fabs(sm.occlusion_far - (4 + 0.5 / 3)) < 0.01 && log_has("ambient occlusion") && !log_has("left as it is"));
    check("light shafts in a small scene: the same directions as at full size", sm.ray_ours && sm.ray_off < 0.002);
    sm.bend = sm.ray = 0;
    check("the same while the game's draws are predicated", all_whole());
    DROP(rt.predicate);

    rt_switch(0);
    for (i = 0; i < 6; i++) small_frame(&s, next_shot(e));
    check("shadow maps: switched off, the game's own value", shadow_texels() == 2 && character_number() == 320);
    rt_switch(1);
    for (i = 0; i < 4; i++) small_frame(&s, next_shot(e));

    // Switched off with two small views on their way, both ways.
    for (i = 0; i <= 2; i += 2) {
        a = next_shot(e); b = next_shot(e);
        n = is_small(a, SMALL_W, SMALL_H) && is_small(b, SMALL_W, SMALL_H);
        rt_switch(i);
        small_frame(&s, a); small_frame(&s, b);
        n &= view_is_whole(next_shot(e)) && small_run(&s, e, 8, SMALL_W, SMALL_H, hud) == 0;
        check(i ? "switched off for good: the small ones are finished, new ones are whole" : "switched off: the small ones are finished, new ones are whole", n && all_whole());
        rt_switch(1);
        small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
        check("switched on again", is_small(next_shot(e), SMALL_W, SMALL_H) && all_whole());
    }

    // A frame that does not come by the insert point.
    a = next_shot(e); b = next_shot(e);
    sm.no_insert_point = 1;
    small_frame(&s, a);
    sm.no_insert_point = 0;
    sm.whole = sm.broken = 0;
    small_frame(&s, b);
    n = small_run(&s, e, 8, SMALL_W, SMALL_H, hud);
    check("the insert point is missed once: off, with a line in the log; the next small view is still finished",
          !n && log_count("small scene: off, the scene did not come by the insert point") == 1 && all_whole());
    rt_switch(1);

    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    a = next_shot(e);
    sm.other_function = 1;
    small_frame(&s, a);
    sm.other_function = 0;
    check("the third bloom function: off, with a line in the log", view_is_whole(next_shot(e)) && all_whole() &&
          log_has("small scene: off, the game uses another function for bloom"));
    rt_switch(1);

    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    a = next_shot(e); b = next_shot(e);
    sm.no_depth = 1;
    small_frame(&s, a);
    n = view_is_whole(a) && sm.restored;
    sm.no_depth = 0;
    sm.whole = sm.broken = 0;
    small_frame(&s, b);
    check("textures of another kind: the rectangle is restored all the same, and off", n && view_is_whole(next_shot(e)) && all_whole() &&
          log_has("small scene: off, the scene's colour or depth is not as expected"));
    rt_switch(1);

    // Somebody else has changed the renderer's size: hands off.
    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    a = next_shot(e);
    a->renderer->width = 5;
    small_frame(&s, a);
    check("a view that somebody changed is not written to", a->renderer->width == 5 && log_has("small scene: off, the view that was drawn small"));
    rt_switch(1);
    small_run(&s, e, 4, SMALL_W, SMALL_H, hud);
    {
        shot p;
        game_family f;
        fill_view(p.source, &e);
        ((float*)(p.source + 0x4F0))[0] = 0.25f;
        f.view = p.source;
        p.renderer = (game_scene_renderer*)SCENE_CALL(&g_sceneRenderer[g_viewsMade % 4], NULL, &f, (void*)0x1234, 0);
        check("the scene's textures larger than the screen: nothing is made small, and the log says so", !memcmp(p.renderer->views, p.source, 0x6D0) && log_has("small scene: off, the view or the size"));
    }
    small_close(&s);
    return g_failed;
}

// ---- with the helper, which only copies: the corner of its picture is stretched ----

// Frames as in the game until the views are small. Every one of them has to be whole.
static int small_wait(scene* s, eye e, int w, int h, UINT hud)
{
    double end = now() + 15;
    shot *a = next_shot(e), *b;
    while (now() < end && !is_small(a, w, h)) {
        b = next_shot(e);
        if (small_frame(s, a) != hud && hud) sm.broken++;
        a = b;
        Sleep(5);
    }
    if (small_frame(s, a) != hud && hud) sm.broken++;
    return cam.now->w == (UINT)w;
}

static int near_to(double a, double b) { return fabs(a - b) < 1e-4; }

// ---- the static of a tear -----------------------------------------------

typedef struct { double worst, contrast, same, clean; } static_look;

// For a translucent one: the color of the thing itself, without what is behind it.
static double thing_of(double seen)
{
    double behind = sm.tears == HINTS ? (1 - HINT_ALPHA) * (1 - HINT_ALPHA) : 1 - HINT_ALPHA;
    return sm.tears >= HINT ? (seen - behind * HINT_UNDER) / (1 - behind) : seen;
}
static double noise_of(double grain) { return sm.tears >= HINT && sm.tears != UNSTABLE2 ? grain * 3.5 + 0.5 : (grain - 0.5) * 2 + 1; }
static float texel_of(const D3D11_MAPPED_SUBRESOURCE* m, int x, int y, int i) { return from_half(((const unsigned short*)((const char*)m->pData + y * m->RowPitch))[x * 4 + i]); }

// The finished picture against what the game itself would draw, in the upper left part of the thing.
static static_look look_at_static(scene* s, int w, int h)
{
    static_look l = { 0 };
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D* slot;
    double a = 0, b = 0, aa = 0, bb = 0, ab = 0, n = 0;
    int x, y, W = (int)s->w, H = (int)s->h;
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)s->hdrCopy);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    for (y = H * 15 / 100; y < H * 45 / 100; y++) for (x = W * 15 / 100; x < W * 45 / 100; x++) {
        int u = (int)floor(((x + 0.5) / W * 5 + sm.jump[0]) * 64) & 63, v = (int)floor(((y + 0.5) / H * 5 + sm.jump[1]) * 64) & 63;
        double noise = noise_of(sm.grain[(v * 64 + u) * 4 + 1] / 255.0), red = thing_of(texel_of(&m, x, y, 0));
        l.worst = max(l.worst, max(fabs(red - 0.5 * noise), max(fabs(thing_of(texel_of(&m, x, y, 1)) - 0.3 * noise - 0.1), fabs(thing_of(texel_of(&m, x, y, 2)) - 0.2))));
        a += red; b += 0.5 * noise; aa += red * red; bb += 0.25 * noise * noise; ab += red * 0.5 * noise; n++;
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    aa -= a * a / n; bb -= b * b / n; ab -= a * b / n;
    l.contrast = sqrt(aa / bb); l.same = ab / sqrt(aa * bb);
    // What DLSS got.
    slot = ((ID3D11Texture2D* (__cdecl*)(int))(void*)GetProcAddress(g_plugin, "dlaa_roundtrip_texture"))(0);
    if (!slot) { l.clean = 1; return l; }
    ID3D11DeviceContext_CopySubresourceRegion(s->ctx, (ID3D11Resource*)rt.read, 0, 0, 0, 0, (ID3D11Resource*)slot, 0, NULL);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    for (y = h * 15 / 100; y < h * 45 / 100; y++) for (x = w * 15 / 100; x < w * 45 / 100; x++)
        l.clean = max(l.clean, max(fabs(thing_of(texel_of(&m, x, y, 0)) - 0.5 * noise_of(0.5)), fabs(thing_of(texel_of(&m, x, y, 1)) - 0.3 * noise_of(0.5) - 0.1)));
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    return l;
}

static int tear_in(const char* mode, int w, int h, int kind)
{
    enum { W = 768, H = 432 };
    char text[64];
    scene s;
    eye e = look_from(500, 100, 0, 0.4, 0.1, 82, W, H);
    static_look l = { 0 };
    int i, ready = 0;
    game_build();
    sprintf_s(text, sizeof text, "debug_copy=1\nmode=%s", mode);
    small_ini(0, text);
    load_plugin();
    small_open(&s, W, H);
    sm.tears = kind;
    for (i = 0; i < 1500 && !ready; i++) { small_frame(&s, next_shot(e)); ready = rt_state() == RT_READY && cam.sent && (int)cam.now->w == w && i > 3; Sleep(5); }
    check("the helper gets ready", ready);
    rt.same_state = 1;
    for (i = 0; i < 5; i++) {
        static_look one;
        small_frame(&s, next_shot(e));
        one = look_at_static(&s, w, h);
        if (!i || one.worst > l.worst) l.worst = one.worst;
        if (!i || one.contrast < l.contrast) l.contrast = one.contrast;
        if (!i || one.same < l.same) l.same = one.same;
        l.clean = max(l.clean, one.clean);
    }
    printf("        five frames: contrast %.0f %%, the same grain %.2f, off by at most %.4f; the picture for DLSS is off by %.4f\n", 100 * l.contrast, l.same, l.worst, l.clean);
    if (kind >= UNSTABLE) {
        check("static in the alpha too: the game's draw is left alone", l.clean > 0.1 && !log_has("tears: static") && !log_has("keeps its static") && rt.same_state);
        sm.tears = 0;
        small_close(&s);
        return g_failed;
    }
    check("DLSS gets the thing without its static", l.clean < 0.002);
    if (w == W) check("and the finished picture has the game's own static", l.worst < (kind == TEAR ? 0.001 : 0.004));   // 16-bit floats, and up to four times the static
    // A grain is 2.4 x 1.4 pixels here and a pixel of the small scene 1.5, so it cannot be the same grain by grain.
    else check("and the finished picture has the static of this frame, nearly as strong", l.contrast > 0.75 && l.contrast < 1.1 && l.same > 0.55);
    check("the game's state after its draw is as before", rt.same_state);
    sm.no_insert_point = 1;
    for (i = 0; i < 3; i++) small_frame(&s, next_shot(e));
    l = look_at_static(&s, w, h);
    check("without the insert point the game's draw is left alone", w != W || l.worst < 0.004);
    sm.no_insert_point = 0;
    sm.tears = 0;
    small_close(&s);
    return g_failed;
}

static int tear_dlaa(void) { return tear_in("DLAA", 768, 432, TEAR); }
static int tear_quality(void) { return tear_in("Quality", 512, 288, TEAR); }
static int hint_dlaa(void) { return tear_in("DLAA", 768, 432, HINT); }
static int hint_quality(void) { return tear_in("Quality", 512, 288, HINT); }
static int hints_dlaa(void) { return tear_in("DLAA", 768, 432, HINTS); }
static int unstable_dlaa(void) { return tear_in("DLAA", 768, 432, UNSTABLE); }
static int unstable2_dlaa(void) { return tear_in("DLAA", 768, 432, UNSTABLE2); }

// ---- the dust in a light shaft ------------------------------------------

// Color i of the shaft's dust at a place of the picture. 0: too near to the edge of a speck to say.
static int dust_at(double x, double y, int i, double* out)
{
    int k;
    *out = 0;
    for (k = 0; k < 2; k++) {
        double u = (x * k_tiles[k * 2] + sm.slide[k * 2]) * 32, v = (y * k_tiles[k * 2 + 1] + sm.slide[k * 2 + 1]) * 32;
        if (fabs(u - floor(u + 0.5)) < 0.03 || fabs(v - floor(v + 0.5)) < 0.03) return 0;
        *out += sm.speck[1][(((int)floor(v) & 31) * 32 + ((int)floor(u) & 31)) * 4 + i] / 255.0;
    }
    *out *= DUST_STRONG * k_dust_color[i];
    return 1;
}

typedef struct { double worst, hidden, clean, most; int looked; } dust_look;

// The finished picture against the game's own shaft at full size, moved by the jitter; and what DLSS got.
static dust_look look_at_dust(scene* s, int w, int h, const double jitter[2])
{
    dust_look l = { 0 };
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D* slot;
    int x, y, i, W = (int)s->w, H = (int)s->h;
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)s->hdrCopy);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    for (y = 8; y < H - 8; y++) for (x = 8; x < W - 8; x++) for (i = 0; i < 3; i++) {
        double got = texel_of(&m, x, y, i), want;
        if (x < W / 2 - 4) { l.hidden = max(l.hidden, fabs(got - DUST_UNDER)); continue; }
        if (x < W / 2 + 4 || !dust_at((x + 0.5 - jitter[0]) / W, (y + 0.5 - jitter[1]) / H, i, &want)) continue;
        l.worst = max(l.worst, fabs(got - DUST_UNDER - DUST_MIST * k_dust_color[i] - want) - want / (i == 2 ? 32 : 64));   // the plugin's texture has 6 bits, 5 for blue
        l.most = max(l.most, want);
        l.looked++;
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    slot = ((ID3D11Texture2D* (__cdecl*)(int))(void*)GetProcAddress(g_plugin, "dlaa_roundtrip_texture"))(0);
    if (!slot) { l.clean = 1; return l; }
    ID3D11DeviceContext_CopySubresourceRegion(s->ctx, (ID3D11Resource*)rt.read, 0, 0, 0, 0, (ID3D11Resource*)slot, 0, NULL);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) exit(1);
    for (y = 4; y < h - 4; y++) for (x = w / 2 + 4; x < w - 4; x++) for (i = 0; i < 3; i++)
        l.clean = max(l.clean, fabs(texel_of(&m, x, y, i) - DUST_UNDER - DUST_MIST * k_dust_color[i]));
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)rt.read, 0);
    return l;
}

static int dust_in(const char* mode, int w, int h, int on)
{
    enum { W = 768, H = 432 };
    static const double still[2] = { 0, 0 };
    char text[64];
    scene s;
    eye e = look_from(500, 100, 0, 0.4, 0.1, 82, W, H);
    dust_look l = { 0 };
    int i, ready = 0, moved = 0;
    game_build();
    sprintf_s(text, sizeof text, "debug_copy=1\nmode=%s\ndust=%d", mode, on);
    small_ini(0, text);
    load_plugin();
    small_open(&s, W, H);
    sm.dusty = 1;
    for (i = 0; i < 1500 && !ready; i++) { small_frame(&s, next_shot(e)); ready = rt_state() == RT_READY && cam.sent && (int)cam.now->w == w && i > 3; Sleep(5); }
    check("the helper gets ready", ready);
    rt.same_state = 1;
    for (i = 0; i < 5; i++) {
        dust_look one;
        small_frame(&s, next_shot(e));
        moved += has_jitter(cam.now);
        one = look_at_dust(&s, w, h, on ? still : cam.now->jitter);
        l.worst = max(l.worst, one.worst); l.hidden = max(l.hidden, one.hidden); l.clean = max(l.clean, one.clean); l.most = max(l.most, one.most);
        l.looked += one.looked;
    }
    printf("        five frames, %d places: off by at most %.4f where the dust gives up to %.2f; %.5f where something is in front; the picture for DLSS is off by %.4f\n", l.looked, l.worst, l.most, l.hidden, l.clean);
    check("the picture had jitter, and there was dust to look at", moved == 5 && l.looked > 300000 && l.most > 0.2);
    if (!on) {
        check("switched off: DLSS gets the shaft as the game draws it", l.clean > 0.1 && l.worst < 0.002 && l.hidden < 0.0005 && !log_has("dust:"));
        sm.dusty = 0;
        small_close(&s);
        return g_failed;
    }
    check("DLSS gets the shaft without its dust, the mist is still there", l.clean < 0.001);
    check("the finished picture has the game's own dust at full size, without jitter, and as sharp", l.worst < 0.002);
    check("no dust where something is in front of the shaft", l.hidden < 0.0005);
    check("the game's state after its draw is as before", rt.same_state && log_has("keeps its dust"));
    sm.no_insert_point = 1;
    for (i = 0; i < 3; i++) small_frame(&s, next_shot(e));
    l = look_at_dust(&s, w, h, cam.now->jitter);
    printf("        without the insert point: off by %.4f\n", l.worst);
    check("without the insert point the game's draw is left alone", w != W || l.worst < 0.002);
    sm.no_insert_point = 0;
    sm.dusty = 0;
    small_close(&s);
    return g_failed;
}

static int dust_dlaa(void) { return dust_in("DLAA", 768, 432, 1); }
static int dust_quality(void) { return dust_in("Quality", 512, 288, 1); }
static int dust_off(void) { return dust_in("DLAA", 768, 432, 0); }

static int small_quality(void)
{
    enum { W = 768, H = 432, SMALL_W = 512, SMALL_H = 288 };
    scene s;
    eye e = look_from(500, 100, 0, 0.4, 0.1, 82, W, H);
    shot *a, *b;
    double seen[18][2];
    HANDLE helper;
    UINT hud;
    int i, k, n, different = 0, bad = 0;
    game_build();
    small_ini(0, "debug_copy=1\nmode=Quality");
    load_plugin();
    small_open(&s, W, H);
    a = next_shot(e);
    hud = small_frame(&s, a);
    check("no textures are made sharper before the scene is small", *game_slot_at(0x168) == game_at(0x651CA0));
    check("the helper gets ready, then the views are small", small_wait(&s, e, SMALL_W, SMALL_H, hud) && log_has("small scene: Quality, 512x288 for 768x432"));
    check("every frame until then was whole", all_whole());
    helper = open_helper();

    for (i = 0; i < 40; i++) {
        a = next_shot(e);
        bad += small_frame(&s, a) != hud || !cam.sent || !jitter_fits(a) || a->w != SMALL_W || (i > 1 && !has_jitter(a));
        if (i >= 2 && i < 20) { seen[i - 2][0] = a->jitter[0]; seen[i - 2][1] = a->jitter[1]; }
        if (i == 20) check("after 18 pictures the jitter starts again", near_to(seen[0][0], a->jitter[0]) && near_to(seen[0][1], a->jitter[1]));
    }
    for (i = 0; i < 18; i++) {
        for (k = 0; k < i && !(near_to(seen[i][0], seen[k][0]) && near_to(seen[i][1], seen[k][1])); k++) { }
        different += k == i;
        bad += fabs(seen[i][0]) > 0.5 || fabs(seen[i][1]) > 0.5;
    }
    printf("        colour wrong by at most %.5f away from the edges, %d different jitters\n", sm.off, different);
    check("40 frames through the helper: whole, HUD untouched, jitter in pixels of the small picture", !bad && different == 18 && all_whole());
    check("world textures are sharper by log2(512/768), and only until the insert point",
          near_to(sm.bias_scene, 0.25 + log(512.0 / 768) / log(2.0)) && sm.bias_after == 0.25f && !g_texture.wrong);
    printf("        level 2 of a reflection probe is 120: %.1f with the bias of flat textures, %.1f with the one it gets\n",
           read_probe(&s, sm.bias_scene - 0.25f), read_probe(&s, sm.bias_cube - 0.25f));
    check("reflection probes keep the level that the material asks for", sm.bias_cube == 0.25f && fabs(read_probe(&s, sm.bias_cube - 0.25f) - 120) < 1);

    a = next_shot(e);
    sm.other_matrix = 1;
    small_frame(&s, a);
    sm.other_matrix = 0;
    check("a small view with a matrix nobody knows: not sent, but whole", !cam.sent && a->w == SMALL_W && all_whole());
    check("and small again after it", small_wait(&s, e, SMALL_W, SMALL_H, hud) && all_whole());

    // The helper stops answering, then dies, with small views on their way.
    for (i = 0; i < 2; i++) {
        for (k = 0; k < 4; k++) small_frame(&s, next_shot(e));
        a = next_shot(e); b = next_shot(e);
        if (i) TerminateProcess(helper, 1); else freeze(helper, 1);
        k = has_jitter(a) && has_jitter(b) && a->w == SMALL_W && b->w == SMALL_W;
        k &= small_frame(&s, a) == hud && !cam.sent;
        k &= small_frame(&s, b) == hud && !cam.sent;
        check(i ? "the helper dies: the two small pictures are stretched and whole" : "the helper is late: the two small pictures are stretched and whole", k && all_whole());
        check("new views are whole and have no jitter", view_is_whole(next_shot(e)) && !has_jitter(next_shot(e)));
        if (!i) freeze(helper, 0);
        CloseHandle(helper);
        check("after a pause it is small again, every frame whole", small_wait(&s, e, SMALL_W, SMALL_H, hud) && all_whole());
        helper = open_helper();
    }

    // The key, with two views on their way.
    for (k = 0; k < 4; k++) small_frame(&s, next_shot(e));
    a = next_shot(e); b = next_shot(e);
    rt_switch(0);
    small_frame(&s, a); small_frame(&s, b);
    k = a->w == SMALL_W && b->w == SMALL_W && small_run(&s, e, 8, SMALL_W, SMALL_H, hud) == 0;
    check("switched off: whole all the way, and the game draws at full size", k && all_whole() && g_texture.bias == 0.25f);
    rt_switch(1);
    check("switched on again", small_wait(&s, e, SMALL_W, SMALL_H, hud) && all_whole());

    // The game makes a view where an earlier, small one was, and the key is pressed before it is drawn.
    b = next_shot(e);
    n = (int)(b->renderer - g_sceneRenderer);
    k = b->w == SMALL_W;
    rt_switch(0);
    small_frame(&s, b);
    for (i = 0; i < 12; i++) {
        if ((int)(g_viewsMade % 4) == n) g_viewsMade++;     // the other addresses
        small_frame(&s, next_shot(e));
    }
    while ((int)(g_viewsMade % 4) != n) g_viewsMade++;
    a = next_shot(look_from(900, 100, 0, 0.9, 0.1, 82, W, H));
    rt_switch(1);
    small_frame(&s, a);
    check("an old small view at the same address is not mistaken for this one", k && a->view == b->view && a->w == W && all_whole() && !log_has("small scene: off"));
    check("switched on again", small_wait(&s, e, SMALL_W, SMALL_H, hud) && all_whole());

    // Not possible: DLAA instead.
    small_frame(&s, next_shot(e));
    a = next_shot(e);
    sm.other_function = 1;
    small_frame(&s, a);
    sm.other_function = 0;
    for (i = 0, b = NULL; i < 1000 && !(b && cam.sent && has_jitter(b)); i++) { b = next_shot(e); small_frame(&s, b); Sleep(5); }
    check("a reason to stop: DLAA takes over", b->w == W && cam.sent && log_has("small scene: off, the game uses another function"));
    CloseHandle(open_helper());
    CloseHandle(helper);
    small_close(&s);
    check("the log counts the stretched frames", log_has("frames were only stretched, without DLSS"));
    return g_failed;
}

// Motion vectors of the world, the weapon and characters, in pixels of the small picture.
static int small_motion(void)
{
    scene s;
    actor a[ACTORS] = { { 0 } };
    int i, f = 0, bad = 0;
    long own = 0;
    double worst = 0, largest = 0;
    check("the helper gets ready", act_ready(&s, "debug_copy=1\nmode=Quality"));
    for (i = 0; i < 4; i++) { a[i].on = a[i].own = 1; a[i].mesh = i > 1; }
    stand(&a[0], 0, -160, -40, 330); stand(&a[1], 0, 40, -50, 380); stand(&a[2], 0, 75, -40, 450); stand(&a[3], 0, 190, -130, 300);
    for (i = 0; i < 100 && !(cam.sent && cam.now->w == 208); i++) act_frame(&s, f, a);
    act_frame(&s, f++, a);
    check("208x117 for 320x180", cam.now->w == 208 && cam.now->h == 117);
    cam.weapon_wrong = 0;
    for (i = 0; i < 24; i++) {
        a[0].at[0] += 9; a[0].at[1] = -40 + 300 + 12 * sin(i * 0.9); a[0].bend = 0.5 * sin(i * 0.8); a[0].yaw += 0.05;
        a[1].at[2] -= 7; a[1].bend = 0.4 * cos(i * 0.7);
        a[2].yaw -= 0.08; a[2].bend = 0.02 * i;
        a[3].at[0] += 4;
        act_frame(&s, f++, a);
        bad += !act_good(1, 0) || cam.now->w != 208 || !has_jitter(cam.now);
        worst = max(worst, cam.worst); largest = max(largest, cam.largest); own += act.own_pixels;
    }
    printf("        24 frames, %ld pixels of characters, largest motion %.1f pixels, error %.5f\n", own, largest, worst);
    check("a moving camera and moving characters: every vector is right", !bad && largest > 3);
    check("the weapon has no motion, the context is untouched", !cam.weapon_wrong && rt.same_state);
    rt_switch(2);
    for (i = 0; i < 6; i++) act_frame(&s, f, a);
    act_close();
    cam_close(&s);
    return g_failed;
}

static SIZE_T memory_used(void)
{
    typedef struct { DWORD cb, faults; SIZE_T peak, set, qpp, qp, qnp, qn, page, peak_page, private_bytes; } counters;
    typedef BOOL (WINAPI *get_t)(HANDLE, counters*, DWORD);
    counters c = { sizeof c };
    ((get_t)(void*)GetProcAddress(GetModuleHandleA("kernel32.dll"), "K32GetProcessMemoryInfo"))(GetCurrentProcess(), &c, sizeof c);
    return c.private_bytes;
}

// The menu's mode line, again and again.
static int small_modes(void)
{
    static const struct { const char* name; int w, h; } k_modes[] = { { "Quality", 512, 288 }, { "Balanced", 448, 252 }, { "Performance", 384, 216 },
        { "Balanced", 448, 252 }, { "Quality", 512, 288 }, { "DLAA", 768, 432 } };   // to the left, and back to the right
    enum { W = 768, H = 432, ROUNDS = 4, STEPS = 6 };
    scene s;
    eye e = look_from(500, 100, 0, 0.4, 0.1, 82, W, H);
    char text[16];
    UINT hud;
    ULONG dev_refs = 0, ctx_refs = 0;
    DWORD handles = 0;
    SIZE_T memory = 0;
    int r, m, i, bad = 0;
    game_build();
    small_ini(0, "debug_copy=1");
    load_plugin();
    small_open(&s, W, H);
    hud = small_frame(&s, next_shot(e));
    for (i = 0; i < 2000 && !cam.sent; i++) { small_frame(&s, next_shot(e)); Sleep(5); }
    for (i = 0; i < 20; i++) { shot* p = next_shot(e); small_frame(&s, p); bad += !cam.sent || p->w != W || !cam.message.exposure_scale; }
    check("without a mode in the ini: DLAA, full size, every frame", !bad && all_whole());
    check("and nothing is hooked for textures", *game_slot_at(0x168) == game_at(0x651CA0) && !log_has("hook: set texture"));
    press(VK_ADD); small_frame(&s, next_shot(e));
    press(VK_NUMPAD2); small_frame(&s, next_shot(e));
    press(VK_NUMPAD6);
    bad = 0;
    for (i = 0; i < 6; i++) { small_frame(&s, next_shot(e)); bad += !cam.sent; }
    check("nothing is to the right of DLAA", !bad && !log_has("dlaa: Quality") && !log_has("dlaa: Performance"));
    for (r = 0; r < ROUNDS; r++) for (m = 0; m < STEPS; m++) {
        press(m < 3 ? VK_NUMPAD4 : VK_NUMPAD6);
        bad += small_frame(&s, next_shot(e)) != hud;
        ini_text("mode", text);
        bad += strcmp(text, k_modes[m].name) != 0;
        cam.sent = 0;
        for (i = 0; i < 2000 && !(cam.sent && has_jitter(cam.now) && cam.now->w == (UINT)k_modes[m].w); i++) { bad += small_frame(&s, next_shot(e)) != hud; Sleep(5); }
        for (i = 0; i < 6; i++) {
            shot* p = next_shot(e);
            bad += small_frame(&s, p) != hud || !cam.sent || p->w != (UINT)k_modes[m].w || p->h != (UINT)k_modes[m].h || !has_jitter(p);
            bad += !near_to(sm.bias_scene, 0.25 + log((double)k_modes[m].w / W) / log(2.0));
        }
        CloseHandle(open_helper());
        if (m < STEPS - 1) continue;
        for (i = 0; i < 12; i++) small_frame(&s, next_shot(e));   // the textures for the stretch are let go
        ID3D11DeviceContext_Flush(s.ctx);
        if (r == 1) { dev_refs = refs(s.dev); ctx_refs = refs(s.ctx); memory = memory_used(); GetProcessHandleCount(GetCurrentProcess(), &handles); }
    }
    {
        DWORD handles_now;
        double grown = ((double)memory_used() - (double)memory) / (1 << 20);
        GetProcessHandleCount(GetCurrentProcess(), &handles_now);
        printf("        %d changes; references on the device %lu and %lu, handles %lu and %lu, memory %+.1f MB\n", ROUNDS * STEPS, dev_refs, refs(s.dev), handles, handles_now, grown);
        check("all four modes, left and right, saved in the ini, every frame whole", !bad && all_whole());
        check("Auto takes the model for the mode", log_has("dlaa: DLAA with model K (auto)") && log_has("dlaa: Quality with model K (auto)") &&
              log_has("dlaa: Balanced with model K (auto)") && log_has("dlaa: Performance with model M (auto)"));
        check("changing does not leak references, handles or memory", refs(s.dev) <= dev_refs && refs(s.ctx) == ctx_refs && handles_now <= handles + 8 && grown < 8);
    }
    // The text of the menu keeps what it draws with, so not everything can be released here.
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    small_run(&s, e, 6, 0, 0, hud);
    check("switched off: every frame whole, no helper", rt_state() == RT_IDLE && !rt_helper() && all_whole());
    return g_failed;
}
