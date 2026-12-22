#include "trace_internal.h"
#include "formats.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HASH 32768
#define MAX_RESOURCES 16000

static resource* g_list;
static int g_count, g_cap;
static int g_hash[HASH];         // number + 1

static UINT place(const void* p) { return ((UINT)((uintptr_t)p >> 3) * 2654435761u) >> 17; }

int resource_known(void* object)
{
    UINT i;
    for (i = place(object); g_hash[i]; i = (i + 1) & (HASH - 1))
        if ((void*)g_list[g_hash[i] - 1].object == object) return g_hash[i] - 1;
    return -1;
}

static void describe(resource* r)
{
    D3D11_RESOURCE_DIMENSION dim;
    ID3D11Resource_GetType(r->object, &dim);
    r->dimension = dim;
    r->mips = r->samples = r->height = r->depth = 1;
    if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
        D3D11_TEXTURE2D_DESC d;
        ID3D11Texture2D_GetDesc((ID3D11Texture2D*)r->object, &d);
        r->format = d.Format; r->width = d.Width; r->height = d.Height; r->depth = d.ArraySize;
        r->mips = d.MipLevels; r->samples = d.SampleDesc.Count;
        r->bind = d.BindFlags; r->usage = d.Usage; r->misc = d.MiscFlags;
    } else if (dim == D3D11_RESOURCE_DIMENSION_BUFFER) {
        D3D11_BUFFER_DESC d;
        ID3D11Buffer_GetDesc((ID3D11Buffer*)r->object, &d);
        r->width = d.ByteWidth; r->bind = d.BindFlags; r->usage = d.Usage; r->misc = d.MiscFlags;
    } else if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE3D) {
        D3D11_TEXTURE3D_DESC d;
        ID3D11Texture3D_GetDesc((ID3D11Texture3D*)r->object, &d);
        r->format = d.Format; r->width = d.Width; r->height = d.Height; r->depth = d.Depth;
        r->mips = d.MipLevels; r->bind = d.BindFlags; r->usage = d.Usage; r->misc = d.MiscFlags;
    } else if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE1D) {
        D3D11_TEXTURE1D_DESC d;
        ID3D11Texture1D_GetDesc((ID3D11Texture1D*)r->object, &d);
        r->format = d.Format; r->width = d.Width; r->mips = d.MipLevels;
        r->bind = d.BindFlags; r->usage = d.Usage; r->misc = d.MiscFlags;
    }
}

int resource_of(void* object)
{
    UINT i;
    resource* r;
    int n;
    if (!object) return -1;
    n = resource_known(object);
    if (n >= 0 || g_count >= MAX_RESOURCES) return n;
    if (g_count == g_cap) {
        int cap = g_cap ? g_cap * 2 : 1024;
        resource* bigger = (resource*)realloc(g_list, (size_t)cap * sizeof *bigger);
        if (!bigger) return -1;
        g_list = bigger;
        g_cap = cap;
    }
    r = &g_list[g_count];
    memset(r, 0, sizeof *r);
    r->object = (ID3D11Resource*)object;
    r->cap_pass = ~0u;
    r->back_buffer = object == g_t.back_buffer_object;
    if (!r->back_buffer) ID3D11Resource_AddRef(r->object);   // so the address means the same thing to the end
    describe(r);
    for (i = place(object); g_hash[i]; i = (i + 1) & (HASH - 1)) { }
    g_hash[i] = ++g_count;
    return g_count - 1;
}

resource* resource_get(int number) { return number >= 0 && number < g_count ? &g_list[number] : NULL; }

void resource_changed(void* object)
{
    int n = resource_known(object);
    if (n >= 0) g_list[n].generation++;
}

const char* resource_name(int number, char* out)
{
    const resource* r = resource_get(number);
    if (!r) strcpy_s(out, 16, "T?");
    else sprintf_s(out, 16, "%s%d", r->dimension == D3D11_RESOURCE_DIMENSION_BUFFER ? "B" : "T", number);
    return out;
}

void resource_text(int number, text_span* out)
{
    const resource* r = resource_get(number);
    char name[16];
    span_printf(out, "%s", resource_name(number, name));
    if (!r) return;
    if (r->dimension == D3D11_RESOURCE_DIMENSION_BUFFER) { span_printf(out, " %u bytes", r->width); return; }
    span_printf(out, " %s %ux%u", format_name(r->format), r->width, r->height);
    if (r->depth > 1) span_printf(out, "x%u", r->depth);
    if (r->samples > 1) span_printf(out, " %ux MSAA", r->samples);
    if (r->back_buffer) span_printf(out, " BACKBUFFER");
}

