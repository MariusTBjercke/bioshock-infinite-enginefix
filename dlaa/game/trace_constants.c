// What was in the constant buffers at each draw. The copy is made on the GPU at the draw, into one
// staging buffer, and read after the frame: that is right for dynamic buffers too, and the game
// is not made to wait in the middle of the frame.
#include "trace_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STAGING     (4u << 20)
#define ONE_BUFFER  (16u << 10)   // 256 bones of 3 vec4 are 12 KB
#define MAX_CAPTURE 8192

static ID3D11Buffer* g_staging;
static capture_set g_set;
static UINT g_pass, g_passStart;

void constants_begin(void)
{
    D3D11_BUFFER_DESC d = { 0 };
    memset(&g_set, 0, sizeof g_set);
    g_pass = ~0u;
    if (!g_cfg.constants_draws) return;
    d.ByteWidth = STAGING;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateBuffer(g_t.device, &d, NULL, &g_staging))) {
        g_staging = NULL;
        logf_("trace: no buffer for the constants");
        return;
    }
    g_set.list = (capture*)malloc(MAX_CAPTURE * sizeof(capture));
}

// 1 when a copy was made, 0 when it was not needed or did not fit.
int constants_take(char stage, int shader, int slot, ID3D11Buffer* b, UINT first, UINT pass)
{
    const shader_facts* facts = g_used[shader].has_facts ? &g_used[shader].facts : NULL;
    int number;
    resource* r;
    UINT size, frame_limit;
    D3D11_BOX box = { 0 };
    capture* c;

    if (!g_staging || !g_set.list || !b) return 0;
    if (facts && !facts->cb_bytes[slot]) return 0;   // bound, but this shader does not use it
    number = resource_of(b);
    r = resource_get(number);
    if (!r || first * 16 >= r->width) return 0;
    size = r->width - first * 16;
    if (facts && facts->cb_bytes[slot] < size) size = facts->cb_bytes[slot];
    if (size > ONE_BUFFER) size = ONE_BUFFER;
    if (r->cap_pass == pass && r->cap_generation == r->generation && r->cap_first == first && r->cap_size >= size)
        return 0;
    if (pass != g_pass) { g_pass = pass; g_passStart = g_set.used; }
    // Every frame gets its share, and one busy pass may not take more than a quarter of it.
    frame_limit = STAGING / (UINT)g_t.frames * (UINT)(g_t.frame + 1);
    if (g_set.used + size > frame_limit || g_set.used + size - g_passStart > STAGING / (UINT)g_t.frames / 4 ||
        g_set.count == MAX_CAPTURE) {
        g_set.skipped++;
        return 0;
    }
    box.left = first * 16;
    box.right = box.left + size;
    box.bottom = box.back = 1;
    CTX->CopySubresourceRegion(g_t.ctx, (ID3D11Resource*)g_staging, 0, g_set.used, 0, 0, (ID3D11Resource*)b, 0, &box);
    r->cap_pass = pass;
    r->cap_generation = r->generation;
    r->cap_first = first;
    r->cap_size = size;
    c = &g_set.list[g_set.count++];
    c->event = g_t.event;
    c->pass = pass;
    c->frame = g_t.frame;
    c->offset = g_set.used;
    c->size = size;
    c->first = first;
    c->resource = number;
    c->shader = shader;
    c->stage = stage;
    c->slot = (UCHAR)slot;
    g_set.used += (size + 15) & ~15u;
    return 1;
}

void constants_end(capture_set* out)
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (g_staging) {
        if (g_set.used && SUCCEEDED(CTX->Map(g_t.ctx, (ID3D11Resource*)g_staging, 0, D3D11_MAP_READ, 0, &m))) {
            g_set.data = (unsigned char*)malloc(g_set.used);
            if (g_set.data) memcpy(g_set.data, m.pData, g_set.used);
            CTX->Unmap(g_t.ctx, (ID3D11Resource*)g_staging, 0);
        }
        ID3D11Buffer_Release(g_staging);
        g_staging = NULL;
    }
    *out = g_set;
    memset(&g_set, 0, sizeof g_set);
}

// ---- constants.txt ------------------------------------------------------

static uint64_t content_hash(const unsigned char* p, UINT n)
{
    uint64_t h = 14695981039346656037ull;
    while (n--) h = (h ^ *p++) * 1099511628211ull;
    return h;
}

static void value(text_span* s, const unsigned char* p)
{
    UINT bits;
    float f;
    memcpy(&bits, p, 4);
    memcpy(&f, p, 4);
    // Whole numbers look like tiny or invalid floats.
    if (bits && (!(bits & 0x7F800000) || (bits & 0x7F800000) == 0x7F800000)) span_printf(s, " %15s%08X", "0x", bits);
    else span_printf(s, " %23.9g", f);
}

void constants_write(const char* folder, const capture_set* set, const shader_names* names)
{
    char path[MAX_PATH], line[1024];
    text_file t = { 0 };
    uint64_t* hash;
    int i, k;
    UINT row, col;

    sprintf_s(path, MAX_PATH, "%s\\constants.txt", folder);
    if (!set->data || !text_open(&t, path)) return;
    hash = (uint64_t*)calloc((size_t)set->count, sizeof *hash);
    text_printf(&t, "# %d copies, %u left out (no room). Rows are c0, c1, ... with four floats; a whole number is\n"
                    "# shown in hex. Names come from the shader's own data and are missing when it was stripped.\n",
                set->count, set->skipped);
    for (i = 0; i < set->count && hash; i++) {
        const capture* c = &set->list[i];
        const unsigned char* p = set->data + c->offset;
        const shader_names* n = &names[c->shader];
        hash[i] = content_hash(p, c->size);
        text_printf(&t, "\n== frame %d P%03u #%05u %cs cb%u B%d +%u, %u bytes, shader %016llx\n", c->frame + 1,
                    c->pass, c->event, c->stage, c->slot, c->resource, c->first * 16, c->size, n->hash);
        for (k = i - 1; k >= 0 && set->list[k].pass == c->pass; k--)
            if (hash[k] == hash[i] && set->list[k].resource == c->resource && set->list[k].size == c->size) break;
        if (k >= 0 && set->list[k].pass == c->pass) {
            text_printf(&t, "   same content as at #%05u\n", set->list[k].event);
            continue;
        }
        for (row = 0; row * 16 < c->size; row++) {
            text_span s = { line, sizeof line, 0 };
            span_printf(&s, "   c%-4u", row);
            for (col = 0; col < 4 && row * 16 + col * 4 < c->size; col++) value(&s, p + row * 16 + col * 4);
            for (k = 0; k < n->count; k++) {
                const shader_variable* v = &n->v[k];
                if (v->slot != c->slot || v->offset >= row * 16 + 16 || v->offset + v->size <= row * 16) continue;
                if (v->offset >= row * 16) span_printf(&s, "  %s%s", v->name, v->used ? "" : " (unused)");
                else span_printf(&s, "  %s[%u]", v->name, row - v->offset / 16);
            }
            text_printf(&t, "%s\n", line);
        }
    }
    free(hash);
    text_close(&t);
}
