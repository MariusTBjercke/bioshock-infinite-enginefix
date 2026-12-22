// Turns the hooked calls into the two texts: frame.txt with one line per event and summary.txt
// with one line per pass. A pass lasts as long as the bound render targets stay the same.
#include "trace_internal.h"
#include "formats.h"
#include "shader_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

used_shader g_used[MAX_USED];
int g_usedCount;

typedef struct { char text[72]; UINT count; } tally;
#define TALLY(array, text) tally_add(array, (int)(sizeof(array) / sizeof((array)[0])), text)

typedef struct {
    int open;
    UINT number, first, work;
    ID3D11RenderTargetView* rtv[8];
    ID3D11DepthStencilView* dsv;
    target color[8], depth;
    int colors;
    UINT draws, skinned, blended, small_draws, depth_writes, dispatches, copies, clears, maps, updates, constants;
    UINT64 elements;
    int vs[512], ps[512], vs_count, ps_count;     // numbers in g_used
    int reads[24], reads_count;                   // render textures read
    tally view[6], zstate[6], blend[6], by[6], clear[4], copy[4];
    char last_view[72];
} pass_info;
static pass_info g_p;

// What the hints at the end of the summary need of each pass.
typedef struct { UINT number, draws, skinned; int target, reads[8], reads_count; UINT format, width, height; } pass_brief;
static pass_brief g_brief[2048];
static int g_briefs;
static UINT g_passes, g_empty;

static void tally_add(tally* t, int n, const char* text)
{
    int i;
    for (i = 0; i < n - 1 && t[i].count; i++) if (!strcmp(t[i].text, text)) break;
    if (!t[i].count) strcpy_s(t[i].text, sizeof t[i].text, i == n - 1 ? "others" : text);
    t[i].count++;
}

static void tally_print(text_span* s, const char* title, const tally* t, int n)
{
    int i;
    for (i = 0; i < n && t[i].count; i++)
        span_printf(s, "%s%s%s (%u)", i ? "; " : " | ", i ? "" : title, t[i].text, t[i].count);
}

// The module a call came from, so another plugin's drawing can be told from the game's.
static const char* module_of(void* address)
{
    static struct { void* base; char name[40]; } cache[32];
    static int count;
    MEMORY_BASIC_INFORMATION mbi;
    char path[MAX_PATH];
    const char* name;
    int i;
    if (!VirtualQuery(address, &mbi, sizeof mbi)) return "?";
    if (mbi.Type != MEM_IMAGE) return "?";
    for (i = 0; i < count; i++) if (cache[i].base == mbi.AllocationBase) return cache[i].name;
    if (count == 32 || !GetModuleFileNameA((HMODULE)mbi.AllocationBase, path, MAX_PATH)) return "?";
    name = strrchr(path, '\\');
    strncpy_s(cache[count].name, sizeof cache[count].name, name ? name + 1 : path, _TRUNCATE);
    cache[count].base = mbi.AllocationBase;
    return cache[count++].name;
}

static void add_by(text_span* s, void* from)
{
    static HMODULE game;
    const char* name = module_of(from);
    if (!game) game = GetModuleHandleA(NULL);
    if (strcmp(name, module_of((void*)game))) span_printf(s, " | by=%s", name);
}

static void target_text(const target* t, text_span* s)
{
    const resource* r = resource_get(t->resource);
    resource_text(t->resource, s);
    if (r && t->format != r->format) span_printf(s, " as %s", format_name(t->format));
    if (t->mip) span_printf(s, " mip%u", t->mip);
    if (t->slice) span_printf(s, " slice%u", t->slice);
}

// ---- passes -------------------------------------------------------------

static int large(const target* t) { return t->width * 10 >= g_t.width * 9 && t->height * 10 >= g_t.height * 9; }

