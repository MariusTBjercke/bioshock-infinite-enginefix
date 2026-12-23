// Scenarios for the motion of animated characters (game/characters.c), part of game_standin.c. The
// stand-in draws them as the game does: packed positions, 70 bones, constants through the renderer.
// The true motion of each pixel is worked out here, triangle by triangle.
#pragma once

static const char k_skin[] =
    "cbuffer Globals : register(b0) { float4 LocalToWorld[4]; float4 Other[3]; float3 MeshOrigin; float3 MeshExtension; };\n"
    "cbuffer VSOffsetConstants : register(b1) { float4 ViewProjectionMatrix[4]; };\n"
    "cbuffer VSBoneConstants : register(b3) { float4 BoneMatrices[210]; };\n"
    "struct V { float4 p : POSITION; float3 t : TANGENT; float4 n : NORMAL; uint4 i : BLENDINDICES; float4 w : BLENDWEIGHT; };\n"
    "float4 row(uint4 i, float4 w, uint r) { return BoneMatrices[i.x*3+r]*w.x + BoneMatrices[i.y*3+r]*w.y + BoneMatrices[i.z*3+r]*w.z + BoneMatrices[i.w*3+r]*w.w; }\n"
    "float4 main(V v) : SV_Position {\n"
    "  float4 p = float4(v.p.xyz * MeshExtension + MeshOrigin, 1);\n"
    "  p.xyz = float3(dot(p, row(v.i, v.w, 0)), dot(p, row(v.i, v.w, 1)), dot(p, row(v.i, v.w, 2))) + SHIFT;\n"
    "  float4 q = LocalToWorld[0]*p.x + LocalToWorld[1]*p.y + LocalToWorld[2]*p.z + LocalToWorld[3];\n"
    "  return ViewProjectionMatrix[0]*q.x + ViewProjectionMatrix[1]*q.y + ViewProjectionMatrix[2]*q.z + ViewProjectionMatrix[3]*q.w; }\n";
// A rigid thing. Other[0] stands for what else the game's shaders do with constants, like wind.
static const char k_rigid[] =
    "cbuffer Globals : register(b0) { float4 LocalToWorld[4]; float4 Other[3]; float3 MeshOrigin; float3 MeshExtension; };\n"
    "cbuffer VSOffsetConstants : register(b1) { float4 ViewProjectionMatrix[4]; };\n"
    "float4 main(float4 v : POSITION, float4 group : TEXCOORD4) : SV_Position {\n"
    "  float3 p = v.xyz * MeshExtension + MeshOrigin + group.xyz + Other[0].xyz;\n"
    "  float4 q = LocalToWorld[0]*p.x + LocalToWorld[1]*p.y + LocalToWorld[2]*p.z + LocalToWorld[3];\n"
    "  return ViewProjectionMatrix[0]*q.x + ViewProjectionMatrix[1]*q.y + ViewProjectionMatrix[2]*q.z + ViewProjectionMatrix[3]*q.w; }\n";
static const float k_wind[3] = { 2, 6, -3 }, k_group[3][4] = { { 0 }, { 80, 10, 0, 0 }, { -80, 0, 20, 0 } };
static const char k_z[] = "float main(float4 p : SV_Position) : SV_Target { return p.z; }";

// ---- two meshes in the same buffers -------------------------------------

enum { SEGMENTS = 8, MESH_VERTICES = (SEGMENTS + 1) * 2, MESH_TRIANGLES = SEGMENTS * 2, ACTORS = 300, POSES = 16 };
static const float k_origin[3] = { 3, 40, -2 }, k_extension[3] = { 30, 45, 20 };
typedef struct { short p[4]; } place;
typedef struct { signed char tangent[4], normal[4]; unsigned char bone[4], weight[4]; } skin;
static place g_places[2 * MESH_VERTICES];
static skin g_skins[2 * MESH_VERTICES];
static unsigned short g_indices[2 * MESH_TRIANGLES * 3];

enum { KNOWN, SHIFTED, UNKNOWN, THING, KINDS };  // shader: the game's, one that moves the vertices further, another one; without bones
typedef struct { int on, mesh, kind, own, instances, held; double at[3], yaw, bend, scale; } actor;   // own: gets a motion of its own; held: the weapon
typedef struct { actor a[ACTORS]; float local[ACTORS][16], bones[ACTORS][840]; } pose;

static struct {
    ID3D11Buffer *place, *skin, *index, *group;
    game_state state[KINDS];
    ID3D11PixelShader* z;
    ID3D11BlendState* nearest;
    ID3D11DepthStencilState* mark;
    ID3D11RasterizerState* both_sides;
    ID3D11RenderTargetView* depth;
    ID3D11Buffer* buffer[4];
    pose* poses;
    struct { double z, want[2]; int own, edge, held; }* pixel;
    UINT w, h;
    int own_pixels, other_pixels;
    int broken;                                  // 1: too few bones, 2: at an address that is none
} act;
static float g_globals[4 * 32], g_view1[4 * 20], g_bones[840];
static game_constants g_constants[4];
static game_constants* g_constantList[6] = { &g_constants[0], &g_constants[1], NULL, &g_constants[3], NULL, NULL };

