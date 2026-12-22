#include "screen_text.h"
#include "context_state.h"
#include <string.h>
// Made from screen_text.hlsl by build-game.ps1
#include "screen_text_corner.h"
#include "screen_text_text.h"

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)
#define MOST_LINES 12

static struct {
    ID3D11Device* device;      // not referenced, only compared
    ID3D11VertexShader* corner;
    ID3D11PixelShader* pixel;
    ID3D11Buffer* constants;
    ID3D11BlendState* blend;
    ID3D11DepthStencilState* depth;
    ID3D11RasterizerState* raster;
    ID3D11Texture2D* letters;
    ID3D11ShaderResourceView* view;
    UINT width, height;        // of the texture
    UINT used_w, used_h;       // the box
    UINT screen_h;             // what the letters were made for
    char text[1024];
} g_t;

static void close_all(void)
{
    DROP(g_t.corner); DROP(g_t.pixel); DROP(g_t.constants); DROP(g_t.blend); DROP(g_t.depth); DROP(g_t.raster);
    DROP(g_t.view); DROP(g_t.letters);
    memset(&g_t, 0, sizeof g_t);
}

static int open_all(ID3D11Device* device)
{
    D3D11_BUFFER_DESC b = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_BLEND_DESC blend = { 0 };
    D3D11_DEPTH_STENCIL_DESC depth = { 0 };
    D3D11_RASTERIZER_DESC raster = { 0 };
    if (g_t.device == device) return g_t.raster != NULL;
    close_all();
    g_t.device = device;
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blend.RenderTarget[0].DestBlend = blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    blend.RenderTarget[0].BlendOp = blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
    depth.FrontFace.StencilFailOp = depth.FrontFace.StencilDepthFailOp = depth.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    depth.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    depth.BackFace = depth.FrontFace;
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    return SUCCEEDED(ID3D11Device_CreateVertexShader(device, k_screen_text_corner, sizeof k_screen_text_corner, NULL, &g_t.corner)) &&
           SUCCEEDED(ID3D11Device_CreatePixelShader(device, k_screen_text_text, sizeof k_screen_text_text, NULL, &g_t.pixel)) &&
           SUCCEEDED(ID3D11Device_CreateBuffer(device, &b, NULL, &g_t.constants)) &&
           SUCCEEDED(ID3D11Device_CreateBlendState(device, &blend, &g_t.blend)) &&
           SUCCEEDED(ID3D11Device_CreateDepthStencilState(device, &depth, &g_t.depth)) &&
           SUCCEEDED(ID3D11Device_CreateRasterizerState(device, &raster, &g_t.raster));
}

// The texture only grows: numbers that change twice a second must not make a new one each time.
static int room(ID3D11Device* device, UINT w, UINT h)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    if (g_t.view && w <= g_t.width && h <= g_t.height) return 1;
    DROP(g_t.view); DROP(g_t.letters);
    d.Width = max(w + w / 4, g_t.width); d.Height = max(h, g_t.height);
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    g_t.width = d.Width; g_t.height = d.Height;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(device, &d, NULL, &g_t.letters)) &&
           SUCCEEDED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource*)g_t.letters, NULL, &g_t.view));
}

static int write_letters(ID3D11Device* device, ID3D11DeviceContext* c, const char* text, UINT screen_h)
{
    int size = max((int)screen_h / 60, 14), line = size * 13 / 10, edge = size / 2, count = 0, width = 0, i, ok = 0;
    const char* at[MOST_LINES];
    int length[MOST_LINES];
    BITMAPINFO info = { 0 };
    void* bits = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HFONT font = CreateFontA(-size, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, DEFAULT_PITCH, "Segoe UI");
    HBITMAP map = NULL;
    HGDIOBJ old_font, old_map = NULL;
    if (!dc || !font) goto out;
    old_font = SelectObject(dc, font);
    while (*text && count < MOST_LINES) {
        const char* end = strchr(text, '\n');
        SIZE s = { 0, 0 };
        at[count] = text;
        length[count] = end ? (int)(end - text) : (int)strlen(text);
        GetTextExtentPoint32A(dc, text, length[count], &s);
        width = max(width, (int)s.cx);
        text += length[count++] + (end ? 1 : 0);
    }
    g_t.used_w = (UINT)(width + 2 * edge);
    g_t.used_h = (UINT)(count * line + 2 * edge);
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = (LONG)g_t.used_w;
    info.bmiHeader.biHeight = -(LONG)g_t.used_h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    map = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (map && bits) {
        D3D11_BOX box = { 0, 0, 0, 0, 0, 1 };
        box.right = g_t.used_w; box.bottom = g_t.used_h;
        old_map = SelectObject(dc, map);
        SetBkMode(dc, TRANSPARENT);
        for (i = 0; i < count; i++) {
            SetTextColor(dc, at[i][0] == '>' ? RGB(255, 208, 96) : RGB(235, 235, 235));
            TextOutA(dc, edge, edge + i * line, at[i], length[i]);
        }
        GdiFlush();
        ok = room(device, g_t.used_w, g_t.used_h);
        if (ok) ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g_t.letters, 0, &box, bits, g_t.used_w * 4, 0);
        SelectObject(dc, old_map);
    }
    SelectObject(dc, old_font);
