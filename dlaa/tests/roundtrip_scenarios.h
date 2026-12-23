// Scenarios for the round trip through the 64-bit helper (game/roundtrip.c), part of
// game_standin.c. They use the real helper, which only copies; on the software renderer that works
// across processes too. How it goes wrong is made by stopping or freezing that process.
#pragma once
#include "../game/picture_compare.c"

// ---- the helper's file and process --------------------------------------

static void install_helper(const char* folder, const char* name)
{
    char from[MAX_PATH], to[MAX_PATH];
    sprintf_s(to, MAX_PATH, "%s\\dlaa", folder);
    CreateDirectoryA(to, NULL);
    strcat_s(to, MAX_PATH, "\\dsf-dlss5-helper.exe");
    DeleteFileA(to);
    if (!strcmp(name, "rt-missing")) return;
    // DLSS itself: the real file from the test folder, or something else with its name.
    sprintf_s(from, MAX_PATH, "%s\\dlaa\\nvngx_dlss.dll", folder);
    DeleteFileA(from);
    if (!strcmp(name, "dlaa-refused")) {
        char wrong[MAX_PATH];
        sprintf_s(wrong, MAX_PATH, "%s\\bioshock_infinite_dlaa.asi", g_folder);
        CopyFileA(wrong, from, FALSE);
    }
    if (!strcmp(name, "rt-wrong")) GetModuleFileNameA(NULL, from, MAX_PATH);   // a program that ends at once
    else sprintf_s(from, MAX_PATH, "%s\\dlaa\\dsf-dlss5-helper.exe", g_folder);
    CopyFileA(from, to, FALSE);
}

// After a scenario has ended: none of the helpers it named may be left.
// Windows gives the numbers of ended processes to new ones, so the file is looked at too: nothing else is stopped.
static int helper_left(const char* text, const char* out_path)
{
    char own[MAX_PATH], path[MAX_PATH];
    int left = 0;
    DWORD n;
    strcpy_s(own, MAX_PATH, out_path);
    strcpy_s(strrchr(own, '\\') + 1, MAX_PATH - (strrchr(own, '\\') + 1 - own), "dlaa\\dsf-dlss5-helper.exe");
    while (text && (text = strstr(text, "helper process ")) != NULL) {
        HANDLE h;
        text += 15;
        h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, strtoul(text, NULL, 10));
        if (!h) continue;
        n = MAX_PATH;
        if (!QueryFullProcessImageNameA(h, 0, path, &n) || _stricmp(path, own)) { CloseHandle(h); continue; }
        if (WaitForSingleObject(h, 3000) == WAIT_TIMEOUT) { printf("  FAIL  a helper is left\n"); TerminateProcess(h, 1); left = 1; }
        CloseHandle(h);
    }
    return left;
}

static void rt_switch(int on) { ((void (__cdecl*)(int))(void*)GetProcAddress(g_plugin, "dlaa_roundtrip_switch"))(on); }
static int rt_state(void) { return ((int (__cdecl*)(void))(void*)GetProcAddress(g_plugin, "dlaa_roundtrip_state"))(); }
static DWORD rt_helper(void) { return ((DWORD (__cdecl*)(void))(void*)GetProcAddress(g_plugin, "dlaa_roundtrip_helper"))(); }
enum { RT_IDLE, RT_STARTING, RT_READY, RT_CLOSING };

static HANDLE open_helper(void)
{
    DWORD id = rt_helper();
    printf("        helper process %lu\n", id);
    fflush(stdout);
    return OpenProcess(PROCESS_TERMINATE | PROCESS_SUSPEND_RESUME | SYNCHRONIZE, FALSE, id);
}

static void freeze(HANDLE process, int on)
{
    typedef LONG (NTAPI *change_t)(HANDLE);
    change_t f = (change_t)(void*)GetProcAddress(GetModuleHandleA("ntdll.dll"), on ? "NtSuspendProcess" : "NtResumeProcess");
    f(process);
}

// ---- the part of the frame around the insert point ----------------------

static const char k_bloom[] =
    "Texture2D FilterTexture : register(t0); Texture2D SceneDepthTexture : register(t1);\n"
    "float4 main(float4 p : SV_Position) : SV_Target\n"
    "{ return FilterTexture.Load(int3(p.xy * 2, 0)) + SceneDepthTexture.Load(int3(p.xy * 2, 0)).r; }\n";