static pose* pose_of(const shot* p) { return &act.poses[(p - g_shots) % POSES]; }

static void make_meshes(void)
{
    int m, i, k;
    for (m = 0; m < 2; m++) for (i = 0; i <= SEGMENTS; i++) for (k = 0; k < 2; k++) {
        place* p = &g_places[m * MESH_VERTICES + i * 2 + k];
        skin* s = &g_skins[m * MESH_VERTICES + i * 2 + k];
        double up = (double)i / SEGMENTS;
        p->p[0] = (short)((k ? 32767 : -32767) * (m ? 0.4 + 0.6 * up : 1 - 0.5 * up));
        p->p[1] = (short)(65534 * up - 32767);
        p->p[2] = (short)(16000 * sin(up * 5 + m));
        s->bone[0] = 5; s->bone[1] = (unsigned char)(m ? 69 : 23); s->bone[2] = 7; s->bone[3] = 0;
        s->weight[1] = (unsigned char)(200 * up); s->weight[2] = 30; s->weight[0] = (unsigned char)(255 - s->weight[1] - 30);
    }
    for (m = 0; m < 2; m++) for (i = 0; i < SEGMENTS; i++) {
        static const int k_quad[6] = { 0, 1, 2, 2, 1, 3 };
        for (k = 0; k < 6; k++) g_indices[(m * SEGMENTS + i) * 6 + k] = (unsigned short)(i * 2 + k_quad[k]);
    }
}

// Rows of a turn about the y axis and a tilt, with a shift, as the game keeps a bone.
static void put_bone(float* b, double tilt, double x, double y)
{
    b[0] = (float)cos(tilt); b[1] = (float)-sin(tilt); b[2] = 0; b[3] = (float)x;
    b[4] = (float)sin(tilt); b[5] = (float)cos(tilt); b[6] = 0; b[7] = (float)y;
    b[8] = 0; b[9] = 0; b[10] = 1; b[11] = 0;
}

static void set_pose(const shot* p, const actor* list)
{
    pose* o = pose_of(p);
    int i, k;
    memset(o, 0, sizeof *o);
    memcpy(o->a, list, sizeof o->a);
    for (i = 0; i < ACTORS; i++) {
        const actor* a = &o->a[i];
        float* l = o->local[i];
        l[0] = (float)cos(a->yaw); l[2] = (float)-sin(a->yaw); l[5] = 1; l[8] = (float)sin(a->yaw); l[10] = (float)cos(a->yaw); l[15] = 1;
        if (a->scale) { int q; for (q = 0; q < 11; q++) l[q] *= (float)a->scale; }
        for (k = 0; k < 3; k++) l[12 + k] = (float)(a->at[k] - p->e.at[k]);
        for (k = 0; k < 70; k++) put_bone(o->bones[i] + k * 12, a->bend * (k == 23 || k == 69 ? 1 : 0.1), a->bend * 4, 0);
    }
}

// ---- drawing ------------------------------------------------------------

static void constants_are(int slot, const void* data, UINT size)
{
    memcpy(g_constants[slot].data, data, size);
    g_constants[slot].dirty = 1;
}

// After the draw's constants are with Direct3D, before the plugin looks.
static void break_bones(void)
{
    if (act.broken == 1) g_constants[3].size = 640;
    if (act.broken == 2) g_constants[3].data = (void*)16;
}

static void draw_actor(const pose* o, int i)
{
    const actor* a = &o->a[i];
    memcpy(g_globals, o->local[i], 64);
    memcpy(g_globals + 16, k_wind, 12);
    memcpy(g_globals + 28, k_origin, 12);
    memcpy(g_globals + 32, k_extension, 12);
    g_constants[0].dirty = 1;
    constants_are(3, o->bones[i], sizeof g_bones);
    g_renderer.instances = (UINT)max(1, a->instances);
    g_atDraw = act.broken ? break_bones : NULL;
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&act.state[a->kind] + 8);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 77, 0, (UINT)(a->mesh * MESH_VERTICES), 0, MESH_VERTICES, (UINT)(a->mesh * MESH_TRIANGLES * 3), MESH_TRIANGLES, 0, 0);
    g_renderer.instances = 1;
    g_atDraw = NULL;
    g_constants[3].data = g_bones;
    g_constants[3].size = sizeof g_bones;
}