static void pass_end(UINT last)
{
    static char line[8192];
    text_span s = { line, sizeof line, 0 };
    char name[16];
    int i;
    if (!g_p.open) return;
    g_p.open = 0;
    if (!g_p.work) { g_empty++; return; }
    if (g_p.draws) {
        for (i = 0; i < g_p.colors; i++)
            if (g_p.color[i].resource >= 0 && large(&g_p.color[i])) pictures_take(&g_p.color[i], 0, g_p.number);
        if (g_p.depth_writes && large(&g_p.depth)) pictures_take(&g_p.depth, 1, g_p.number);
    }
    span_printf(&s, "P%03u #%05u-%05u", g_p.number, g_p.first, last < g_p.first ? g_p.first : last);
    if (!g_p.colors && g_p.depth.resource < 0) span_printf(&s, " | no targets");
    for (i = 0; i < g_p.colors; i++)
        if (g_p.color[i].resource >= 0) { span_printf(&s, " | rt%d=", i); target_text(&g_p.color[i], &s); }
    if (g_p.depth.resource >= 0) { span_printf(&s, " | depth="); target_text(&g_p.depth, &s); }
    span_printf(&s, " | draws=%u", g_p.draws);
    if (g_p.skinned) span_printf(&s, " SKINNED=%u", g_p.skinned);
    if (g_p.blended) span_printf(&s, " blended=%u", g_p.blended);
    if (g_p.small_draws) span_printf(&s, " quads=%u", g_p.small_draws);
    if (g_p.depth_writes) span_printf(&s, " depth-writing=%u", g_p.depth_writes);
    if (g_p.dispatches) span_printf(&s, " dispatches=%u", g_p.dispatches);
    if (g_p.elements) span_printf(&s, " indices=%llu", g_p.elements);
    span_printf(&s, " vs=%d ps=%d", g_p.vs_count, g_p.ps_count);
    if (g_p.ps_count && g_p.ps_count <= 3) {
        span_printf(&s, " (");
        for (i = 0; i < g_p.ps_count; i++) span_printf(&s, "%s%016llx", i ? " " : "", g_used[g_p.ps[i]].hash);
        span_printf(&s, ")");
    }
    if (g_p.reads_count) span_printf(&s, " | reads");
    for (i = 0; i < g_p.reads_count; i++) span_printf(&s, " %s", resource_name(g_p.reads[i], name));
    tally_print(&s, "view ", g_p.view, 6);
    tally_print(&s, "z ", g_p.zstate, 6);
    tally_print(&s, "blend ", g_p.blend, 6);
    tally_print(&s, "clears ", g_p.clear, 4);
    tally_print(&s, "copies ", g_p.copy, 4);
    if (g_p.maps || g_p.updates) span_printf(&s, " | maps=%u updates=%u", g_p.maps, g_p.updates);
    if (g_p.constants) span_printf(&s, " | constants=%u", g_p.constants);
    tally_print(&s, "by ", g_p.by, 6);
    text_printf(&g_t.summary, "%s\n", line);

    if (g_briefs < 2048) {
        pass_brief* b = &g_brief[g_briefs++];
        memset(b, 0, sizeof *b);
        b->number = g_p.number;
        b->draws = g_p.draws;
        b->skinned = g_p.skinned;
        b->target = g_p.colors ? g_p.color[0].resource : -1;
        b->format = g_p.color[0].format;
        b->width = g_p.color[0].width;
        b->height = g_p.color[0].height;
        for (i = 0; i < g_p.reads_count && i < 8; i++) b->reads[b->reads_count++] = g_p.reads[i];
    }
}

// Starts a new pass when the bound targets are not those of the running one.
static void pass_sync(void)
{
    ID3D11RenderTargetView* rtv[8] = { 0 };
    ID3D11DepthStencilView* dsv = NULL;
    char line[1024];
    text_span s = { line, sizeof line, 0 };
    int i;
    CTX->OMGetRenderTargets(g_t.ctx, 8, rtv, &dsv);
    if (!g_p.open || memcmp(rtv, g_p.rtv, sizeof rtv) || dsv != g_p.dsv) {
        pass_end(g_t.event - 1);
        memset(&g_p, 0, sizeof g_p);
        g_p.open = 1;
        g_p.number = ++g_passes;
        g_p.first = g_t.event;
        memcpy(g_p.rtv, rtv, sizeof rtv);
        g_p.dsv = dsv;
        span_printf(&s, "---- P%03u", g_p.number);
        for (i = 0; i < 8; i++) {
            target_of_rtv(rtv[i], &g_p.color[i]);
            if (!rtv[i]) continue;
            g_p.colors = i + 1;
            span_printf(&s, " | rt%d=", i);
            target_text(&g_p.color[i], &s);
        }
        target_of_dsv(dsv, &g_p.depth);
        if (dsv) { span_printf(&s, " | depth="); target_text(&g_p.depth, &s); }
        text_printf(&g_t.full, "%s\n", line);
    }
    for (i = 0; i < 8; i++) if (rtv[i]) ID3D11RenderTargetView_Release(rtv[i]);
    if (dsv) ID3D11DepthStencilView_Release(dsv);
}