static ID3DBlob* g_bloomCode;

static struct {
    game_state state, other;               // the shader of the insert point, and another one
    ID3D11Texture2D *half, *depth, *read;
    ID3D11RenderTargetView* target;
    ID3D11ShaderResourceView* view[2];
    ID3D11Predicate* predicate;
    unsigned short* pixels;                // what the game drew: other bits in every frame
    void (*camera)(scene* s);              // dlaa_scenarios.h: the camera, depth and stencil
    void (*seen)(void);                    // small_scenarios.h: at the draw of the insert point
    int up, exact, wrong, same_state, frames, tamper;
    double longest;                        // time in the hook, ms
} rt;

typedef struct {
    void *vs, *ps, *layout, *view[128], *target[8], *depth, *vb[4], *ib, *vscb[14], *pscb[14], *sampler[16], *blend, *zstate, *raster, *predicate;
    UINT stride[4], offset[4], ib_offset, mask, ref, viewports, scissors;
    float factor[4];
    int topology, ib_format, value;
    D3D11_VIEWPORT viewport[4];
    D3D11_RECT scissor[4];
} context_state;
static context_state g_before, g_seen;
static scene* g_scene;

static void drop_all(void** p, int n) { while (n--) if (p[n]) IUnknown_Release((IUnknown*)p[n]); }

static void look(ID3D11DeviceContext* c, context_state* o)
{
    memset(o, 0, sizeof *o);
    ID3D11DeviceContext_VSGetShader(c, (ID3D11VertexShader**)&o->vs, NULL, NULL);
    ID3D11DeviceContext_PSGetShader(c, (ID3D11PixelShader**)&o->ps, NULL, NULL);
    ID3D11DeviceContext_IAGetInputLayout(c, (ID3D11InputLayout**)&o->layout);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 128, (ID3D11ShaderResourceView**)o->view);
    ID3D11DeviceContext_OMGetRenderTargets(c, 8, (ID3D11RenderTargetView**)o->target, (ID3D11DepthStencilView**)&o->depth);
    ID3D11DeviceContext_IAGetVertexBuffers(c, 0, 4, (ID3D11Buffer**)o->vb, o->stride, o->offset);
    ID3D11DeviceContext_IAGetIndexBuffer(c, (ID3D11Buffer**)&o->ib, (DXGI_FORMAT*)&o->ib_format, &o->ib_offset);
    ID3D11DeviceContext_VSGetConstantBuffers(c, 0, 14, (ID3D11Buffer**)o->vscb);
    ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 14, (ID3D11Buffer**)o->pscb);
    ID3D11DeviceContext_PSGetSamplers(c, 0, 16, (ID3D11SamplerState**)o->sampler);
    ID3D11DeviceContext_OMGetBlendState(c, (ID3D11BlendState**)&o->blend, o->factor, &o->mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, (ID3D11DepthStencilState**)&o->zstate, &o->ref);
    ID3D11DeviceContext_RSGetState(c, (ID3D11RasterizerState**)&o->raster);
    ID3D11DeviceContext_GetPredication(c, (ID3D11Predicate**)&o->predicate, &o->value);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, (D3D11_PRIMITIVE_TOPOLOGY*)&o->topology);
    o->viewports = o->scissors = 4;
    ID3D11DeviceContext_RSGetViewports(c, &o->viewports, o->viewport);
    ID3D11DeviceContext_RSGetScissorRects(c, &o->scissors, o->scissor);
    drop_all(&o->vs, 3); drop_all(o->view, 128); drop_all(o->target, 8); drop_all(&o->depth, 1); drop_all(o->vb, 4);
    drop_all(&o->ib, 1); drop_all(o->vscb, 14); drop_all(o->pscb, 14); drop_all(o->sampler, 16); drop_all(&o->blend, 4);
}

static void at_draw(void) { look(g_scene->ctx, &g_seen); if (rt.seen) rt.seen(); }

