// The sharpening after DLSS (game/small_scene.hlsl, "sharpen"), part of game_standin.c. The helper only copies,
// so the picture that comes out is the sharpened one of the picture that went in.
#pragma once

static void draw_sharp(scene* s)
{
    UINT x, y, i, mix = 12345;
    for (y = 0; y < s->h; y++) for (x = 0; x < s->w; x++) {
        unsigned short* p = rt.pixels + (y * s->w + x) * 4;
        for (i = 0; i < 4; i++) {
            float v;
            mix = mix * 1664525u + 1013904223u;
            v = (mix >> 16 & 1023) / 1023.0f;
            v = x < s->w / 2 ? v * v * v * 8 : 0.25f;          // detail from dark to bright, and a flat half
            if (x == s->w - 20 && y == 20) v = 400;            // with a lamp of one pixel in it
            p[i] = to_half(v);
        }
    }
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->hdrCopy, 0, NULL, rt.pixels, s->w * 8, 0);
}

static void sharp_in(const scene* s, int x, int y, double* c)
{
    const unsigned short* p;
    double top;
    int i;
    x = max(0, min((int)s->w - 1, x)); y = max(0, min((int)s->h - 1, y));
    p = rt.pixels + (y * s->w + x) * 4;
    for (i = 0; i < 3; i++) c[i] = from_half(p[i]);
    top = 1 + max(c[0], max(c[1], c[2]));
    for (i = 0; i < 3; i++) c[i] /= top;
}

static double sharp_light(const double* c) { return (c[0] + 2 * c[1] + c[2]) / 4; }

static void sharp_want(const scene* s, int x, int y, double sharpness, double* out)
{
    static const int k_at[9][2] = { { 0, 0 }, { 0, -1 }, { -1, 0 }, { 1, 0 }, { 0, 1 }, { 0, -2 }, { -2, 0 }, { 2, 0 }, { 0, 2 } };
    double c[9][3], l[9], low = 1, high = 0, mean = 0, want, top = 0, now = 0, most;
    int i, k;
    for (k = 0; k < 9; k++) {
        sharp_in(s, x + k_at[k][0], y + k_at[k][1], c[k]);
        l[k] = sharp_light(c[k]);
        if (k) mean += l[k] * (k < 5 ? 2 : 1) / 12;
        if (k < 5) { low = min(low, l[k]); high = max(high, l[k]); for (i = 0; i < 3; i++) top = max(top, c[k][i]); }
    }
    want = l[0] + 1.5 * sharpness * (l[0] - mean);
    want = max(low - sharpness * (high - low) / 4, min(high + sharpness * (high - low) / 4, want));
    want = max(want, 0.7 * low);
    for (i = 0; i < 3; i++) { out[i] = c[0][i] * want / max(l[0], 1e-6); now = max(now, out[i]); }
    most = 1.25 * top / (1 - top);
    most /= 1 + most;
    for (i = 0; i < 3; i++) out[i] = out[i] * min(1, most / max(now, 1e-6)) / (1 - min(now, most));
}

static int sharp(void)
{
    enum { W = 640, H = 360 };
    static const double k_steps[] = { 0.5, 1 };
    scene s;
    D3D11_MAPPED_SUBRESOURCE m;
    char path[MAX_PATH];
    HANDLE h;
    int step, x, y, i;
    game_build();
    rt_ini(1, 1000, 100);
    sprintf_s(path, MAX_PATH, "%s\\bioshock_infinite_dlaa.ini", g_folder);
    WritePrivateProfileStringA("dlaa", "sharpness", "0.5", path);
    load_plugin();
    rt_scene(&s, W, H);
    rt.camera = draw_sharp;
    check("ready", rt_wait(&s, RT_READY, 15000));
    h = open_helper();
    if (h) CloseHandle(h);
    for (step = 0; step < 2; step++) {
        double worst = 0, changed = 0, flat = 0, lamp = 0;
        int alpha = 0;
        if (step) {                                        // in the menu, from 0.5 to the end and one too many
            press(VK_ADD); frame(&s, 1, NULL);
            for (i = 0; i < 2; i++) { press(VK_NUMPAD2); frame(&s, 1, NULL); }
            for (i = 0; i < 6; i++) { press(VK_NUMPAD6); frame(&s, 1, NULL); }
        }
        rt.same_state = 1;
        frame(&s, 1, NULL);
        check("the context is as it was", rt.same_state);
        if (FAILED(ID3D11DeviceContext_Map(s.ctx, (ID3D11Resource*)rt.read, 0, D3D11_MAP_READ, 0, &m))) return 1;
        for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
            const unsigned short *got = (const unsigned short*)((const char*)m.pData + y * m.RowPitch) + x * 4, *was = rt.pixels + (y * W + x) * 4;
            double want[3];
            sharp_want(&s, x, y, k_steps[step], want);
            alpha += got[3] != was[3];
            for (i = 0; i < 3; i++) {
                double g = from_half(got[i]), d = fabs(g - want[i]) / (want[i] + 0.01);
                if (x == W - 20 && y == 20) { lamp = g; continue; }
                worst = max(worst, d);
                changed += fabs(g - from_half(was[i])) / (W * H);
                if (x > W / 2 + 2 && (abs(x - W + 20) > 2 || abs(y - 20) > 2)) flat = max(flat, fabs(g - 0.25));
            }
        }
        ID3D11DeviceContext_Unmap(s.ctx, (ID3D11Resource*)rt.read, 0);
        printf("        sharpness %g: off by %.5f at most, mean change %.4f, lamp of 400 is %.0f\n", k_steps[step], worst, changed, lamp);
        check("every pixel is as calculated", worst < 0.005 && changed > 0.01);
        check("flat stays flat, alpha stays, and the lamp grows by a quarter at most", flat < 0.0005 && !alpha && lamp > 390 && lamp < 505);
    }
    for (i = 0; i < 10; i++) { press(VK_NUMPAD4); frame(&s, 1, NULL); }
    rt.camera = NULL;
    rt.exact = rt.wrong = 0;
    for (i = 0; i < 5; i++) frame(&s, 1, NULL);
    check("off again: every bit the same", rt.exact == 5 && !rt.wrong);
    rt_switch(2);
    for (i = 0; i < 500 && rt_state() != RT_IDLE; i++) { frame(&s, 1, NULL); Sleep(5); }
    check("nothing went wrong on the way", !log_has("sharpen"));
    return g_failed;
}
