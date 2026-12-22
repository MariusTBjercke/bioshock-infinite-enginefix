// The hooks on the immediate context. They are only there during a trace, and not while Present
// runs (see d3d_hooks.c for why this way). If another program hooked on top of ours in the meantime ours have to stay, and
// then each one is a test and a jump.
#include "trace_internal.h"
#include "trace.h"
#include <intrin.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#pragma warning(disable: 4054)   // function pointers as void*

shadow g_shadow;

typedef ID3D11DeviceContext1 Ctx;

static int enter(void)
{
    if (!g_t.active || g_t.busy) return 0;
    if (GetCurrentThreadId() != g_t.thread) { InterlockedIncrement(&g_t.other_thread); return 0; }
    g_t.busy = 1;
    return 1;
}

// Nothing that goes wrong here may reach the game. The trace is then given up.
static int fault(DWORD code)
{
    g_t.active = 0;
    g_t.faulted = 1;
    logf_("trace: exception 0x%08lX at event %u - given up", code, g_t.event);
    return EXCEPTION_EXECUTE_HANDLER;
}

#define RECORD(...)                                          \
    if (enter()) {                                           \
        __try { __VA_ARGS__; }                               \
        __except (fault(GetExceptionCode())) { }             \
        g_t.busy = 0;                                        \
    }
#define FROM _ReturnAddress()

// Calls on, unless a circle of somebody's hooks keeps coming back here (d3d_hooks.c). Some depth
// is normal: Advanced Configurator draws from inside a draw call.
#define DEEPEST 8
static __declspec(thread) int g_depth;

static int calls_on(void)
{
    if (g_depth >= DEEPEST) { trace_off("a drawing function"); return 0; }
    g_depth++;
    return 1;
}
#define PASS(...) if (calls_on()) { __VA_ARGS__; g_depth--; }

static void STDMETHODCALLTYPE DrawIndexed(Ctx* c, UINT n, UINT start, INT base)
{
    char a[96];
    RECORD(sprintf_s(a, sizeof a, "n=%u start=%u base=%d", n, start, base); record_draw("DrawIndexed", n, 1, a, FROM))
    PASS(CTX->DrawIndexed(c, n, start, base))
}

static void STDMETHODCALLTYPE Draw(Ctx* c, UINT n, UINT start)
{
    char a[96];
    RECORD(sprintf_s(a, sizeof a, "n=%u start=%u", n, start); record_draw("Draw", n, 1, a, FROM))
    PASS(CTX->Draw(c, n, start))
}

static void STDMETHODCALLTYPE DrawIndexedInstanced(Ctx* c, UINT n, UINT inst, UINT start, INT base, UINT first)
{
    char a[96];
    RECORD(sprintf_s(a, sizeof a, "n=%u inst=%u start=%u base=%d first=%u", n, inst, start, base, first);
           record_draw("DrawIndexedInstanced", n, inst, a, FROM))
    PASS(CTX->DrawIndexedInstanced(c, n, inst, start, base, first))
}

static void STDMETHODCALLTYPE DrawInstanced(Ctx* c, UINT n, UINT inst, UINT start, UINT first)
{
    char a[96];
    RECORD(sprintf_s(a, sizeof a, "n=%u inst=%u start=%u first=%u", n, inst, start, first);
           record_draw("DrawInstanced", n, inst, a, FROM))
    PASS(CTX->DrawInstanced(c, n, inst, start, first))
}

static void STDMETHODCALLTYPE DrawAuto(Ctx* c)
{
    RECORD(record_draw("DrawAuto", 0, 2, "", FROM))
    PASS(CTX->DrawAuto(c))
}

static void STDMETHODCALLTYPE DrawIndexedInstancedIndirect(Ctx* c, ID3D11Buffer* b, UINT offset)
{
    RECORD(g_t.indirect++; record_draw("DrawIndexedInstancedIndirect", 0, 2, "", FROM))
    PASS(CTX->DrawIndexedInstancedIndirect(c, b, offset))
}

static void STDMETHODCALLTYPE DrawInstancedIndirect(Ctx* c, ID3D11Buffer* b, UINT offset)
{
    RECORD(g_t.indirect++; record_draw("DrawInstancedIndirect", 0, 2, "", FROM))
    PASS(CTX->DrawInstancedIndirect(c, b, offset))
}