static void draw_actors(scene* s)
{
    ID3D11DeviceContext* c = s->ctx;
    static const float one[4] = { 1, 1, 1, 1 };
    ID3D11Buffer *streams[3], *none[3] = { NULL, NULL, NULL };
    UINT strides[3] = { sizeof(place), sizeof(skin), sizeof k_group[0] }, offsets[3] = { 0, 0, 0 };
    const pose* o = pose_of(cam.now);
    float other[16] = { 0 };
    int i;
    draw_camera(s);
    streams[0] = act.place; streams[1] = act.skin; streams[2] = act.group;
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 3, streams, strides, offsets);
    ID3D11DeviceContext_IASetIndexBuffer(c, act.index, DXGI_FORMAT_R16_UINT, 0);
    viewport(c, cam.now->w, cam.now->h, 1);
    ID3D11DeviceContext_RSSetState(c, act.both_sides);

    // A shadow map comes first: the same draws with another matrix.
    other[0] = other[5] = 0.001f; other[15] = 1;
    constants_are(1, other, 64);
    ID3D11DeviceContext_OMSetRenderTargets(c, 0, NULL, s->dsv);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zOff, 0);
    for (i = 0; i < ACTORS; i++) if (o->a[i].on) draw_actor(o, i);

    // Depth alone, the picture, and one more time over it.
    constants_are(1, cam.now->view + 0x1B0, 64);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zWrite, 0);
    for (i = 0; i < ACTORS; i++) if (o->a[i].on) draw_actor(o, i);
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &s->hdr, s->dsv);
    ID3D11DeviceContext_ClearDepthStencilView(c, s->dsv, D3D11_CLEAR_DEPTH, 1, 0);
    for (i = 0; i < ACTORS; i++) if (o->a[i].on) {
        if (o->a[i].held) ID3D11DeviceContext_OMSetDepthStencilState(c, act.mark, 0x80);
        else ID3D11DeviceContext_OMSetDepthStencilState(c, s->zWrite, 0);
        draw_actor(o, i);
        if (i == 1) draw_actor(o, i);
    }

    // The finished depth: the hills and the characters, whatever is in front.
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &act.depth, NULL);
    ID3D11DeviceContext_OMSetBlendState(c, act.nearest, one, ~0u);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zOff, 0);
    for (i = 0; i < ACTORS; i++) if (o->a[i].on) {
        game_state* t = &act.state[o->a[i].kind];
        memcpy(g_globals, o->local[i], 64);
        ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)act.buffer[0], 0, NULL, g_globals, 0, 0);
        ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)act.buffer[3], 0, NULL, o->bones[i], 0, 0);
        ID3D11DeviceContext_IASetInputLayout(c, t->layout);
        ID3D11DeviceContext_VSSetShader(c, t->vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(c, act.z, NULL, 0);
        ID3D11DeviceContext_DrawIndexedInstanced(c, MESH_TRIANGLES * 3, (UINT)max(1, o->a[i].instances), (UINT)(o->a[i].mesh * MESH_TRIANGLES * 3), o->a[i].mesh * MESH_VERTICES, 0);
    }
    ID3D11DeviceContext_OMSetBlendState(c, NULL, one, ~0u);
    ID3D11DeviceContext_RSSetState(c, NULL);
    // Afterwards the memory holds something else, and other buffers are bound.
    memset(g_globals, 0x5A, sizeof g_globals);
    memset(g_bones, 0x5A, sizeof g_bones);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 3, none, strides, offsets);
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 1, &s->vb, strides, offsets);
}

// ---- the true motion ----------------------------------------------------

static void skinned(const pose* o, int i, int v, int group, double* rel)
{
    const actor* a = &o->a[i];
    const place* g = &g_places[a->mesh * MESH_VERTICES + v];
    const skin* s = &g_skins[a->mesh * MESH_VERTICES + v];
    double p[4], q[3];
    int r, k, n;
    for (k = 0; k < 3; k++) p[k] = max(-1, g->p[k] / 32767.0) * k_extension[k] + k_origin[k];
    p[3] = 1;
    if (a->kind == THING) for (k = 0; k < 3; k++) q[k] = p[k] + k_wind[k] + k_group[group][k];
    else for (r = 0; r < 3; r++) for (q[r] = a->kind == SHIFTED ? 6 : 0, n = 0; n < 4; n++) for (k = 0; k < 4; k++)
        q[r] += s->weight[n] / 255.0 * o->bones[i][(s->bone[n] * 3 + r) * 4 + k] * p[k];
    for (k = 0; k < 3; k++) rel[k] = q[0] * o->local[i][k] + q[1] * o->local[i][4 + k] + q[2] * o->local[i][8 + k] + o->local[i][12 + k];
    rel[3] = 1;
}