void record_begin(void)
{
    g_passes = g_empty = 0;
    g_briefs = g_usedCount = 0;
    memset(&g_p, 0, sizeof g_p);
    pass_sync();
}

void record_frame_begin(void)
{
    pass_sync();
}

void record_frame_end(void)
{
    pass_end(g_t.event);
    text_printf(&g_t.full, "==== Present: frame %d ends\n", g_t.frame + 1);
    text_printf(&g_t.summary, "==== Present: frame %d ends\n", g_t.frame + 1);
}

// ---- shaders ------------------------------------------------------------

static int use_shader(void* object, char stage)
{
    used_shader* u;
    shader_record r;
    int record, i;
    if (!object) return -1;
    record = shaders_find(object);
    for (i = 0; i < g_usedCount; i++)
        if (record >= 0 ? g_used[i].record == record : g_used[i].object == object) goto found;
    if (g_usedCount == MAX_USED) return -1;
    u = &g_used[g_usedCount++];
    memset(u, 0, sizeof *u);
    u->record = record;
    u->object = object;
    u->stage = stage;
    u->first_event = g_t.event;
    u->first_pass = g_p.number;
    if (shaders_get(record, &r)) {
        void* code = malloc(r.size);
        u->hash = r.hash;
        if (code && shaders_read(record, code)) u->has_facts = shader_facts_read(code, r.size, &u->facts);
        free(code);
    }
found:
    g_used[i].draws++;
    return i;
}

static void shader_text(const char* title, int used, text_span* s)
{
    if (used < 0) span_printf(s, " %s=-", title);
    else if (g_used[used].record < 0) span_printf(s, " %s=?%p", title, g_used[used].object);
    else span_printf(s, " %s=%016llx", title, g_used[used].hash);
}

// Adds to a list of different numbers; 1 when it was new.
static int add_new(int* list, int* count, int cap, int v)
{
    int i;
    if (v < 0) return 0;
    for (i = 0; i < *count; i++) if (list[i] == v) return 0;
    if (*count >= cap) return 0;
    list[(*count)++] = v;
    return 1;
}

// ---- draw state ---------------------------------------------------------

static const char* blend_factor(int b)
{
    static const char* const k[] = { "?", "0", "1", "src", "1-src", "srcA", "1-srcA", "dstA", "1-dstA", "dst", "1-dst",
                                     "satA", "?", "?", "const", "1-const", "src1", "1-src1", "src1A", "1-src1A" };
    return b >= 0 && b < 20 ? k[b] : "?";
}

static int blend_text(char* out, size_t cap)
{
    static const char* const op[] = { "?", "+", "-", "rev-", "min", "max" };
    ID3D11BlendState* state = NULL;
    D3D11_BLEND_DESC d;
    FLOAT factor[4];
    UINT mask;
    text_span s = { out, cap, 0 };
    const D3D11_RENDER_TARGET_BLEND_DESC* t = &d.RenderTarget[0];
    CTX->OMGetBlendState(g_t.ctx, &state, factor, &mask);
    if (!state) { span_printf(&s, "off"); return 0; }
    ID3D11BlendState_GetDesc(state, &d);
    ID3D11BlendState_Release(state);
    if (t->BlendEnable) {
        span_printf(&s, "%s,%s,%s", blend_factor(t->SrcBlend), blend_factor(t->DestBlend), op[t->BlendOp % 6]);
        if (t->SrcBlendAlpha != t->SrcBlend || t->DestBlendAlpha != t->DestBlend || t->BlendOpAlpha != t->BlendOp)
            span_printf(&s, " a:%s,%s,%s", blend_factor(t->SrcBlendAlpha), blend_factor(t->DestBlendAlpha), op[t->BlendOpAlpha % 6]);
    } else {
        span_printf(&s, "off");
    }
    if (t->RenderTargetWriteMask != 15) span_printf(&s, " write=%X", t->RenderTargetWriteMask);
    if (d.IndependentBlendEnable) span_printf(&s, " per-target");
    return t->BlendEnable;
}

