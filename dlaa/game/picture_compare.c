#include "picture_compare.h"
#include <math.h>
#include <string.h>

// Read back in strips, so that it needs little address space.
#define ROWS 64

static double half(uint16_t h)
{
    int e = h >> 10 & 31, m = h & 1023;
    double v = e == 31 ? (m ? 0 : 1e9) : e ? ldexp(1024 + m, e - 25) : ldexp(m, -24);
    return h & 0x8000 ? -v : v;
}

static void compare_rows(const D3D11_MAPPED_SUBRESOURCE* m, UINT width, UINT rows, UINT size, comparison* out)
{
    UINT x, y, i;
    for (y = 0; y < rows; y++) {
        const char* a = (const char*)m[0].pData + y * m[0].RowPitch;
        const char* b = (const char*)m[1].pData + y * m[1].RowPitch;
        if (!memcmp(a, b, (size_t)width * size)) continue;
        for (x = 0; x < width; x++) {
            const char *p = a + x * size, *q = b + x * size;
            if (!memcmp(p, q, size)) continue;
            out->different++;
            for (i = 0; i < size / (size == 8 ? 2 : 4); i++) {
                double d = size == 8 ? half(((const uint16_t*)p)[i]) - half(((const uint16_t*)q)[i])
                                     : (double)((const float*)p)[i] - (double)((const float*)q)[i];
                if (fabs(d) > out->worst) out->worst = fabs(d);
            }
        }
    }
}

int pictures_compare(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* a, ID3D11Texture2D* b, comparison* out)
{
    ID3D11Texture2D *from[2], *strip[2] = { NULL, NULL };
    D3D11_TEXTURE2D_DESC d, other;
    D3D11_MAPPED_SUBRESOURCE m[2];
    UINT y, height, size;
    int i, ok;
    memset(out, 0, sizeof *out);
    from[0] = a;
    from[1] = b;
    ID3D11Texture2D_GetDesc(a, &d);
    ID3D11Texture2D_GetDesc(b, &other);
    if (d.Width != other.Width || d.Height != other.Height || d.Format != other.Format) return 0;
    if (d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT && d.Format != DXGI_FORMAT_R32_FLOAT) return 0;
    size = d.Format == DXGI_FORMAT_R32_FLOAT ? 4 : 8;
    height = d.Height;
    out->pixels = d.Width * height;
    d.Height = ROWS;
    d.MipLevels = d.ArraySize = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = d.MiscFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ok = SUCCEEDED(ID3D11Device_CreateTexture2D(device, &d, NULL, &strip[0])) &&
         SUCCEEDED(ID3D11Device_CreateTexture2D(device, &d, NULL, &strip[1]));
    for (y = 0; ok && y < height; y += ROWS) {
        UINT rows = height - y < ROWS ? height - y : ROWS;
        D3D11_BOX box = { 0, 0, 0, 0, 0, 1 };
        box.top = y; box.right = d.Width; box.bottom = y + rows;
        for (i = 0; i < 2; i++)
            ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource*)strip[i], 0, 0, 0, 0, (ID3D11Resource*)from[i], 0, &box);
        ok = SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource*)strip[0], 0, D3D11_MAP_READ, 0, &m[0]));
        if (!ok) break;
        ok = SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource*)strip[1], 0, D3D11_MAP_READ, 0, &m[1]));
        if (ok) {
            compare_rows(m, d.Width, rows, size, out);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource*)strip[1], 0);
        }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource*)strip[0], 0);
    }
    for (i = 0; i < 2; i++) if (strip[i]) ID3D11Texture2D_Release(strip[i]);
    return ok;
}