out:
    if (map) DeleteObject(map);
    if (font) DeleteObject(font);
    if (dc) DeleteDC(dc);
    return ok;
}

static void draw_box(ID3D11DeviceContext* c, ID3D11RenderTargetView* to, UINT screen_h)
{
    static const float one[4] = { 1, 1, 1, 1 };
    context_state s;
    D3D11_VIEWPORT v = { 0 };
    float corner[4] = { 0 };
    v.TopLeftX = v.TopLeftY = corner[0] = corner[1] = (float)(screen_h / 45);
    v.Width = (float)g_t.used_w; v.Height = (float)g_t.used_h; v.MaxDepth = 1;
    ID3D11DeviceContext_UpdateSubresource(c, (ID3D11Resource*)g_t.constants, 0, NULL, corner, 0, 0);
    context_save(c, &s);
    __try {
        ID3D11DeviceContext_OMSetRenderTargets(c, 1, &to, NULL);
        ID3D11DeviceContext_OMSetBlendState(c, g_t.blend, one, ~0u);
        ID3D11DeviceContext_OMSetDepthStencilState(c, g_t.depth, 0);
        ID3D11DeviceContext_RSSetState(c, g_t.raster);
        ID3D11DeviceContext_RSSetViewports(c, 1, &v);
        ID3D11DeviceContext_IASetInputLayout(c, NULL);
        ID3D11DeviceContext_IASetPrimitiveTopology(c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(c, g_t.corner, NULL, 0);
        ID3D11DeviceContext_HSSetShader(c, NULL, NULL, 0);
        ID3D11DeviceContext_DSSetShader(c, NULL, NULL, 0);
        ID3D11DeviceContext_GSSetShader(c, NULL, NULL, 0);
        ID3D11DeviceContext_PSSetShader(c, g_t.pixel, NULL, 0);
        ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &g_t.constants);
        ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &g_t.view);
        ID3D11DeviceContext_Draw(c, 3, 0);
    }
    __finally { context_restore(c, &s); }
}

void screen_text_draw(ID3D11Device* device, ID3D11DeviceContext* context, IDXGISwapChain* swap, const char* text)
{
    ID3D11Texture2D* back = NULL;
    ID3D11RenderTargetView* to = NULL;
    ID3D11Predicate* predicate = NULL;
    BOOL value = FALSE;
    D3D11_TEXTURE2D_DESC d;
    if (!device || !context || !swap || !*text || !open_all(device)) return;
    if (FAILED(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void**)&back))) return;
    ID3D11Texture2D_GetDesc(back, &d);
    if (strcmp(text, g_t.text) || d.Height != g_t.screen_h) {
        strcpy_s(g_t.text, sizeof g_t.text, text);
        g_t.screen_h = write_letters(device, context, text, d.Height) ? d.Height : 0;
    }
    if (g_t.screen_h && SUCCEEDED(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource*)back, NULL, &to))) {
        ID3D11DeviceContext_GetPredication(context, &predicate, &value);
        if (predicate) ID3D11DeviceContext_SetPredication(context, NULL, FALSE);
        draw_box(context, to, d.Height);
        if (predicate) ID3D11DeviceContext_SetPredication(context, predicate, value);
    }
    DROP(predicate);
    DROP(to);
    DROP(back);
}