static void STDMETHODCALLTYPE Dispatch(Ctx* c, UINT x, UINT y, UINT z)
{
    char a[96];
    RECORD(sprintf_s(a, sizeof a, "%u,%u,%u", x, y, z); record_dispatch(a, FROM))
    PASS(CTX->Dispatch(c, x, y, z))
}

static void STDMETHODCALLTYPE DispatchIndirect(Ctx* c, ID3D11Buffer* b, UINT offset)
{
    RECORD(record_dispatch("indirect", FROM))
    PASS(CTX->DispatchIndirect(c, b, offset))
}

static HRESULT STDMETHODCALLTYPE Map(Ctx* c, ID3D11Resource* r, UINT sub, D3D11_MAP type, UINT flags, D3D11_MAPPED_SUBRESOURCE* m)
{
    HRESULT hr = E_FAIL;
    RECORD(record_map(r, type))
    PASS(hr = CTX->Map(c, r, sub, type, flags, m))
    return hr;
}

static void STDMETHODCALLTYPE OMSetRenderTargets(Ctx* c, UINT n, ID3D11RenderTargetView* const* v, ID3D11DepthStencilView* d)
{
    void* from = FROM;
    PASS(CTX->OMSetRenderTargets(c, n, v, d))
    RECORD(record_targets(0, NULL, from))
}

static void STDMETHODCALLTYPE OMSetRenderTargetsAndUnorderedAccessViews(Ctx* c, UINT n, ID3D11RenderTargetView* const* v,
    ID3D11DepthStencilView* d, UINT start, UINT count, ID3D11UnorderedAccessView* const* u, const UINT* initial)
{
    void* from = FROM;
    PASS(CTX->OMSetRenderTargetsAndUnorderedAccessViews(c, n, v, d, start, count, u, initial))
    RECORD(record_targets(count, u, from))
}

static void STDMETHODCALLTYPE ClearRenderTargetView(Ctx* c, ID3D11RenderTargetView* v, const FLOAT color[4])
{
    RECORD(record_clear_color(v, color, FROM))
    PASS(CTX->ClearRenderTargetView(c, v, color))
}

static void STDMETHODCALLTYPE ClearDepthStencilView(Ctx* c, ID3D11DepthStencilView* v, UINT flags, FLOAT depth, UINT8 stencil)
{
    RECORD(record_clear_depth(v, flags, depth, stencil, FROM))
    PASS(CTX->ClearDepthStencilView(c, v, flags, depth, stencil))
}

static void box_text(char* out, size_t cap, UINT x, UINT y, UINT z, const D3D11_BOX* b)
{
    if (b) sprintf_s(out, cap, "to %u,%u,%u from %u,%u,%u..%u,%u,%u", x, y, z, b->left, b->top, b->front, b->right, b->bottom, b->back);
    else sprintf_s(out, cap, "to %u,%u,%u", x, y, z);
}

static void STDMETHODCALLTYPE CopySubresourceRegion(Ctx* c, ID3D11Resource* to, UINT to_sub, UINT x, UINT y, UINT z,
    ID3D11Resource* from, UINT from_sub, const D3D11_BOX* box)
{
    char a[160];
    RECORD(box_text(a, sizeof a, x, y, z, box); record_copy("CopySubresourceRegion", to, to_sub, from, from_sub, a, FROM))
    PASS(CTX->CopySubresourceRegion(c, to, to_sub, x, y, z, from, from_sub, box))
}

static void STDMETHODCALLTYPE CopySubresourceRegion1(Ctx* c, ID3D11Resource* to, UINT to_sub, UINT x, UINT y, UINT z,
    ID3D11Resource* from, UINT from_sub, const D3D11_BOX* box, UINT flags)
{
    char a[160];
    RECORD(box_text(a, sizeof a, x, y, z, box); record_copy("CopySubresourceRegion1", to, to_sub, from, from_sub, a, FROM))
    PASS(CTX->CopySubresourceRegion1(c, to, to_sub, x, y, z, from, from_sub, box, flags))
}