// 1 when the draw writes depth.
static int depth_text(char* out, size_t cap)
{
    static const char* const func[] = { "?", "NEVER", "LESS", "EQUAL", "LESS_EQUAL", "GREATER", "NOT_EQUAL", "GREATER_EQUAL", "ALWAYS" };
    ID3D11DepthStencilState* state = NULL;
    D3D11_DEPTH_STENCIL_DESC d;
    UINT ref;
    text_span s = { out, cap, 0 };
    CTX->OMGetDepthStencilState(g_t.ctx, &state, &ref);
    if (!state) { span_printf(&s, "LESS write"); return 1; }   // Direct3D's default state
    ID3D11DepthStencilState_GetDesc(state, &d);
    ID3D11DepthStencilState_Release(state);
    if (d.DepthEnable) span_printf(&s, "%s%s", func[d.DepthFunc % 9], d.DepthWriteMask ? " write" : "");
    else span_printf(&s, "off");
    if (d.StencilEnable) span_printf(&s, " stencil=%s ref=%u wmask=%X", func[d.FrontFace.StencilFunc % 9], ref, d.StencilWriteMask);
    return d.DepthEnable && d.DepthWriteMask;
}

static void raster_text(text_span* s)
{
    ID3D11RasterizerState* state = NULL;
    D3D11_RASTERIZER_DESC d;
    D3D11_RECT rect[16];
    UINT n = 16;
    CTX->RSGetState(g_t.ctx, &state);
    if (!state) return;
    ID3D11RasterizerState_GetDesc(state, &d);
    ID3D11RasterizerState_Release(state);
    span_printf(s, " cull=%s", d.CullMode == D3D11_CULL_NONE ? "none" : d.CullMode == D3D11_CULL_FRONT ? "front" : "back");
    if (d.FillMode == D3D11_FILL_WIREFRAME) span_printf(s, " wire");
    if (d.DepthBias || d.SlopeScaledDepthBias != 0) span_printf(s, " bias=%d/%g", d.DepthBias, d.SlopeScaledDepthBias);
    if (d.ScissorEnable) {
        CTX->RSGetScissorRects(g_t.ctx, &n, rect);
        if (n) span_printf(s, " scissor=%ld,%ld,%ld,%ld", rect[0].left, rect[0].top, rect[0].right, rect[0].bottom);
    }
}

static void view_text(char* out, size_t cap)
{
    D3D11_VIEWPORT v[16];
    UINT n = 16;
    text_span s = { out, cap, 0 };
    CTX->RSGetViewports(g_t.ctx, &n, v);
    if (!n) { span_printf(&s, "none"); return; }
    span_printf(&s, "%g,%g %gx%g z%g..%g", v[0].TopLeftX, v[0].TopLeftY, v[0].Width, v[0].Height, v[0].MinDepth, v[0].MaxDepth);
    if (n > 1) span_printf(&s, " +%u", n - 1);
}

// Prints and releases.
static void textures_text(const char* title, ID3D11ShaderResourceView** v, int n, text_span* s)
{
    int i, any = 0;
    for (i = 0; i < n; i++) {
        ID3D11Resource* object = NULL;
        D3D11_SHADER_RESOURCE_VIEW_DESC d;
        const resource* r;
        int number;
        if (!v[i]) continue;
        ID3D11ShaderResourceView_GetResource(v[i], &object);
        ID3D11ShaderResourceView_GetDesc(v[i], &d);
        ID3D11ShaderResourceView_Release(v[i]);
        number = resource_of(object);
        if (object) ID3D11Resource_Release(object);
        span_printf(s, "%s%d:", any++ ? ", " : title, i);
        resource_text(number, s);
        r = resource_get(number);
        if (!r) continue;
        if (r->dimension != D3D11_RESOURCE_DIMENSION_BUFFER && (UINT)d.Format != r->format) span_printf(s, " as %s", format_name(d.Format));
        if (r->bind & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_UNORDERED_ACCESS))
            add_new(g_p.reads, &g_p.reads_count, 24, number);
    }
}