// Another program's hook on CopyResource, which spoils one pixel of what comes back.
typedef void (STDMETHODCALLTYPE *copy_t)(ID3D11DeviceContext*, ID3D11Resource*, ID3D11Resource*);
static copy_t g_copyNext;
static void STDMETHODCALLTYPE spoil_copy(ID3D11DeviceContext* c, ID3D11Resource* to, ID3D11Resource* from)
{
    static const unsigned short pixel[4] = { 0x4000, 0x4000, 0x4000, 0x4000 };   // 2.0
    static const D3D11_BOX box = { 5, 100, 0, 6, 101, 1 };
    g_copyNext(c, to, from);
    if (rt.tamper && to == (ID3D11Resource*)g_scene->hdrCopy) ID3D11DeviceContext_UpdateSubresource(c, to, 0, &box, pixel, 8, 0);
}

// The comparison itself, on two textures that differ in one pixel of the last, short strip.
static int comparison_finds_one(scene* s)
{
    static const unsigned short pixel[4] = { 0, 0x4000, 0, 0 };   // 2.0 in green
    static const D3D11_BOX box = { 17, 99, 0, 18, 100, 1 };
    D3D11_TEXTURE2D_DESC d = { 40, 100, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    D3D11_SUBRESOURCE_DATA zero = { calloc(40 * 100, 8), 40 * 8, 0 };
    ID3D11Texture2D *a = NULL, *b = NULL;
    comparison same = { 0 }, one = { 0 };
    int ok = zero.pSysMem && SUCCEEDED(ID3D11Device_CreateTexture2D(s->dev, &d, &zero, &a)) &&
             SUCCEEDED(ID3D11Device_CreateTexture2D(s->dev, &d, &zero, &b)) && pictures_compare(s->dev, s->ctx, a, b, &same);
    if (ok) {
        ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)b, 0, &box, pixel, 8, 0);
        ok = pictures_compare(s->dev, s->ctx, a, b, &one);
    }
    DROP(a);
    DROP(b);
    free((void*)zero.pSysMem);
    return ok && same.pixels == 4000 && !same.different && one.different == 1 && one.worst == 2.0;
}

static void rt_part(scene* s)
{
    ID3D11DeviceContext* c = s->ctx;
    D3D11_MAPPED_SUBRESOURCE m;
    UINT i, y, words = s->w * s->h * 4, mix = 2166136261u * (UINT)(s->frame + 1);
    double t;
    int same = 1;

    for (i = 0; i < words; i++) { mix = mix * 1664525u + 1013904223u; rt.pixels[i] = (unsigned short)(mix >> 16 & 0xBFFF); }
    if (rt.predicate) ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)s->hdrCopy, 0, NULL, rt.pixels, s->w * 8, 0);
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)rt.depth, 0, NULL, rt.pixels, s->w * 4, 0);

    if (rt.camera) rt.camera(s);

    // An earlier draw with another shader leaves its textures behind.
    ID3D11DeviceContext_OMSetRenderTargets(c, 1, &rt.target, NULL);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->zOff, 3);
    viewport(c, s->w / 2, s->h / 2, 1);
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&rt.other + 8);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);

    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&rt.state + 8);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 2, rt.view);
    if (rt.predicate) ID3D11DeviceContext_SetPredication(c, rt.predicate, FALSE);
    look(c, &g_before);
    g_atDraw = at_draw;
    g_drawArguments = 0;
    t = now();
    if (rt.up) GAME(game_draw_up_t, 0x218)(&g_renderer, NULL, 1, 2, 3, 4, 5, 6, 7, 8);
    else GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 1, 2, 3, 4, 5, 6, 7, 8, 9);
    t = (now() - t) * 1000;
    g_atDraw = NULL;
    if (t > rt.longest) rt.longest = t;
    if (memcmp(&g_before, &g_seen, sizeof g_before) || g_drawArguments != (rt.up ? 87654321u : 987654321u)) rt.same_state = 0;
    if (rt.predicate) ID3D11DeviceContext_SetPredication(c, NULL, FALSE);
    // The game copies and draws with the same shader again: only the first draw counts.
    GAME(set_state_t, 0x134)(&g_renderer, NULL, (char*)&rt.state + 8);
    GAME(game_draw_t, 0x1FC)(&g_renderer, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0);

    ID3D11DeviceContext_CopyResource(c, (ID3D11Resource*)rt.read, (ID3D11Resource*)s->hdrCopy);
    if (SUCCEEDED(ID3D11DeviceContext_Map(c, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) {
        for (y = 0; same && y < s->h; y++)
            same = !memcmp((char*)m.pData + y * m.RowPitch, rt.pixels + y * s->w * 4, s->w * 8);
        ID3D11DeviceContext_Unmap(c, (ID3D11Resource*)rt.read, 0);
    }
    else same = 0;
    if (same) rt.exact++; else rt.wrong++;
    rt.frames++;
}

static void rt_textures(scene* s)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    d.Width = s->w; d.Height = s->h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R32_FLOAT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &rt.depth);
    ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)s->hdrCopy, NULL, &rt.view[0]);
    ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)rt.depth, NULL, &rt.view[1]);
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &rt.read);
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET; d.CPUAccessFlags = 0;
    d.Width /= 2; d.Height /= 2;
    ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &rt.half);
    ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)rt.half, NULL, &rt.target);
    rt.pixels = (unsigned short*)malloc((size_t)s->w * s->h * 8);
}