static void STDMETHODCALLTYPE CopyResource(Ctx* c, ID3D11Resource* to, ID3D11Resource* from)
{
    RECORD(record_copy("CopyResource", to, 0, from, 0, "", FROM))
    PASS(CTX->CopyResource(c, to, from))
}

static void STDMETHODCALLTYPE ResolveSubresource(Ctx* c, ID3D11Resource* to, UINT to_sub, ID3D11Resource* from, UINT from_sub, DXGI_FORMAT f)
{
    char a[32];
    RECORD(sprintf_s(a, sizeof a, "format %u", f); record_copy("ResolveSubresource", to, to_sub, from, from_sub, a, FROM))
    PASS(CTX->ResolveSubresource(c, to, to_sub, from, from_sub, f))
}

static void STDMETHODCALLTYPE GenerateMips(Ctx* c, ID3D11ShaderResourceView* v)
{
    ID3D11Resource* r = NULL;
    RECORD(if (v) ID3D11ShaderResourceView_GetResource(v, &r);
           record_copy("GenerateMips", r, 0, NULL, 0, "", FROM);
           if (r) ID3D11Resource_Release(r))
    PASS(CTX->GenerateMips(c, v))
}

static void STDMETHODCALLTYPE UpdateSubresource(Ctx* c, ID3D11Resource* to, UINT sub, const D3D11_BOX* box, const void* data, UINT row, UINT depth)
{
    RECORD(record_update("UpdateSubresource", to, sub, box, FROM))
    PASS(CTX->UpdateSubresource(c, to, sub, box, data, row, depth))
}

static void STDMETHODCALLTYPE UpdateSubresource1(Ctx* c, ID3D11Resource* to, UINT sub, const D3D11_BOX* box, const void* data, UINT row, UINT depth, UINT flags)
{
    RECORD(record_update("UpdateSubresource1", to, sub, box, FROM))
    PASS(CTX->UpdateSubresource1(c, to, sub, box, data, row, depth, flags))
}

static void STDMETHODCALLTYPE ExecuteCommandList(Ctx* c, ID3D11CommandList* list, BOOL restore)
{
    void* from = FROM;
    PASS(CTX->ExecuteCommandList(c, list, restore))
    RECORD(g_t.command_lists++; record_note("ExecuteCommandList", "(from a deferred context; its draws are not listed)", from))
}

static void STDMETHODCALLTYPE ClearState(Ctx* c)
{
    void* from = FROM;
    PASS(CTX->ClearState(c))
    RECORD(record_note("ClearState", "", from))
}

#define SLOT(method) { (int)(offsetof(ID3D11DeviceContext1Vtbl, method) / sizeof(void*)), (void*)method }

static const shadow_slot k_hooks[] = {
    SLOT(DrawIndexed), SLOT(Draw), SLOT(DrawIndexedInstanced), SLOT(DrawInstanced), SLOT(DrawAuto),
    SLOT(DrawIndexedInstancedIndirect), SLOT(DrawInstancedIndirect), SLOT(Dispatch), SLOT(DispatchIndirect),
    SLOT(Map), SLOT(OMSetRenderTargets), SLOT(OMSetRenderTargetsAndUnorderedAccessViews),
    SLOT(ClearRenderTargetView), SLOT(ClearDepthStencilView), SLOT(CopySubresourceRegion), SLOT(CopyResource),
    SLOT(ResolveSubresource), SLOT(GenerateMips), SLOT(UpdateSubresource), SLOT(ExecuteCommandList), SLOT(ClearState),
    // ID3D11DeviceContext1 only
    SLOT(CopySubresourceRegion1), SLOT(UpdateSubresource1),
};

int context_hook(void)
{
    int all = sizeof k_hooks / sizeof k_hooks[0];
    int slots = (int)((g_t.has1 ? sizeof(ID3D11DeviceContext1Vtbl) : sizeof(ID3D11DeviceContextVtbl)) / sizeof(void*));
    g_depth = 0;   // an exception that went past a hook may have left it too high
    return shadow_install(&g_shadow, g_t.ctx, slots, k_hooks, g_t.has1 ? all : all - 2);
}

void context_unhook(void)
{
    if (!shadow_remove(&g_shadow))
        logf_("trace: another program hooked the context after us (slot %d) - our hooks stay and pass calls on",
              shadow_changed_slot(&g_shadow));
}