// Lists the buffers, copies their content when asked to, and releases them.
static void constants(char stage, int shader, int copy, text_span* s)
{
    ID3D11Buffer* b[CB_SLOTS] = { 0 };
    UINT first[CB_SLOTS] = { 0 }, count[CB_SLOTS];
    int i, any = 0;
    if (g_t.has1) {
        if (stage == 'v') CTX->VSGetConstantBuffers1(g_t.ctx, 0, CB_SLOTS, b, first, count);
        else if (stage == 'p') CTX->PSGetConstantBuffers1(g_t.ctx, 0, CB_SLOTS, b, first, count);
        else CTX->CSGetConstantBuffers1(g_t.ctx, 0, CB_SLOTS, b, first, count);
    } else {
        if (stage == 'v') CTX->VSGetConstantBuffers(g_t.ctx, 0, CB_SLOTS, b);
        else if (stage == 'p') CTX->PSGetConstantBuffers(g_t.ctx, 0, CB_SLOTS, b);
        else CTX->CSGetConstantBuffers(g_t.ctx, 0, CB_SLOTS, b);
    }
    for (i = 0; i < CB_SLOTS; i++) {
        resource* r;
        char name[16];
        int number;
        if (!b[i]) continue;
        number = resource_of(b[i]);
        r = resource_get(number);
        if (!any++) span_printf(s, " | %cs_cb", stage);
        span_printf(s, " %d:%s/%u", i, resource_name(number, name), r ? r->width : 0);
        if (first[i]) span_printf(s, "+%u", first[i] * 16);
        if (shader >= 0 && g_used[shader].has_facts) {
            if (g_used[shader].facts.cb_bytes[i]) span_printf(s, "(uses %u)", g_used[shader].facts.cb_bytes[i]);
            else span_printf(s, "(unused)");
        }
        if (copy && shader >= 0 && constants_take(stage, shader, i, b[i], first[i], g_p.number)) {
            span_printf(s, "*");
            g_p.constants++;
        }
        ID3D11Buffer_Release(b[i]);
    }
}

// ---- events -------------------------------------------------------------

void record_draw(const char* kind, UINT elements, UINT instances, const char* args, void* from)
{
    static char line[8192];
    static const char* const topology[] = { "?", "points", "lines", "linestrip", "tris", "tristrip" };
    text_span s = { line, sizeof line, 0 };
    ID3D11VertexShader* vs = NULL;
    ID3D11PixelShader* ps = NULL;
    ID3D11GeometryShader* gs = NULL;
    ID3D11HullShader* hs = NULL;
    ID3D11InputLayout* il = NULL;
    ID3D11ShaderResourceView* srv[32] = { 0 };
    D3D11_PRIMITIVE_TOPOLOGY topo;
    const layout_record* layout;
    char state[72];
    int u_vs, u_ps, l, skinned, copy = 0, i, blended, writes_depth;

    g_t.event++;
    pass_sync();
    g_p.work++;
    g_p.draws++;
    g_p.elements += (UINT64)elements * (instances ? instances : 1);

    CTX->VSGetShader(g_t.ctx, &vs, NULL, NULL);
    CTX->PSGetShader(g_t.ctx, &ps, NULL, NULL);
    CTX->GSGetShader(g_t.ctx, &gs, NULL, NULL);
    CTX->HSGetShader(g_t.ctx, &hs, NULL, NULL);
    CTX->IAGetInputLayout(g_t.ctx, &il);
    CTX->IAGetPrimitiveTopology(g_t.ctx, &topo);
    u_vs = use_shader(vs, 'v');
    u_ps = use_shader(ps, 'p');
    l = il ? layouts_find(il) : -1;
    layout = layouts_get(l);
    // What the shader reads decides. A layout may carry bone numbers that nobody uses.
    skinned = u_vs >= 0 && g_used[u_vs].has_facts ? g_used[u_vs].facts.skinned : layout && layout->skinned;
    if (skinned) { g_p.skinned++; g_used[u_vs >= 0 ? u_vs : 0].skinned_draws++; }

    span_printf(&s, "#%05u %s %s", g_t.event, kind, args);
    span_printf(&s, " %s |", topo > 0 && topo < 6 ? topology[topo] : topo >= 33 ? "patches" : "tris-adj");
    shader_text("vs", u_vs, &s);
    shader_text("ps", u_ps, &s);
    if (gs) span_printf(&s, " +gs");
    if (hs) span_printf(&s, " +tessellation");
    if (layout) span_printf(&s, " il=L%d", l); else span_printf(&s, il ? " il=?" : " il=-");
    if (skinned) span_printf(&s, " SKINNED");

    writes_depth = depth_text(state, sizeof state) && g_p.dsv;
    if (writes_depth) g_p.depth_writes++;
    if (!g_p.dsv) strcpy_s(state, sizeof state, "no depth");
    TALLY(g_p.zstate, state);
    span_printf(&s, " | z=%s", state);
    blended = blend_text(state, sizeof state);
    if (blended) g_p.blended++;
    TALLY(g_p.blend, state);
    span_printf(&s, " blend=%s", state);
    raster_text(&s);
    view_text(state, sizeof state);
    TALLY(g_p.view, state);
    span_printf(&s, " view=%s", state);

    // Constants of the first draws, of the first skinned ones, and of every draw that brings a
    // shader or viewport this pass has not had (the weapon can come late in a long pass).
    if ((int)g_p.draws <= g_cfg.constants_draws) copy = 1;
    if (skinned && (int)g_p.skinned <= g_cfg.constants_draws) copy = 1;
    if (strcmp(state, g_p.last_view)) { copy = 1; strcpy_s(g_p.last_view, sizeof g_p.last_view, state); }
    if (add_new(g_p.vs, &g_p.vs_count, 512, u_vs)) copy = 1;
    if (add_new(g_p.ps, &g_p.ps_count, 512, u_ps)) copy = 1;

    CTX->PSGetShaderResources(g_t.ctx, 0, 32, srv);
    textures_text(" | ps_tex ", srv, 32, &s);
    memset(srv, 0, sizeof srv);
    CTX->VSGetShaderResources(g_t.ctx, 0, 8, srv);
    textures_text(" | vs_tex ", srv, 8, &s);
    constants('v', u_vs, copy, &s);
    constants('p', u_ps, copy, &s);
    if (elements <= 6 && instances <= 1) g_p.small_draws++;
    add_by(&s, from);
    TALLY(g_p.by, module_of(from));
    text_printf(&g_t.full, "%s\n", line);

    for (i = 0; i <= g_p.colors; i++) {
        resource* r = resource_get(i < g_p.colors ? g_p.color[i].resource : g_p.depth.resource);
        if (!r || (i == g_p.colors && !writes_depth)) continue;
        r->generation++;
        if (!r->target_draws++) r->first_target = g_t.event;
    }
    if (vs) ID3D11VertexShader_Release(vs);
    if (ps) ID3D11PixelShader_Release(ps);
    if (gs) ID3D11GeometryShader_Release(gs);
    if (hs) ID3D11HullShader_Release(hs);
    if (il) ID3D11InputLayout_Release(il);
}