static void rt_drop_textures(void)
{
    DROP(rt.depth); DROP(rt.view[0]); DROP(rt.view[1]); DROP(rt.read); DROP(rt.half); DROP(rt.target);
    free(rt.pixels);
    rt.pixels = NULL;
}

static void rt_scene(scene* s, UINT w, UINT h)
{
    create_device(s, w, h);
    create_scene(s);
    rt.state.vs = rt.other.vs = s->vsQuad;
    rt.state.ps = (ID3D11PixelShader*)((char*)make_shader(0x20, CODE(g_bloomCode)) - 4);
    rt.other.ps = s->psHud;
    rt_textures(s);
    rt.same_state = 1;
    g_scene = s;
    s->before_tone = rt_part;
}

static ULONG rt_destroy(scene* s, ULONG* a, ULONG* b)
{
    rt_drop_textures();
    DROP(rt.state.ps);
    DROP(rt.predicate);
    return destroy(s, a, b);
}

// The game's shader is not ours to have here, so the ini names the stand-in's.
static void rt_ini(int enabled, int timeout, int min_free)
{
    char path[MAX_PATH];
    unsigned long long hash = 14695981039346656037ull;
    ID3DBlob* errors = NULL;
    const unsigned char* p;
    SIZE_T n;
    FILE* f;
    if (FAILED(D3DCompile(k_bloom, sizeof k_bloom - 1, NULL, NULL, NULL, "main", "ps_5_0", 0, 0, &g_bloomCode, &errors))) exit(1);
    p = (const unsigned char*)ID3D10Blob_GetBufferPointer(g_bloomCode);
    for (n = ID3D10Blob_GetBufferSize(g_bloomCode); n--; p++) hash = (hash ^ *p) * 1099511628211ull;
    write_ini(1, 0, 100);
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    if (fopen_s(&f, path, "a")) return;
    fprintf(f, "on=1\nbypass=1\nkey=0\ntimeout_ms=%d\nretry_seconds=1\nmin_free_mb=%d\nshader=%016llx\n", timeout, min_free, hash);   // still [roundtrip]
    fclose(f);
    WritePrivateProfileStringA("roundtrip", "enabled", enabled ? "1" : "0", path);
}

static int rt_wait(scene* s, int state, int ms)
{
    double end = now() + ms / 1000.0;
    while (now() < end) {
        if (rt_state() == state) return 1;
        frame(s, 1, NULL);
        Sleep(5);
    }
    return 0;
}

static int log_count(const char* what)
{
    char path[MAX_PATH];
    char* p;
    int n;
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.log", g_folder);
    p = read_file(path);
    n = count_of(p, what);
    free(p);
    return n;
}

// ---- it works -----------------------------------------------------------