static void find_truth(void)
{
    const pose *o = pose_of(cam.now), *b = cam.before ? pose_of(cam.before) : NULL;
    matrix to = times(turn_of(&cam.now->e), projection_of(&cam.now->e)), then = to;
    int i, t, k, x, y, n, u;
    double shift[3] = { 0, 0, 0 };
    if (cam.before) {
        then = times(turn_of(&cam.before->e), projection_of(&cam.before->e));
        for (k = 0; k < 3; k++) shift[k] = cam.now->e.at[k] - cam.before->e.at[k];
    }
    act.w = cam.now->w; act.h = cam.now->h;
    for (i = 0; i < (int)(act.w * act.h); i++) { act.pixel[i].z = cam.depth[i / act.w * g_scene->w + i % act.w]; act.pixel[i].own = -1; act.pixel[i].edge = 0; }
    for (i = 0; i < ACTORS; i++) if (o->a[i].on) for (u = 0; u < (o->a[i].kind == THING ? max(1, o->a[i].instances) : 1); u++) for (t = 0; t < MESH_TRIANGLES; t++) {
        double clip[3][4], old[3][4], sx[3], sy[3], area, slope = 0, x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (k = 0; k < 3; k++) {
            int v = g_indices[(o->a[i].mesh * MESH_TRIANGLES + t) * 3 + k];
            double rel[4];
            skinned(o, i, v, u, rel);
            transform(rel, to, clip[k]);
            if (o->a[i].own && b) skinned(b, i, v, u, rel);
            else for (n = 0; n < 3; n++) rel[n] += shift[n];
            transform(rel, then, old[k]);
            sx[k] = (clip[k][0] / clip[k][3] + 1) * act.w / 2; sy[k] = (1 - clip[k][1] / clip[k][3]) * act.h / 2;
            x0 = min(x0, sx[k]); x1 = max(x1, sx[k]); y0 = min(y0, sy[k]); y1 = max(y1, sy[k]);
        }
        area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
        for (k = 0; k < 3; k++) {     // how much the depth changes from pixel to pixel, at most
            int p = (k + 1) % 3, q = (k + 2) % 3;
            slope += fabs(clip[k][2] / clip[k][3] - clip[0][2] / clip[0][3]) * (fabs(sy[q] - sy[p]) + fabs(sx[q] - sx[p])) / fabs(area);
        }
        for (y = max(0, (int)y0 - 1); y <= min((int)act.h - 1, (int)y1 + 1); y++) for (x = max(0, (int)x0 - 1); x <= min((int)act.w - 1, (int)x1 + 1); x++) {
            double px = x + 0.5 - cam.now->jitter[0], py = y + 0.5 - cam.now->jitter[1], w[3], z, sum = 0, was[4] = { 0 }, near_edge = 1e9;
            int in = 1;
            for (k = 0; k < 3; k++) {
                int p = (k + 1) % 3, q = (k + 2) % 3;
                double e = (sx[q] - sx[p]) * (py - sy[p]) - (sy[q] - sy[p]) * (px - sx[p]);
                w[k] = e / area;
                near_edge = min(near_edge, w[k] * fabs(area) / hypot(sx[q] - sx[p], sy[q] - sy[p]));
                in &= w[k] >= 0;
            }
            // On the very edge the card decides, with corners rounded to 1/256 pixel.
            if (fabs(near_edge) < 0.02) act.pixel[y * act.w + x].edge = 1;
            if (!in) continue;
            z = 0;
            for (k = 0; k < 3; k++) { z += w[k] * clip[k][2] / clip[k][3]; sum += w[k] / clip[k][3]; }
            // Where two surfaces go through each other either may win.
            if (fabs(z - act.pixel[y * act.w + x].z) < 3e-5 + 0.25 * slope) act.pixel[y * act.w + x].edge = 1;
            // A hill in front of the weapon: the game would never show it.
            if (o->a[i].held && z >= act.pixel[y * act.w + x].z && act.pixel[y * act.w + x].own < 0) act.pixel[y * act.w + x].edge = 1;
            if (z >= act.pixel[y * act.w + x].z) continue;
            for (k = 0; k < 3; k++) for (n = 0; n < 4; n++) was[n] += w[k] / clip[k][3] / sum * old[k][n];
            act.pixel[y * act.w + x].z = z;
            act.pixel[y * act.w + x].own = o->a[i].own;
            act.pixel[y * act.w + x].held = o->a[i].held;
            act.pixel[y * act.w + x].want[0] = (was[0] / was[3] + 1) * act.w / 2 - px;
            act.pixel[y * act.w + x].want[1] = (1 - was[1] / was[3]) * act.h / 2 - py;
        }
    }
}

static int actor_truth(UINT x, UINT y, double* want)
{
    if (!x && !y) find_truth();
    if (act.pixel[y * act.w + x].edge) return 0;
    if (act.pixel[y * act.w + x].own < 0) return 1;
    if (act.pixel[y * act.w + x].own) act.own_pixels++; else act.other_pixels++;
    if (cam.message.flags & DSF_DLSS5_FRAME_RESET) return 1;
    want[0] = act.pixel[y * act.w + x].want[0];
    want[1] = act.pixel[y * act.w + x].want[1];
    if (act.pixel[y * act.w + x].held && !act.pixel[y * act.w + x].own) want[0] = want[1] = 0;   // stands still on the screen
    return 1;
}

// ---- set up -------------------------------------------------------------