static void uav_text(ID3D11UnorderedAccessView* const* v, int n, text_span* s)
{
    int i, number;
    for (i = 0; i < n; i++) {
        ID3D11Resource* object = NULL;
        if (!v[i]) continue;
        ID3D11UnorderedAccessView_GetResource(v[i], &object);
        number = resource_of(object);
        resource_changed(object);
        if (object) ID3D11Resource_Release(object);
        span_printf(s, " | uav%d=", i);
        resource_text(number, s);
    }
}

void record_dispatch(const char* args, void* from)
{
    static char line[4096];
    text_span s = { line, sizeof line, 0 };
    ID3D11ComputeShader* cs = NULL;
    ID3D11ShaderResourceView* srv[16] = { 0 };
    ID3D11UnorderedAccessView* uav[8] = { 0 };
    int u, i;
    g_t.event++;
    pass_sync();
    g_p.work++;
    g_p.dispatches++;
    CTX->CSGetShader(g_t.ctx, &cs, NULL, NULL);
    u = use_shader(cs, 'c');
    span_printf(&s, "#%05u Dispatch %s |", g_t.event, args);
    shader_text("cs", u, &s);
    CTX->CSGetShaderResources(g_t.ctx, 0, 16, srv);
    textures_text(" | cs_tex ", srv, 16, &s);
    CTX->CSGetUnorderedAccessViews(g_t.ctx, 0, 8, uav);
    uav_text(uav, 8, &s);
    for (i = 0; i < 8; i++) if (uav[i]) ID3D11UnorderedAccessView_Release(uav[i]);
    constants('c', u, 1, &s);
    add_by(&s, from);
    TALLY(g_p.by, module_of(from));
    text_printf(&g_t.full, "%s\n", line);
    if (cs) ID3D11ComputeShader_Release(cs);
}

static void line_out(text_span* s, void* from)
{
    add_by(s, from);
    text_printf(&g_t.full, "%s\n", s->p);
}

void record_targets(UINT uavs, ID3D11UnorderedAccessView* const* uav, void* from)
{
    char line[1024];
    text_span s = { line, sizeof line, 0 };
    g_t.event++;
    span_printf(&s, "#%05u OMSetRenderTargets", g_t.event);
    if (uav && uavs && uavs <= 64) uav_text(uav, (int)uavs, &s);
    line_out(&s, from);
    pass_sync();   // prints the targets when they are new
}