static int rt_works(void)
{
    static untouched before, after;
    scene s;
    ULONG a, b, dev_refs, ctx_refs;
    D3D11_QUERY_DESC q = { D3D11_QUERY_OCCLUSION_PREDICATE, 0 };
    DWORD helper;
    HANDLE h;
    void** table;
    char* full;
    int i;
    game_build();
    rt_ini(1, 1000, 100);
    load_plugin();
    rt_scene(&s, 640, 360);
    table = *(void***)s.ctx;
    remember(&s, &before);
    dev_refs = refs(s.dev);
    ctx_refs = refs(s.ctx);
    check("the three slots for the insert point are hooked", log_has("hook: set shader state") && log_has("hook: draw indexed from memory"));
    check("the helper gets ready while the game goes on", rt_wait(&s, RT_READY, 15000));
    printf("        longest time in the hook while it started: %.2f ms\n", rt.longest);
    check("the game did not wait for that", rt.longest < 50);
    h = open_helper();
    helper = rt_helper();
    rt.exact = rt.wrong = rt.frames = 0;
    for (i = 0; i < 40; i++) { rt.up = i & 1; frame(&s, 1, NULL); }
    check("40 frames through both draw functions, every bit the same", rt.exact == 40 && !rt.wrong);
    check("the insert point is found by its shader, with the right textures",
          log_has("insert point: found in DrawIndexedPrimitive; slot 0 640x360 format 10") && log_has("the first frame came back"));
    check("the context's state and the draw's arguments are untouched", rt.same_state);

    // With a predicate that says "skip": our copies must run all the same, and it must stay bound.
    ID3D11Device_CreatePredicate(s.dev, &q, &rt.predicate);
    ID3D11DeviceContext_Begin(s.ctx, (ID3D11Asynchronous*)rt.predicate);
    ID3D11DeviceContext_End(s.ctx, (ID3D11Asynchronous*)rt.predicate);
    for (i = 0; i < 3; i++) frame(&s, 1, NULL);
    check("the same with a predicate that skips copies", !rt.wrong && rt.same_state && g_before.predicate);
    DROP(rt.predicate);

    // The trace key: a trace with our copies in it, and the comparison in the frame after.
    request();
    for (i = 0; i < 200 && (state() || i < 5); i++) { frame(&s, 2, NULL); if (state() == 3) Sleep(10); }
    full = trace_file("frame.txt");
    check("a trace with the round trip on shows its three copies", full && count_of(full, "CopyResource") == 3 + 2 &&
          count_of(full, "by=bioshock_infinite_dlaa.asi") == 3);
    free(full);
    check("the comparison finds no difference", log_has("picture before and after: 0 of 230400 pixels differ, largest difference 0") &&
          log_has("helper's texture: 0 of 230400 pixels differ"));
    check("the comparison finds one wrong pixel", comparison_finds_one(&s));
    // The same through the round trip. On a graphics card Windows draws with other functions than
    // the one hooked here, so only in software.
    if (!g_hardware) {
        // A jump in the function itself: Windows changes the slots of the context's table while it draws.
        ID3D11DeviceContext_Flush(s.ctx);
        g_copyNext = (copy_t)jump_hook((*(void***)s.ctx)[47], (void*)spoil_copy);
        rt.tamper = 1;
        request();
        for (i = 0; i < 200 && (state() || i < 5); i++) { frame(&s, 1, NULL); if (state() == 3) Sleep(10); }
        rt.tamper = 0;
        check("and it finds a single wrong pixel", log_has("picture before and after: 1 of 230400 pixels differ"));
    }
    rt.wrong = 0;

    // The key, and a resize.
    rt_switch(0);
    i = rt.frames;
    rt.longest = 0;
    while (rt.frames < i + 5) frame(&s, 1, NULL);
    check("switched off: nothing is sent, the helper stays", rt_helper() == helper && rt.longest < 5);
    rt_switch(1);
    for (i = 0; i < 5; i++) frame(&s, 1, NULL);
    check("switched on again: the same helper goes on", rt_helper() == helper && rt_state() == RT_READY && !rt.wrong);
    drop_back_buffer(&s);
    rt_drop_textures();
    g_resized = E_FAIL;
    GAME(resize_t, 0x114)(&g_renderer, NULL, &s.view, 320, 180, 0);
    check("the game can resize its back buffer", SUCCEEDED(g_resized));
    DROP(s.hdrTex); DROP(s.hdrCopy); DROP(s.hdr); DROP(s.hdrSrv); DROP(s.depthTex); DROP(s.dsv); DROP(s.depthSrv); DROP(s.readback);
    {
        scene n;
        // Only the textures in the new size; the rest of the scene stays.
        D3D11_TEXTURE2D_DESC d = { 0 };
        D3D11_DEPTH_STENCIL_VIEW_DESC dv = { 0 };
        n = s; n.w = n.view.width = 320; n.h = n.view.height = 180;
        d.Width = n.w; d.Height = n.h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ID3D11Device_CreateTexture2D(n.dev, &d, NULL, &n.hdrTex);
        ID3D11Device_CreateTexture2D(n.dev, &d, NULL, &n.hdrCopy);
        ID3D11Device_CreateRenderTargetView(n.dev, (ID3D11Resource*)n.hdrTex, NULL, &n.hdr);
        ID3D11Device_CreateShaderResourceView(n.dev, (ID3D11Resource*)n.hdrTex, NULL, &n.hdrSrv);
        d.Format = DXGI_FORMAT_R24G8_TYPELESS; d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        ID3D11Device_CreateTexture2D(n.dev, &d, NULL, &n.depthTex);
        dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        ID3D11Device_CreateDepthStencilView(n.dev, (ID3D11Resource*)n.depthTex, &dv, &n.dsv);
        s = n;
    }
    back_buffer(&s);
    rt_textures(&s);
    rt_wait(&s, RT_IDLE, 5000);
    check("after it a new session starts in the new size", rt_wait(&s, RT_READY, 15000) && log_has("ready, 320x180"));
    if (h) CloseHandle(h);
    h = open_helper();
    if (h) CloseHandle(h);
    rt.exact = rt.wrong = 0;
    for (i = 0; i < 10; i++) frame(&s, 1, NULL);
    check("and the picture is still the same", rt.exact == 10 && rt_state() == RT_READY && !log_has("scene colour does not have"));

    // Textures that are not what we expect.
    s.view.width = 300;
    for (i = 0; i < 3; i++) frame(&s, 1, NULL);
    check("a scene of another size than the back buffer is left alone", !rt.wrong && log_has("scene colour does not have the expected size"));
    s.view.width = 320;

    remember(&s, &after);
    check("dxgi.dll, the device and the context's table are untouched", !memcmp(&before, &after, sizeof before) && *(void***)s.ctx == table);
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    ID3D11DeviceContext_Flush(s.ctx);
    check("switched off for good: no helper", rt_state() == RT_IDLE && !rt_helper() && log_has("wait median"));
    check("and no references left on device and context", refs(s.ctx) == ctx_refs && refs(s.dev) <= dev_refs);
    check("everything is released", !rt_destroy(&s, &a, &b) && !a && !b);
    return g_failed;
}