static void act_open(scene* s)
{
    static const D3D11_INPUT_ELEMENT_DESC k_layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R16G16B16A16_SNORM, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT", 0, DXGI_FORMAT_R8G8B8A8_SNORM, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R8G8B8A8_SNORM, 1, 4, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 1, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    static const D3D11_INPUT_ELEMENT_DESC k_thing[] = {
        { "POSITION", 0, DXGI_FORMAT_R16G16B16A16_SNORM, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 2, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 } };
    static const char* const k_shift[KINDS] = { "0", "6", "0", "0" };
    D3D11_BLEND_DESC blend = { 0 };
    D3D11_DEPTH_STENCIL_DESC z = { 0 };
    D3D11_RASTERIZER_DESC raster = { D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE };
    ID3DBlob* code = NULL;
    char* text = _strdup(k_skin);
    int i;
    make_meshes();
    act.w = s->w; act.h = s->h;
    act.poses = (pose*)calloc(POSES, sizeof(pose));
    act.pixel = malloc(sizeof *act.pixel * s->w * s->h);
    act.place = buffer(s, sizeof g_places, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, g_places);
    act.skin = buffer(s, sizeof g_skins, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, g_skins);
    act.index = buffer(s, sizeof g_indices, D3D11_BIND_INDEX_BUFFER, D3D11_USAGE_IMMUTABLE, g_indices);
    act.group = buffer(s, sizeof k_group, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, k_group);
    for (i = 0; i < KINDS; i++) {
        D3D_SHADER_MACRO shift[2] = { { "SHIFT", NULL }, { NULL, NULL } };
        char* p;
        void* vs;
        shift[0].Definition = k_shift[i];
        if (i == UNKNOWN) while ((p = strstr(text, "MeshOrigin")) != NULL) p[0] = 'N';
        if (i == THING) { free(text); text = _strdup(k_rigid); }
        if (FAILED(D3DCompile(text, strlen(text), NULL, shift, NULL, "main", "vs_5_0", 0, 0, &code, NULL))) exit(1);
        vs = make_shader(0x24, CODE(code));
        act.state[i].vs = *(ID3D11VertexShader**)vs;
        act.state[i].ps = s->psScene;
        act.state[i].layout = i == THING ? make_layout(k_thing, 2, vs) : make_layout(k_layout, 5, vs);
        ID3D10Blob_Release(code);
    }
    free(text);
    if (FAILED(D3DCompile(k_z, sizeof k_z - 1, NULL, NULL, NULL, "main", "ps_5_0", 0, 0, &code, NULL))) exit(1);
    ID3D11Device_CreatePixelShader(s->dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), NULL, &act.z);
    ID3D10Blob_Release(code);
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = blend.RenderTarget[0].DestBlend = blend.RenderTarget[0].SrcBlendAlpha = blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].BlendOp = blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_MIN;
    blend.RenderTarget[0].RenderTargetWriteMask = 15;
    ID3D11Device_CreateBlendState(s->dev, &blend, &act.nearest);
    ID3D11Device_CreateRasterizerState(s->dev, &raster, &act.both_sides);
    z.DepthEnable = TRUE; z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; z.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    z.StencilEnable = TRUE; z.StencilReadMask = 0xFF; z.StencilWriteMask = 0x80;
    z.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    z.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
    z.FrontFace.StencilFailOp = z.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
    z.BackFace = z.FrontFace;
    ID3D11Device_CreateDepthStencilState(s->dev, &z, &act.mark);
    ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)rt.depth, NULL, &act.depth);
    g_constants[0].data = g_globals; g_constants[0].size = sizeof g_globals;
    g_constants[1].data = g_view1; g_constants[1].size = sizeof g_view1;
    g_constants[3].data = g_bones; g_constants[3].size = sizeof g_bones;
    for (i = 0; i < 4; i++) if (i != 2) act.buffer[i] = g_constants[i].buffer = buffer(s, g_constants[i].size, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DEFAULT, NULL);
    g_renderer.constants = g_constantList;
    g_renderer.instances = 1;
}

static void act_close(void)
{
    ID3D11Buffer* none[4] = { NULL, NULL, NULL, NULL };
    int i;
    ID3D11DeviceContext_VSSetConstantBuffers(g_renderer.context, 0, 4, none);
    for (i = 0; i < KINDS; i++) { DROP(act.state[i].vs); DROP(act.state[i].layout); }
    for (i = 0; i < 4; i++) DROP(act.buffer[i]);
    DROP(act.place); DROP(act.skin); DROP(act.index); DROP(act.group); DROP(act.z); DROP(act.mark); DROP(act.nearest); DROP(act.both_sides); DROP(act.depth);
    g_renderer.constants = NULL;
}

// ---- the one who walks by, for DLAA itself --------------------------------

static void walker_open(scene* s)
{
    static const unsigned short k_box[36] = { 0,1,2, 2,1,3, 4,6,5, 5,6,7, 0,4,1, 1,4,5, 2,3,6, 6,3,7, 0,2,4, 4,2,6, 1,5,3, 3,5,7 };
    static place corner[16];
    static skin arm[16];
    static unsigned short index[72];
    int i;
    act_open(s);
    DROP(act.place); DROP(act.skin); DROP(act.index);
    for (i = 0; i < 16; i++) {      // corners of a box; the bones make the two boxes of it
        corner[i].p[0] = (short)(i & 1 ? 32767 : -32767); corner[i].p[1] = (short)(i & 2 ? 32767 : -32767); corner[i].p[2] = (short)(i & 4 ? 32767 : -32767);
        arm[i].bone[0] = (unsigned char)(i / 8); arm[i].weight[0] = 255;
    }
    for (i = 0; i < 72; i++) index[i] = (unsigned short)(k_box[i % 36] + i / 36 * 8);
    act.place = buffer(s, sizeof corner, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, corner);
    act.skin = buffer(s, sizeof arm, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, arm);
    act.index = buffer(s, sizeof index, D3D11_BIND_INDEX_BUFFER, D3D11_USAGE_IMMUTABLE, index);
}