void record_clear_color(ID3D11RenderTargetView* v, const FLOAT c[4], void* from)
{
    char line[512], brief[72], name[16];
    text_span s = { line, sizeof line, 0 };
    target t;
    g_t.event++;
    pass_sync();
    g_p.work++;
    g_p.clears++;
    target_of_rtv(v, &t);
    span_printf(&s, "#%05u ClearRenderTargetView ", g_t.event);
    target_text(&t, &s);
    span_printf(&s, " = %g %g %g %g", c[0], c[1], c[2], c[3]);
    _snprintf_s(brief, sizeof brief, _TRUNCATE, "%s=%g,%g,%g,%g", resource_name(t.resource, name), c[0], c[1], c[2], c[3]);
    TALLY(g_p.clear, brief);
    line_out(&s, from);
}

void record_clear_depth(ID3D11DepthStencilView* v, UINT flags, FLOAT depth, UINT8 stencil, void* from)
{
    char line[512], brief[72], name[16];
    text_span s = { line, sizeof line, 0 };
    target t;
    g_t.event++;
    pass_sync();
    g_p.work++;
    g_p.clears++;
    target_of_dsv(v, &t);
    span_printf(&s, "#%05u ClearDepthStencilView ", g_t.event);
    target_text(&t, &s);
    if (flags & D3D11_CLEAR_DEPTH) span_printf(&s, " depth=%g", depth);
    if (flags & D3D11_CLEAR_STENCIL) span_printf(&s, " stencil=%u", stencil);
    _snprintf_s(brief, sizeof brief, _TRUNCATE, "%s depth=%g%s", resource_name(t.resource, name), depth,
                flags & D3D11_CLEAR_DEPTH ? "" : " (stencil only)");
    TALLY(g_p.clear, brief);
    line_out(&s, from);
}

void record_copy(const char* kind, void* to, UINT to_sub, void* source, UINT source_sub, const char* args, void* from)
{
    char line[768], brief[72], a[16], b[16];
    text_span s = { line, sizeof line, 0 };
    int n_to = resource_of(to), n_from = resource_of(source);
    g_t.event++;
    pass_sync();
    g_p.work++;
    g_p.copies++;
    span_printf(&s, "#%05u %s ", g_t.event, kind);
    resource_text(n_to, &s);
    if (to_sub) span_printf(&s, " sub%u", to_sub);
    if (source) {
        span_printf(&s, " <- ");
        resource_text(n_from, &s);
        if (source_sub) span_printf(&s, " sub%u", source_sub);
    }
    if (args[0]) span_printf(&s, " %s", args);
    _snprintf_s(brief, sizeof brief, _TRUNCATE, "%s %s<-%s", kind, resource_name(n_to, a), source ? resource_name(n_from, b) : "itself");
    TALLY(g_p.copy, brief);
    resource_changed(to);
    line_out(&s, from);
}

void record_update(const char* kind, void* to, UINT sub, const D3D11_BOX* box, void* from)
{
    char line[512];
    text_span s = { line, sizeof line, 0 };
    const resource* r;
    int n = resource_of(to);
    g_p.updates++;
    resource_changed(to);
    r = resource_get(n);
    if (r && (r->bind & D3D11_BIND_CONSTANT_BUFFER)) return;   // before nearly every draw; the count is enough
    g_t.event++;
    span_printf(&s, "#%05u %s ", g_t.event, kind);
    resource_text(n, &s);
    if (sub) span_printf(&s, " sub%u", sub);
    if (box) span_printf(&s, " box=%u,%u,%u..%u,%u,%u", box->left, box->top, box->front, box->right, box->bottom, box->back);
    line_out(&s, from);
}

void record_map(void* to, UINT type)
{
    if (type == D3D11_MAP_READ) return;
    g_p.maps++;
    resource_changed(to);
}

void record_note(const char* kind, const char* args, void* from)
{
    char line[512];
    text_span s = { line, sizeof line, 0 };
    g_t.event++;
    span_printf(&s, "#%05u %s %s", g_t.event, kind, args);
    line_out(&s, from);
    pass_sync();
}

// ---- the end of the summary ---------------------------------------------

static int is_float_color(UINT f) { return f == DXGI_FORMAT_R16G16B16A16_FLOAT || f == DXGI_FORMAT_R11G11B10_FLOAT || f == DXGI_FORMAT_R32G32B32A32_FLOAT; }
static int is_display(UINT f)
{
    return f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM ||
           f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8X8_UNORM || f == DXGI_FORMAT_R10G10B10A2_UNORM;
}