static int rt_off(void)
{
    scene s;
    ULONG a, b;
    int i;
    game_build();
    rt_ini(0, 100, 100);
    load_plugin();
    rt_scene(&s, 320, 180);
    for (i = 0; i < 20; i++) frame(&s, 1, NULL);
    check("off: the three slots are the game's own", *game_slot_at(0x134) == game_at(0x650CA0) &&
          *game_slot_at(0x1FC) == game_at(0x6471E0) && *game_slot_at(0x218) == game_at(0x6472C0));
    check("off: no helper, nothing in the log", !rt_helper() && rt_state() == RT_IDLE && !log_has("roundtrip:") && !log_has("helper:") && !rt.wrong);
    check("everything is released", !rt_destroy(&s, &a, &b));
    return g_failed;
}

// ---- it does not --------------------------------------------------------

// The text on screen keeps its textures for the next time, which is not what is counted here.
static void no_text(void)
{
    char path[MAX_PATH];
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    WritePrivateProfileStringA("screen", "text", "0", path);
}

static int gives_up(const char* reason)
{
    scene s;
    ULONG a, b;
    int i;
    game_build();
    no_text();
    load_plugin();
    rt_scene(&s, 320, 180);
    for (i = 0; i < 2000 && !log_has("roundtrip: off, the game draws as always"); i++) { frame(&s, 1, NULL); Sleep(10); }
    for (i = 0; i < 20; i++) frame(&s, 1, NULL);
    check("it gives up, and says why once", log_count(reason) == 1 && rt_state() == RT_IDLE);
    check("the game's picture was never touched", rt.frames > 20 && !rt.wrong && rt.same_state);
    check("everything is released", !rt_destroy(&s, &a, &b));
    return g_failed;
}

static int rt_missing(void)
{
    rt_ini(1, 100, 100);
    gives_up("the helper is not there");
    check("and nothing was started", !log_has("helper: started"));
    return g_failed;
}

static int rt_wrong(void)
{
    rt_ini(1, 100, 100);
    gives_up("the helper ended right after its start");
    check("after three more tries", log_count("helper: started") == 4);
    return g_failed;
}

static DWORD WINAPI kill_soon(LPVOID process)
{
    Sleep(100);
    TerminateProcess(process, 1);
    return 0;
}

