// Render targets and depth at the end of a pass, as raw files (tools/trace_pictures.py makes PNG).
//
// Memory: a 3840x2160 half-float target is 66 MB, too much to map in this game. The picture is
// read in strips of at most 4 MB through one staging texture, and only every nth pixel is
// written, so the values stay exact. That stalls the GPU for each strip; a traced frame is slow
// anyway, and unlike shrinking with a draw it leaves the pipeline state alone. Depth and
// multisampled textures can only be copied whole, so they go through a texture in video memory.
#include "trace_internal.h"
#include "formats.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STRIP (4u << 20)

typedef struct {
    char magic[4];           // "DLTP"
    UINT version, width, height, format, bytes, step, full_width, full_height, pass, event, resource, depth;
    UINT reserved[3];
} picture_header;

static ID3D11Texture2D* g_strip;
static UINT g_stripW, g_stripH, g_stripFormat;
static int g_taken, g_stopped;

void pictures_begin(void)
{
    g_taken = g_stopped = 0;
}

static void drop_strip(void)
{
    if (g_strip) ID3D11Texture2D_Release(g_strip);
    g_strip = NULL;
}

void pictures_end(void)
{
    drop_strip();
    if (g_cfg.pictures) logf_("trace: %d pictures", g_taken);
}

static ID3D11Texture2D* texture(UINT w, UINT h, UINT format, int staging)
{
    D3D11_TEXTURE2D_DESC d = { 0 };
    ID3D11Texture2D* t = NULL;
    d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = (DXGI_FORMAT)format;
    d.Usage = staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
    d.CPUAccessFlags = staging ? D3D11_CPU_ACCESS_READ : 0;
    return SUCCEEDED(ID3D11Device_CreateTexture2D(g_t.device, &d, NULL, &t)) ? t : NULL;
}

static int enough_memory(void)
{
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatusEx(&ms);
    return (int)(ms.ullAvailVirtual >> 20) >= g_cfg.min_free_mb;
}

void pictures_take(const target* t, int depth, UINT pass)
{
    const resource* r = resource_get(t->resource);
    ID3D11Texture2D* whole = NULL;
    ID3D11Resource* source;
    picture_header h = { { 'D', 'L', 'T', 'P' }, 1 };
    UINT format, bytes, sub = t->sub, rows, y, x, step;
    unsigned char* line;
    char path[MAX_PATH], name[16];
    text_span s = { path, sizeof path, 0 };
    HANDLE f;
    DWORD done;
    int ok = 1;

    if (!g_cfg.pictures || g_stopped || !r || r->dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D) return;
    if (g_taken >= g_cfg.pictures_max || !enough_memory()) {
        logf_("trace: no more pictures (%s)", g_taken >= g_cfg.pictures_max ? "pictures_max" : "memory");
        g_stopped = 1;
        return;
    }
    format = depth ? format_typeless(r->format) : r->samples > 1 ? t->format : r->format;
    bytes = (UINT)format_bytes(format);
    if (!bytes || (depth && r->samples > 1)) {
        logf_("trace: P%03u %s: no picture of %s with %u samples", pass, resource_name(t->resource, name),
              format_name(r->format), r->samples);
        return;
    }
    source = r->object;
    if (depth || r->samples > 1) {
        whole = texture(t->width, t->height, format, 0);
        if (!whole) return;
        if (r->samples > 1)
            CTX->ResolveSubresource(g_t.ctx, (ID3D11Resource*)whole, 0, source, sub, (DXGI_FORMAT)format);
        else
            CTX->CopySubresourceRegion(g_t.ctx, (ID3D11Resource*)whole, 0, 0, 0, 0, source, sub, NULL);
        source = (ID3D11Resource*)whole;
        sub = 0;
    }
    rows = STRIP / (t->width * bytes);
    if (!rows) rows = 1;
    if (rows > t->height) rows = t->height;
    if (!g_strip || g_stripW != t->width || g_stripH != rows || g_stripFormat != format) {
        drop_strip();
        g_strip = texture(t->width, rows, format, 1);
        g_stripW = t->width; g_stripH = rows; g_stripFormat = format;
    }
    step = (t->width + (UINT)g_cfg.picture_width - 1) / (UINT)g_cfg.picture_width;
    h.width = (t->width + step - 1) / step;
    h.height = (t->height + step - 1) / step;
    h.format = format_typeless(t->format);
    h.bytes = bytes; h.step = step; h.full_width = t->width; h.full_height = t->height;
    h.pass = pass; h.event = g_t.event; h.resource = (UINT)t->resource; h.depth = (UINT)depth;
    span_printf(&s, "%s\\pictures\\p%03u_%s_%s.raw", g_t.folder, pass, resource_name(t->resource, name),
                depth ? "depth" : format_name(t->format));
    line = (unsigned char*)malloc(h.width * bytes);
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_strip && line && f != INVALID_HANDLE_VALUE) {
        WriteFile(f, &h, sizeof h, &done, NULL);
        for (y = 0; y < t->height && ok; y += rows) {
            D3D11_BOX box = { 0, y, 0, t->width, min(y + rows, t->height), 1 };
            D3D11_MAPPED_SUBRESOURCE m;
            UINT row;
            CTX->CopySubresourceRegion(g_t.ctx, (ID3D11Resource*)g_strip, 0, 0, 0, 0, source, sub, &box);
            if (FAILED(CTX->Map(g_t.ctx, (ID3D11Resource*)g_strip, 0, D3D11_MAP_READ, 0, &m))) { ok = 0; break; }
            for (row = (y + step - 1) / step * step; row < box.bottom; row += step) {
                const unsigned char* p = (const unsigned char*)m.pData + (row - y) * m.RowPitch;
                for (x = 0; x < h.width; x++) memcpy(line + x * bytes, p + x * step * bytes, bytes);
                WriteFile(f, line, h.width * bytes, &done, NULL);
            }
            CTX->Unmap(g_t.ctx, (ID3D11Resource*)g_strip, 0);
        }
        if (ok) g_taken++;
    }
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    free(line);
    if (whole) ID3D11Texture2D_Release(whole);
}
