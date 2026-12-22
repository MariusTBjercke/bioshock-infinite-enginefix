#include "plugin.h"
#include "gpu_timer.h"

#define DROP(p) do { if (p) IUnknown_Release((IUnknown*)(p)); (p) = NULL; } while (0)

void gpu_timer_open(gpu_timer* g, ID3D11Device* device)
{
    D3D11_QUERY_DESC whole = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, point = { D3D11_QUERY_TIMESTAMP, 0 };
    int i;
    for (i = 0; i < GPU_TIMERS; i++) {
        ID3D11Device_CreateQuery(device, &whole, &g->t[i].whole);
        ID3D11Device_CreateQuery(device, &point, &g->t[i].from);
        ID3D11Device_CreateQuery(device, &point, &g->t[i].to);
    }
}

void gpu_timer_close(gpu_timer* g)
{
    int i;
    for (i = 0; i < GPU_TIMERS; i++) { DROP(g->t[i].whole); DROP(g->t[i].from); DROP(g->t[i].to); g->t[i].used = 0; }
}

int gpu_timer_start(gpu_timer* g, ID3D11DeviceContext* c, double* ms, UINT* frames)
{
    int i = (int)(g->next % GPU_TIMERS);
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT whole;
    UINT64 from, to;
    if (!g->t[i].whole || !g->t[i].from || !g->t[i].to) return -1;
    if (g->t[i].used) {
        if (ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g->t[i].whole, &whole, sizeof whole, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g->t[i].from, &from, sizeof from, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ID3D11DeviceContext_GetData(c, (ID3D11Asynchronous*)g->t[i].to, &to, sizeof to, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return -1;
        if (!whole.Disjoint && whole.Frequency && to >= from) { *ms += (double)(to - from) * 1000 / (double)whole.Frequency; ++*frames; }
        g->t[i].used = 0;
    }
    g->next++;
    ID3D11DeviceContext_Begin(c, (ID3D11Asynchronous*)g->t[i].whole);
    ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g->t[i].from);
    return i;
}

void gpu_timer_stop(gpu_timer* g, ID3D11DeviceContext* c, int i)
{
    if (i < 0) return;
    ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g->t[i].to);
    ID3D11DeviceContext_End(c, (ID3D11Asynchronous*)g->t[i].whole);
    g->t[i].used = 1;
}