// More hiccups than it tries again, but with a good while between them, as over a long evening.
static int rt_hiccups(void)
{
    scene s;
    ULONG a, b;
    HANDLE h;
    int k, i, ready = 1;
    game_build();
    rt_ini(1, 1000, 100);
    load_plugin();
    rt_scene(&s, 320, 180);
    for (k = 0; k < 6 && ready; k++) {
        ready = rt_wait(&s, RT_READY, 15000);
        if (!ready) break;
        for (i = 0; i < 620; i++) frame(&s, 1, NULL);
        h = open_helper();
        TerminateProcess(h, 1);
        WaitForSingleObject(h, 2000);
        CloseHandle(h);
        frame(&s, 1, NULL);
    }
    check("six hiccups with 600 good frames between them: a new helper each time", ready && k == 6 && rt_wait(&s, RT_READY, 15000));
    check("it does not give up", !log_has("roundtrip: off, the game draws as always"));
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    check("everything is released", !rt_destroy(&s, &a, &b));
    return g_failed;
}

static int rt_killed(void)
{
    scene s;
    ULONG a, b;
    HANDLE h, t;
    int k, i;
    game_build();
    rt_ini(1, 1000, 100);
    no_text();
    load_plugin();
    rt_scene(&s, 320, 180);
    for (k = 0; k < 4; k++) {
        if (!rt_wait(&s, RT_READY, 15000)) { check("a new helper gets ready", 0); return 1; }
        h = open_helper();
        for (i = 0; i < 3; i++) frame(&s, 1, NULL);
        if (k & 1) {   // between two frames
            TerminateProcess(h, 1);
            WaitForSingleObject(h, 2000);
            frame(&s, 1, NULL);
        }
        else {         // while the game waits for it
            freeze(h, 1);
            t = CreateThread(NULL, 0, kill_soon, h, 0, NULL);
            rt.longest = 0;
            frame(&s, 1, NULL);
            if (!k) check("a helper that dies while the game waits ends the wait at once", rt.longest > 50 && rt.longest < 500);
            WaitForSingleObject(t, INFINITE);
            CloseHandle(t);
        }
        CloseHandle(h);
        rt_wait(&s, RT_IDLE, 5000);
    }
    for (i = 0; i < 150; i++) { frame(&s, 1, NULL); Sleep(10); }
    check("after four dead helpers it stays off", rt_state() == RT_IDLE && log_has("roundtrip: off, the game draws as always") &&
          log_count("helper: started") == 4);
    check("the picture was right in every frame", !rt.wrong && rt.same_state);
    rt_switch(1);
    check("the key tries again", rt_wait(&s, RT_READY, 15000));
    h = open_helper();
    CloseHandle(h);
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    check("everything is released", !rt_destroy(&s, &a, &b));
    return g_failed;
}

static int rt_slow(void)
{
    scene s;
    ULONG a, b;
    HANDLE h;
    int i;
    game_build();
    rt_ini(1, 200, 100);
    load_plugin();
    rt_scene(&s, 320, 180);
    check("the helper is ready", rt_wait(&s, RT_READY, 15000));
    h = open_helper();
    for (i = 0; i < 3; i++) frame(&s, 1, NULL);
    freeze(h, 1);
    rt.longest = 0;
    frame(&s, 1, NULL);
    printf("        a frozen helper cost %.0f ms with timeout_ms=200\n", rt.longest);
    check("the game waits no longer than the limit, once", rt.longest > 150 && rt.longest < 350);
    rt.longest = 0;
    for (i = 0; i < 5; i++) frame(&s, 1, NULL);
    check("the next frames do not wait", rt.longest < 50);
    freeze(h, 0);   // now it does the old frame: too late
    for (i = 0; i < 20; i++) { frame(&s, 1, NULL); Sleep(5); }
    check("a late result reaches no picture", !rt.wrong && rt.same_state && log_has("did not answer in time"));
    rt_wait(&s, RT_IDLE, 5000);
    check("the old helper is gone", WaitForSingleObject(h, 3000) == WAIT_OBJECT_0);
    CloseHandle(h);
    check("and after a pause a new one works", rt_wait(&s, RT_READY, 15000));
    h = open_helper();
    CloseHandle(h);
    for (i = 0; i < 10; i++) frame(&s, 1, NULL);
    check("with the right picture", !rt.wrong && rt_state() == RT_READY);
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    check("everything is released", !rt_destroy(&s, &a, &b));
    return g_failed;
}