static void walker_draw(scene* s)
{
    ID3D11DeviceContext* c = s->ctx;
    ID3D11Buffer* streams[2];
    UINT strides[2] = { sizeof(place), sizeof(skin) }, offsets[2] = { 0, 0 };
    float at[12];
    int b, k;
    synthetic_walker(cam.now->made, at);
    memset(g_globals, 0, sizeof g_globals);
    memset(g_bones, 0, sizeof g_bones);
    g_globals[0] = g_globals[5] = g_globals[10] = g_globals[15] = 1;
    for (k = 0; k < 3; k++) {
        g_globals[12 + k] = (float)-cam.now->e.at[k];
        g_globals[32 + k] = 1;
        for (b = 0; b < 2; b++) {
            g_bones[b * 12 + k * 5] = (at[b * 6 + 3 + k] - at[b * 6 + k]) / 2;
            g_bones[b * 12 + k * 4 + 3] = (at[b * 6 + 3 + k] + at[b * 6 + k]) / 2;
        }
    }
    g_constants[0].dirty = g_constants[3].dirty = 1;
    constants_are(1, cam.now->view + 0x1B0, 64);
    streams[0] = act.place; streams[1] = act.skin;
    ID3D11DeviceContext_IASetVertexBuffers(c, 0, 2, streams, strides, offsets);
    ID3D11DeviceContext_IASetIndexBuffer(c, act.index, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zWrite, 0);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&act.state[KNOWN] + 8);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 77, 0, 0, 0, 16, 0, 24, 0, 0);
}

static void walker_close(void) { act_close(); }

static eye act_eye(int i) { return look_from(70000 + i * 6.0, 300, -41000 + i * 2.0, 0.4 + 0.006 * i, 0.02, 82, 320, 180); }

// Somewhere in front of the first camera: to the right, up and ahead.
static void stand(actor* a, int i, double right, double up, double ahead)
{
    eye e = act_eye(i);
    int k;
    for (k = 0; k < 3; k++) a->at[k] = e.at[k] + e.right[k] * right + e.up[k] * up + e.forward[k] * ahead;
}

static void act_frame(scene* s, int i, const actor* a)
{
    shot* p = next_shot(act_eye(i));
    set_pose(p, a);
    act.own_pixels = act.other_pixels = 0;
    cam.worst = cam.largest = 0;
    draw_shot(s, p);
}

static int act_good(int own, int other)
{
    int ok = cam.sent && !(cam.message.flags & DSF_DLSS5_FRAME_RESET) && cam.worst < 0.02 && (own ? act.own_pixels > 50 : !act.own_pixels) &&
             (other ? act.other_pixels > 50 : !act.other_pixels);
    if (!ok) printf("        error %.4f, %d pixels with their own motion and %d without, sent %d flags %u\n", cam.worst, act.own_pixels, act.other_pixels, cam.sent, cam.message.flags);
    return ok;
}

static int act_ready(scene* s, const char* ini)
{
    HANDLE h;
    game_build();
    cam_ini(0, ini);
    load_plugin();
    cam_scene(s, 320, 180);
    act_open(s);
    rt.camera = draw_actors;
    if (!cam_ready(s, act_eye(0))) return 0;
    h = open_helper();
    CloseHandle(h);
    cam.truth = actor_truth;
    return 1;
}

// ---- the scenarios ------------------------------------------------------