void resources_write(void)
{
    static const char* const bind[] = { "VB", "IB", "CB", "SRV", "SO", "RT", "DS", "UAV" };
    static const char* const usage[] = { "default", "immutable", "dynamic", "staging" };
    static const char* const dims[] = { "?", "buffer", "1D", "2D", "3D" };
    char path[MAX_PATH], line[256], name[16];
    text_file t = { 0 };
    int i, k;
    sprintf_s(path, MAX_PATH, "%s\\resources.txt", g_t.folder);
    if (!text_open(&t, path)) return;
    text_printf(&t, "# number, type, format, size, mips, samples, usage, bind flags, draws into it\n");
    for (i = 0; i < g_count; i++) {
        const resource* r = &g_list[i];
        text_span s = { line, sizeof line, 0 };
        if (r->dimension == D3D11_RESOURCE_DIMENSION_BUFFER) {
            span_printf(&s, "%-6s buffer %u bytes", resource_name(i, name), r->width);
        } else {
            span_printf(&s, "%-6s %s %s %ux%u", resource_name(i, name), dims[r->dimension & 7 ? r->dimension : 0],
                        format_name(r->format), r->width, r->height);
            if (r->depth > 1) span_printf(&s, "x%u", r->depth);
            span_printf(&s, " mips=%u samples=%u", r->mips, r->samples);
        }
        span_printf(&s, " %s bind=", usage[r->usage & 3]);
        for (k = 0; k < 8; k++) if (r->bind & (1u << k)) span_printf(&s, "%s|", bind[k]);
        if (line[s.used - 1] == '|') line[--s.used] = 0;
        if (r->misc) span_printf(&s, " misc=%X", r->misc);
        if (r->target_draws) span_printf(&s, " drawn=%u first=#%u", r->target_draws, r->first_target);
        if (r->back_buffer) span_printf(&s, " BACKBUFFER");
        text_printf(&t, "%s\n", line);
    }
    text_close(&t);
}

void resources_release(void)
{
    int i;
    for (i = 0; i < g_count; i++) if (!g_list[i].back_buffer) ID3D11Resource_Release(g_list[i].object);
    free(g_list);
    g_list = NULL;
    g_count = g_cap = 0;
    memset(g_hash, 0, sizeof g_hash);
}

// ---- views --------------------------------------------------------------

static UINT smaller(UINT v, UINT mip) { v >>= mip; return v ? v : 1; }

static int finish_target(ID3D11Resource* object, target* out)
{
    const resource* r;
    out->resource = resource_of(object);
    if (object) ID3D11Resource_Release(object);
    r = resource_get(out->resource);
    if (!r) return 0;
    if (r->dimension == D3D11_RESOURCE_DIMENSION_BUFFER) { out->width = r->width; out->height = 1; return 1; }
    out->sub = out->mip + out->slice * r->mips;
    out->width = smaller(r->width, out->mip);
    out->height = smaller(r->height, out->mip);
    if (!out->format) out->format = r->format;
    return 1;
}

int target_of_rtv(ID3D11RenderTargetView* v, target* out)
{
    D3D11_RENDER_TARGET_VIEW_DESC d;
    ID3D11Resource* object = NULL;
    memset(out, 0, sizeof *out);
    out->resource = -1;
    if (!v) return 0;
    ID3D11RenderTargetView_GetDesc(v, &d);
    ID3D11RenderTargetView_GetResource(v, &object);
    out->format = d.Format;
    switch (d.ViewDimension) {
    case D3D11_RTV_DIMENSION_TEXTURE2D: out->mip = d.Texture2D.MipSlice; break;
    case D3D11_RTV_DIMENSION_TEXTURE2DARRAY: out->mip = d.Texture2DArray.MipSlice; out->slice = d.Texture2DArray.FirstArraySlice; break;
    case D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY: out->slice = d.Texture2DMSArray.FirstArraySlice; break;
    default: break;
    }
    return finish_target(object, out);
}

int target_of_dsv(ID3D11DepthStencilView* v, target* out)
{
    D3D11_DEPTH_STENCIL_VIEW_DESC d;
    ID3D11Resource* object = NULL;
    memset(out, 0, sizeof *out);
    out->resource = -1;
    if (!v) return 0;
    ID3D11DepthStencilView_GetDesc(v, &d);
    ID3D11DepthStencilView_GetResource(v, &object);
    out->format = d.Format;
    switch (d.ViewDimension) {
    case D3D11_DSV_DIMENSION_TEXTURE2D: out->mip = d.Texture2D.MipSlice; break;
    case D3D11_DSV_DIMENSION_TEXTURE2DARRAY: out->mip = d.Texture2DArray.MipSlice; out->slice = d.Texture2DArray.FirstArraySlice; break;
    case D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY: out->slice = d.Texture2DMSArray.FirstArraySlice; break;
    default: break;
    }
    return finish_target(object, out);
}