static int rt_memory(void)
{
    scene s;
    MEMORYSTATUSEX ms;
    void* block[64];
    HANDLE h;
    int n = 0;
    game_build();
    rt_ini(1, 1000, 1500);
    load_plugin();
    rt_scene(&s, 320, 180);
    check("with enough address space it starts", rt_wait(&s, RT_READY, 15000));
    h = open_helper();
    ms.dwLength = sizeof ms;
    while (n < 64 && GlobalMemoryStatusEx(&ms) && ms.ullAvailVirtual > 1400ull << 20) {
        block[n] = VirtualAlloc(NULL, 64 << 20, MEM_RESERVE, PAGE_NOACCESS);
        if (!block[n]) break;
        n++;
    }
    check("when little is left it stops", rt_wait(&s, RT_IDLE, 9000) && log_has("too little address space is free") &&
          log_has("roundtrip: off"));
    check("and the helper is gone", WaitForSingleObject(h, 3000) == WAIT_OBJECT_0);
    CloseHandle(h);
    rt_switch(1);
    rt_wait(&s, RT_STARTING, 1000);
    rt_wait(&s, RT_IDLE, 3000);
    check("it does not start again as long as that is so", log_count("helper: started") == 1 && !rt.wrong);
    while (n--) VirtualFree(block[n], 0, MEM_RELEASE);
    return g_failed;
}

static int rt_overlay(void)
{
    void* real;
    scene s;
    HANDLE h;
    int i;
    game_build();
    rt_ini(1, 1000, 100);
    load_plugin();
    real = real_present();
    rt_scene(&s, 320, 180);
    check("the Present slot holds the real Present", (*(void***)s.swap)[8] == real);
    hook_like_steam(real, (*(void***)s.swap)[8], (void*)steam_present, (void**)&g_steamNext);
    check("the round trip starts", rt_wait(&s, RT_READY, 15000));
    h = open_helper();
    if (h) CloseHandle(h);
    g_steam = g_endCalls = 0;
    for (i = 0; i < 20; i++) frame(&s, 1, NULL);
    check("the overlay runs once per frame", g_steam == 20 && g_endCalls == 20);
    check("and the picture is right", !rt.wrong && rt.same_state && rt_state() == RT_READY);
    return g_failed;
}

// The game is ended from outside with everything running.
static int rt_exit(void)
{
    scene s;
    game_build();
    rt_ini(1, 1000, 100);
    load_plugin();
    rt_scene(&s, 320, 180);
    check("the helper is ready", rt_wait(&s, RT_READY, 15000));
    open_helper();
    frame(&s, 1, NULL);
    printf("        the game is ended now; the helper has to follow\n");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), (UINT)g_failed);
    return 1;
}

// In the size of the game. Its times mean something with "hardware" only.
static int rt_large(void)
{
    scene s;
    MEMORYSTATUSEX before, after;
    HANDLE h;
    char* log;
    char path[MAX_PATH];
    int i, frames = g_hardware ? 600 : 5;
    game_build();
    rt_ini(1, 1000, 100);
    load_plugin();
    rt_scene(&s, 3840, 2160);
    before.dwLength = after.dwLength = sizeof before;
    frame(&s, 1, NULL);
    GlobalMemoryStatusEx(&before);
    check("ready at 3840x2160", rt_wait(&s, RT_READY, 20000));
    h = open_helper();
    if (h) CloseHandle(h);
    for (i = 0; i < frames; i++) frame(&s, 1, NULL);
    GlobalMemoryStatusEx(&after);
    request();
    for (i = 0; i < 200 && (state() || i < 4); i++) { frame(&s, 1, NULL); if (state() == 3) Sleep(10); }
    check("the picture is the same", !rt.wrong && rt_state() == RT_READY && log_has("picture before and after: 0 of 8294400 pixels differ"));
    printf("        address space used by the round trip: %d MB\n", (int)((LONGLONG)(before.ullAvailVirtual - after.ullAvailVirtual) >> 20));
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.log", g_folder);
    log = read_file(path);
    if (log && strstr(log, "wait median")) printf("        %.*s\n", (int)strcspn(strstr(log, "wait median"), ";"), strstr(log, "wait median"));
    free(log);
    return g_failed;
}
