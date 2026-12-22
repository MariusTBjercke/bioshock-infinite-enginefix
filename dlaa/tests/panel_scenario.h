// The text and the menu on the number pad (game/panel.c, screen_text.c), part of game_standin.c.
#pragma once

static struct { scene* s; context_state state; int calls; UINT* pixels; } g_look;

// Runs in Present: what the player would see, and what is bound then.
static HRESULT STDMETHODCALLTYPE look_present(IDXGISwapChain* swap, UINT a, UINT b)
{
    scene* s = g_look.s;
    ID3D11Texture2D* t;
    D3D11_MAPPED_SUBRESOURCE m;
    UINT y;
    look(s->ctx, &g_look.state);
    IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void**)&t);
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)s->readback, (ID3D11Resource*)t);
    ID3D11Texture2D_Release(t);
    if (SUCCEEDED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)s->readback, 0, D3D11_MAP_READ, 0, &m))) {
        for (y = 0; y < s->h; y++) memcpy(g_look.pixels + y * s->w, (char*)m.pData + y * m.RowPitch, s->w * 4);
        ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)s->readback, 0);
    }
    g_look.calls++;
    return g_overlayNext(swap, a, b);
}

static void press(int key) { ((void (__cdecl*)(int))(void*)GetProcAddress(g_plugin, "dlaa_panel_press"))(key); }

static void ini_text(const char* key, char* out);
static int saved_on(void)
{
    char path[MAX_PATH];
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    return GetPrivateProfileIntA("roundtrip", "on", -1, path);
}

static void ini_text(const char* key, char* out)
{
    char path[MAX_PATH];
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    GetPrivateProfileStringA("dlaa", key, "", out, 16, path);
}

// Pixels that differ inside and outside the upper left part of the picture.
static void differs(const scene* s, const UINT* a, const UINT* b, int* in, int* out)
{
    UINT x, y;
    *in = *out = 0;
    for (y = 0; y < s->h; y++) for (x = 0; x < s->w; x++)
        if ((a[y * s->w + x] ^ b[y * s->w + x]) & 0xFFFFFF) ++*(x < s->w / 2 && y < s->h / 2 ? in : out);
}

static void save_bmp(const char* name, const scene* s, const UINT* p)
{
    BITMAPFILEHEADER f = { 0x4D42, 54 + s->w * s->h * 4, 0, 0, 54 };
    BITMAPINFOHEADER b = { 40, (LONG)s->w, -(LONG)s->h, 1, 32 };
    char path[MAX_PATH];
    FILE* file;
    sprintf_s(path, MAX_PATH, "%s\\%s.bmp", g_folder, name);
    if (!fopen_s(&file, path, "wb")) { fwrite(&f, 14, 1, file); fwrite(&b, 40, 1, file); fwrite(p, 4, s->w * s->h, file); fclose(file); }
}

static int rt_panel(void)
{
    static untouched before, after;
    enum { W = 1920, H = 1080 };
    scene s;
    context_state plain;
    UINT* clean = (UINT*)malloc(W * H * 4);
    DsfDlss5Frame last = { 0 };
    HANDLE h;
    DWORD helper;
    char text[16], model[16], path[MAX_PATH];
    int i, in, out;
    game_build();
    rt_ini(1, 1000, 100);
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    WritePrivateProfileStringA("roundtrip", "on", NULL, path);       // as in a new installation
    load_plugin();
    rt_scene(&s, W, H);
    remember(&s, &before);
    for (i = 0; i < 30; i++) { frame(&s, 1, NULL); Sleep(10); }
    check("off until the player switches it on: no helper", rt_state() == RT_IDLE && !log_has("helper: started") && saved_on() == -1);
    press(VK_ADD); frame(&s, 1, NULL);
    press(VK_RIGHT); frame(&s, 1, NULL);
    press(VK_ADD); frame(&s, 1, NULL);
    check("switched on in the menu, with an arrow key, and saved", saved_on() == 1);
    check("ready", rt_wait(&s, RT_READY, 15000));
    h = open_helper();
    if (h) CloseHandle(h);
    helper = rt_helper();
    g_look.s = &s;
    g_look.pixels = (UINT*)malloc(W * H * 4);
    g_overlayNext = (present_t)swap_slot(s.swap, 8, (void*)look_present);
    frame(&s, 1, NULL);
    memcpy(clean, g_look.pixels, W * H * 4);
    plain = g_look.state;
    frame(&s, 1, NULL);
    differs(&s, clean, g_look.pixels, &in, &out);
    check("no text without a key", !in && !out);

    press(VK_ADD);
    frame(&s, 1, NULL);
    for (i = 0; i < 40; i++) { frame(&s, 1, NULL); Sleep(15); }
    differs(&s, clean, g_look.pixels, &in, &out);
    check("+ shows the menu in the corner and nothing elsewhere", in > 10000 && !out);
    check("the context at Present is as without it", !memcmp(&plain, &g_look.state, sizeof plain));
    save_bmp("menu", &s, g_look.pixels);

    press(VK_NUMPAD2); frame(&s, 1, NULL);
    press(VK_NUMPAD2); frame(&s, 1, NULL);
    press(VK_NUMPAD4); frame(&s, 1, NULL);
    ini_text("sharpness", text);
    check("sharpness: not below off", !strcmp(text, "0"));
    press(VK_NUMPAD6); frame(&s, 1, NULL);
    ini_text("sharpness", text);
    check("sharpness: one step up is saved", !strcmp(text, "0.1"));
    press(VK_NUMPAD4); frame(&s, 1, NULL);
    press(VK_NUMPAD2); frame(&s, 1, NULL);
    press(VK_NUMPAD6); frame(&s, 1, NULL);
    frame(&s, 1, NULL);
    cam_last(&last);
    ini_text("exposure", text);
    check("lamps: one step down is sent and saved", fabs(last.exposure_scale - 0.05) < 1e-6 && !strcmp(text, "0.05"));
    press(VK_NUMPAD2); frame(&s, 1, NULL);
    press(VK_NUMPAD6); frame(&s, 1, NULL);
    ini_text("preset", model);
    rt_wait(&s, RT_IDLE, 5000);
    check("model: saved, and a new helper starts with it", !strcmp(model, "K") && rt_wait(&s, RT_READY, 15000) && rt_helper() != helper);
    h = open_helper();
    if (h) CloseHandle(h);
    press(VK_NUMPAD2); frame(&s, 1, NULL);
    press(VK_NUMPAD4); frame(&s, 1, NULL);
    check("DLAA: off from the menu, and saved", log_has("roundtrip: switched off") && saved_on() == 0);
    press(VK_ADD); frame(&s, 1, NULL);
    frame(&s, 1, NULL);
    differs(&s, clean, g_look.pixels, &in, &out);
    check("+ closes it, and the picture is clean again", !in && !out);

    swap_slot(s.swap, 8, (void*)g_overlayNext);
    remember(&s, &after);
    check("dxgi.dll and the device are untouched", !memcmp(&before, &after, sizeof before));
    drop_back_buffer(&s);
    check("the text holds no reference on the back buffer", SUCCEEDED(IDXGISwapChain_ResizeBuffers(s.swap, 1, 640, 360, DXGI_FORMAT_R8G8B8A8_UNORM, 0)));
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) Sleep(10);
    return g_failed;
}