static void hints(text_file* t)
{
    char text[256], name[16];
    int i, k, shown = 0;
    text_printf(t, "\nHINTS (guesses from formats and sizes, check them)\n");
    for (i = 0; i < g_briefs; i++)
        if (g_brief[i].draws && g_brief[i].target == g_t.back_buffer) {
            text_printf(t, "  first pass that draws to the back buffer: P%03u\n", g_brief[i].number);
            break;
        }
    for (i = 0; i < g_briefs && shown < 12; i++) {
        const pass_brief* b = &g_brief[i];
        if (b->draws < 1 || b->draws > 3 || !is_display(b->format) || b->width * 10 < g_t.width * 9) continue;
        for (k = 0; k < b->reads_count; k++) {
            const resource* r = resource_get(b->reads[k]);
            if (!r || !is_float_color(r->format) || r->width * 10 < g_t.width * 9) continue;
            text_printf(t, "  float to display format, tone mapping? P%03u reads %s\n", b->number, resource_name(b->reads[k], name));
            shown++;
            break;
        }
    }
    for (i = 0; resource_get(i); i++) {
        const resource* r = resource_get(i);
        text_span s = { text, sizeof text, 0 };
        if (!r->target_draws || r->width * 2 < g_t.width) continue;
        if (r->format == DXGI_FORMAT_R16G16_FLOAT || r->format == DXGI_FORMAT_R16G16_UNORM ||
            r->format == DXGI_FORMAT_R16G16_SNORM || r->format == DXGI_FORMAT_R16G16_TYPELESS) {
            resource_text(i, &s);
            text_printf(t, "  two-channel target, velocity? %s, first drawn at #%05u\n", text, r->first_target);
        }
    }
    for (i = 0; i < g_briefs; i++)
        if (g_brief[i].skinned)
            text_printf(t, "  skinned draws: P%03u (%u of %u)\n", g_brief[i].number, g_brief[i].skinned, g_brief[i].draws);
}

void record_end(void)
{
    text_file* t = &g_t.summary;
    text_file f = { 0 };
    char path[MAX_PATH], text[256];
    int i, k;

    text_printf(t, "\n%u passes, %u of them without any work left out. %u events.\n", g_passes, g_empty, g_t.event);
    hints(t);
    text_printf(t, "\nRENDER TARGETS\n");
    for (i = 0; resource_get(i); i++) {
        const resource* r = resource_get(i);
        text_span s = { text, sizeof text, 0 };
        if (!r->target_draws) continue;
        resource_text(i, &s);
        text_printf(t, "  %s, %u draws, first at #%05u\n", text, r->target_draws, r->first_target);
    }

    sprintf_s(path, MAX_PATH, "%s\\shaders.txt", g_t.folder);
    if (text_open(&f, path)) {
        text_printf(&f, "# stage, hash, draws, skinned draws, first pass and event, variable names present, constant buffers\n");
        for (i = 0; i < g_usedCount; i++) {
            const used_shader* u = &g_used[i];
            if (u->record < 0) text_printf(&f, "%cs ?%p not made by the game (another program's)", u->stage, u->object);
            else text_printf(&f, "%cs %016llx", u->stage, u->hash);
            text_printf(&f, " draws=%u", u->draws);
            if (u->skinned_draws) text_printf(&f, " SKINNED=%u", u->skinned_draws);
            text_printf(&f, " first=P%03u,#%05u", u->first_pass, u->first_event);
            if (u->has_facts) {
                text_printf(&f, " names=%s", u->facts.has_names ? "yes" : "stripped");
                for (k = 0; k < CB_SLOTS; k++) if (u->facts.cb_bytes[k]) text_printf(&f, " cb%d=%u", k, u->facts.cb_bytes[k]);
            }
            text_printf(&f, "\n");
        }
        text_printf(&f, "\n# input layouts of the whole session\n");
        for (i = 0; layouts_get(i); i++) {
            const layout_record* l = layouts_get(i);
            text_printf(&f, "L%d%s:", i, l->skinned ? " (bones)" : "");
            for (k = 0; k < l->count; k++)
                text_printf(&f, " %s%u %s slot%u%s+%d", l->e[k].name, l->e[k].index, format_name(l->e[k].format),
                            l->e[k].slot, l->e[k].instanced ? " per-instance" : "", (int)l->e[k].offset);
            text_printf(&f, "\n");
        }
        text_close(&f);
    }
}