static int dlaa_characters(void)
{
    scene s;
    actor a[ACTORS] = { { 0 } }, keep;
    int i, f = 0, bad = 0;
    double worst = 0, largest = 0;
    long own = 0;
    check("the helper gets ready", act_ready(&s, "debug_copy=1"));
    check("the code it relies on is the known one", log_has("characters: on"));

    // Four of them: two share a mesh, one stands half behind another, one is where the weapon is.
    for (i = 0; i < 4; i++) { a[i].on = a[i].own = 1; a[i].mesh = i > 1; }
    stand(&a[0], 0, -160, -40, 330); stand(&a[1], 0, 40, -50, 380); stand(&a[2], 0, 75, -40, 450); stand(&a[3], 0, 190, -130, 300);
    act_frame(&s, f++, a);
    for (i = 0; i < 24; i++) {
        a[0].at[0] += 9; a[0].at[1] = -40 + 300 + 12 * sin(i * 0.9); a[0].bend = 0.5 * sin(i * 0.8); a[0].yaw += 0.05;
        a[1].at[2] -= 7; a[1].bend = 0.4 * cos(i * 0.7);
        a[2].yaw -= 0.08; a[2].bend = 0.02 * i;
        a[3].at[0] += 4;
        act_frame(&s, f++, a);
        bad += !act_good(1, 0);
        worst = max(worst, cam.worst); largest = max(largest, cam.largest); own += act.own_pixels;
    }
    printf("        24 frames, %ld pixels, largest motion %.1f pixels, error %.5f\n", own, largest, worst);
    check("walking, turning and bending in front of a moving camera: every vector is right", !bad && largest > 5);
    check("the weapon in front of one of them has no motion", !cam.weapon_wrong);
    check("the context's state is untouched, the picture came back", rt.same_state && !rt.wrong);

    a[4].on = 1; a[4].mesh = 0; a[4].own = 0;
    stand(&a[4], f, -30, -40, 260);
    act_frame(&s, f++, a);
    check("a new one starts with the camera's motion", act_good(1, 1));
    a[4].own = 1; a[4].at[0] += 5;
    act_frame(&s, f++, a);
    check("and has its own in the next frame", act_good(1, 0));
    keep = a[4];
    a[4].at[0] += 60; a[4].at[2] += 160; a[4].own = 0;
    act_frame(&s, f++, a);
    check("one that jumps far gets the camera's", act_good(1, 1));
    a[4] = keep; a[4].on = 0;
    act_frame(&s, f++, a);
    a[4].on = 1; a[4].own = 0;
    act_frame(&s, f++, a);
    check("one that was away for a frame too", act_good(1, 1));
    a[4].mesh = 1;
    act_frame(&s, f++, a);
    check("another part of the same buffers is another character", act_good(1, 1));

    // Two of the same mesh side by side, moving by half of the distance between them.
    memset(a, 0, sizeof a);
    a[0].on = a[1].on = 1;
    stand(&a[0], f, -60, -40, 330);
    a[1] = a[0]; a[1].at[0] += 30;
    act_frame(&s, f++, a);
    a[0].at[0] += 15; a[1].at[0] += 15;
    act_frame(&s, f++, a);
    check("two of a kind too close to tell apart: the camera's, not the other one's", act_good(0, 1));
    for (i = 0; i < 3; i++) act_frame(&s, f++, a);
    a[0].own = a[1].own = 1;
    a[0].at[0] += 2; a[1].at[0] += 2;
    act_frame(&s, f++, a);
    check("but not when they move little", act_good(1, 0));

    memset(a, 0, sizeof a);
    for (i = 0; i < 3; i++) { a[i].on = 1; a[i].kind = i ? i : KNOWN; a[i].instances = i ? 1 : 2; stand(&a[i], f, -180 + 150 * i, -40, 330); }
    act_frame(&s, f++, a);
    for (i = 0; i < 3; i++) { a[i].at[0] += 6; a[i].bend = 0.1; }
    act_frame(&s, f++, a);
    check("instances, a shader that moves the skin further, and an unknown shader: the camera's", act_good(0, 1));

    a[0].instances = 1; a[1].on = a[2].on = 0;
    act_frame(&s, f++, a);
    a[0].own = 1;
    act_frame(&s, f++, a);
    check("own motion again", act_good(1, 0));
    cam.cut = 1;
    act_frame(&s, f++, a);
    cam.cut = 0;
    check("after a camera cut there is no motion at all", cam.sent && cam.message.flags & DSF_DLSS5_FRAME_RESET && cam.worst < 0.001);
    act_frame(&s, f++, a);
    check("and then their own again", act_good(1, 0));

    rt_switch(0);
    for (i = 0; i < 3; i++) { a[0].at[0] += 8; act_frame(&s, f++, a); }
    rt_switch(1);
    rt_wait(&s, RT_READY, 15000);
    CloseHandle(open_helper());
    for (i = 0; i < 3; i++) { a[0].at[0] += 8; act_frame(&s, f++, a); }
    check("the same after off and on", act_good(1, 0) && !rt.wrong && rt.same_state);

    // The bones: fewer than expected, then in memory that cannot be read.
    a[0].own = 0;
    act.broken = 1;
    a[0].at[0] += 8;
    act_frame(&s, f++, a);
    check("without all bones: the camera's", act_good(0, 1));
    act.broken = 2;
    a[0].at[0] += 8;
    act_frame(&s, f++, a);
    act.broken = 0;
    bad = !act_good(0, 1);
    for (i = 0; i < 3; i++) { a[0].at[0] += 8; act_frame(&s, f++, a); bad += !act_good(0, 1); }
    check("an exception: off from then on, one line in the log, the picture is right", !bad && !rt.wrong && rt.same_state &&
          log_count("characters: an exception while reading one") == 1);
    act_close();
    cam.truth = NULL;
    rt.camera = draw_camera;
    cam_close(&s);
    check("the summary counts them", log_has("characters: ") && log_has("with motion of their own"));
    return g_failed;
}

// The weapon follows the camera and sways. Someone walks by behind it.
static int dlaa_weapon(void)
{
    scene s;
    actor a[ACTORS] = { { 0 } };
    int i, bad = 0;
    double worst = 0, largest = 0;
    long own = 0;
    check("the helper gets ready", act_ready(&s, "debug_copy=1"));
    a[0].on = a[0].held = 1;
    a[1].on = 1; a[1].mesh = 1;
    stand(&a[1], 0, -120, -40, 420);
    for (i = 0; i < 24; i++) {
        stand(&a[0], i, -40 + 1.5 * sin(i * 0.5), -20 + 1.2 * cos(i * 0.4), 160);
        a[0].yaw = 0.4 + 0.006 * i; a[0].bend = 0.02 * sin(i * 0.6);
        a[1].at[0] += 6;
        act_frame(&s, i, a);
        a[0].own = a[1].own = 1;
        if (!i) { check("in the first frame it stands still", act_good(0, 1) || cam.message.flags & DSF_DLSS5_FRAME_RESET); continue; }
        bad += !act_good(1, 0);
        worst = max(worst, cam.worst); largest = max(largest, cam.largest); own += act.own_pixels;
    }
    printf("        23 frames, %ld pixels, largest motion %.1f pixels, error %.5f\n", own, largest, worst);
    check("a swaying weapon with someone behind it: every vector is right", !bad);
    a[0].on = 0; act_frame(&s, i++, a);
    a[0].on = 1; a[0].own = 0;
    stand(&a[0], i, -40, -20, 160);
    act_frame(&s, i++, a);
    check("just drawn: it stands still on the screen", act_good(1, 1));
    check("the context's state is untouched, the picture came back", rt.same_state && !rt.wrong);
    act_close();
    cam.truth = NULL;
    rt.camera = draw_camera;
    cam_close(&s);
    check("the log counts it", log_has("weapon and arms: ") && !log_has("weapon and arms: 0.0"));
    return g_failed;
}

static int dlaa_characters_off(void)
{
    scene s;
    actor a[ACTORS] = { { 0 } };
    int i, bad = 0;
    check("the helper gets ready", act_ready(&s, "debug_copy=1\ncharacters=0"));
    a[0].on = 1;
    stand(&a[0], 0, -60, -40, 330);
    for (i = 0; i < 6; i++) { a[0].at[0] += 6; act_frame(&s, i, a); bad += i && !act_good(0, 1); }
    check("switched off: the camera's motion", !bad && !log_has("characters:"));
    act_close();
    cam.truth = NULL;
    rt.camera = draw_camera;
    cam_close(&s);
    return g_failed;
}

// The view for finding faults, which draws the vectors into the picture.
static int dlaa_characters_view(void)
{
    scene s;
    actor a[ACTORS] = { { 0 } };
    D3D11_MAPPED_SUBRESOURCE m;
    UINT i, seen = 0;
    double worst = 0;
    check("the helper gets ready", act_ready(&s, "debug_motion=1\ndebug_copy=1"));
    a[0].on = 1; a[0].own = 1;
    stand(&a[0], 0, -60, -40, 330);
    for (i = 0; i < 3; i++) { a[0].at[0] += 6; act_frame(&s, (int)i, a); }
    ID3D11DeviceContext_CopyResource(s.ctx, (ID3D11Resource*)rt.read, (ID3D11Resource*)s.hdrCopy);
    if (SUCCEEDED(ID3D11DeviceContext_Map(s.ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) {
        for (i = 0; i < s.w * s.h; i++) {
            const unsigned short* at = (const unsigned short*)((char*)m.pData + i / s.w * m.RowPitch) + i % s.w * 4;
            if (act.pixel[i].own != 1 || act.pixel[i].edge) continue;
            seen++;
            worst = max(worst, fabs(from_half(at[0]) - 0.18 * max(0, 1 + act.pixel[i].want[0] / 32)));
            worst = max(worst, fabs(from_half(at[1]) - 0.18 * max(0, 1 + act.pixel[i].want[1] / 32)));
        }
        ID3D11DeviceContext_Unmap(s.ctx, (ID3D11Resource*)rt.read, 0);
    }
    printf("        %u pixels, error %.5f\n", seen, worst);
    check("a character's own motion is on the screen", seen > 50 && worst < 0.001);
    act_close();
    cam.truth = NULL;
    rt.camera = draw_camera;
    cam_close(&s);
    return g_failed;
}

// Not the code it knows.
static int dlaa_characters_bytes(void)
{
    scene s;
    actor a[ACTORS] = { { 0 } };
    int i, bad = 0;
    a[0].on = 1;
    game_build();
    *game_at(0x643896) = 0x77;
    cam_ini(0, "debug_copy=1");
    load_plugin();
    cam_scene(&s, 320, 180);
    act_open(&s);
    rt.camera = draw_actors;
    check("the helper gets ready", cam_ready(&s, act_eye(0)));
    CloseHandle(open_helper());
    cam.truth = actor_truth;
    stand(&a[0], 0, -60, -40, 330);
    for (i = 0; i < 6; i++) { a[0].at[0] += 6; act_frame(&s, i, a); bad += i && !act_good(0, 1); }
    check("other code in the game: DLAA works, with the camera's motion", !bad && log_has("characters: the code at RVA 0x643894 is not the known one"));
    act_close();
    cam.truth = NULL;
    rt.camera = draw_camera;
    cam_close(&s);
    return g_failed;
}
