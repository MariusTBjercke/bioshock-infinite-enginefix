#define INITGUID
#include "shader_report.h"
#include "shader_store.h"
#include "text.h"
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma warning(disable: 4054 4055)

static UINT rd32(const unsigned char* p) { UINT v; memcpy(&v, p, 4); return v; }

// A DXBC file is a list of parts. ISGN: the inputs. SHDR/SHEX: the instructions, declarations
// first. Every offset is checked, the code comes from the game.
int shader_facts_read(const void* code, UINT size, shader_facts* out)
{
    const unsigned char* p = (const unsigned char*)code;
    UINT parts, i;
    memset(out, 0, sizeof *out);
    if (size < 32 || memcmp(p, "DXBC", 4)) return 0;
    parts = rd32(p + 28);
    if (parts > 64 || 32 + parts * 4 > size) return 0;
    for (i = 0; i < parts; i++) {
        UINT at = rd32(p + 32 + i * 4), n, k;
        const unsigned char* d;
        if (at > size - 8) continue;
        n = rd32(p + at + 4);
        d = p + at + 8;
        if (n > size - at - 8) continue;
        if (!memcmp(p + at, "RDEF", 4)) {
            out->has_names = 1;
        } else if (!memcmp(p + at, "ISGN", 4) && n >= 8) {
            UINT count = rd32(d);
            for (k = 0; k < count && 8 + (k + 1) * 24 <= n; k++) {
                const unsigned char* e = d + 8 + k * 24;
                UINT name = rd32(e);
                if (name + 8 < n && !_strnicmp((const char*)d + name, "BLENDIND", 8) && (e[21] & 0xF))
                    out->skinned = 1;
            }
        } else if ((!memcmp(p + at, "SHDR", 4) || !memcmp(p + at, "SHEX", 4)) && n >= 8) {
            UINT words = n / 4, w = 2;
            while (w < words) {
                UINT token = rd32(d + w * 4), op = token & 0x7FF, len = (token >> 24) & 0x7F;
                if (op == 0x35) len = w + 1 < words ? rd32(d + w * 4 + 4) : 0;   // custom data
                if (!len || len > words - w) break;
                if (op == 0x59 && len == 4) {   // dcl_constantbuffer: operand, slot, size in vec4
                    UINT slot = rd32(d + w * 4 + 8), vec4 = rd32(d + w * 4 + 12);
                    if (slot < CB_SLOTS) out->cb_bytes[slot] = (vec4 && vec4 <= 4096 ? vec4 : 4096) * 16;
                }
                w += len;
            }
        }
    }
    return 1;
}

typedef HRESULT (WINAPI *reflect_t)(LPCVOID, SIZE_T, REFIID, void**);
typedef HRESULT (WINAPI *disassemble_t)(LPCVOID, SIZE_T, UINT, LPCSTR, ID3DBlob**);
static reflect_t g_reflect;
static disassemble_t g_disassemble;

static void load_compiler(void)
{
    static int tried;
    HMODULE m;
    if (tried++) return;
    m = LoadLibraryExA("d3dcompiler_47.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) { logf_("shaders: no d3dcompiler_47.dll (%lu), bytecode only", GetLastError()); return; }
    g_reflect = (reflect_t)(void*)GetProcAddress(m, "D3DReflect");
    g_disassemble = (disassemble_t)(void*)GetProcAddress(m, "D3DDisassemble");
}

static void reflect(text_file* t, const void* code, UINT size, shader_names* names)
{
    ID3D11ShaderReflection* r;
    D3D11_SHADER_DESC sd;
    UINT i, k, total = 0;
    if (FAILED(g_reflect(code, size, &IID_ID3D11ShaderReflection, (void**)&r))) {
        text_printf(t, "// D3DReflect failed\n");
        return;
    }
    r->lpVtbl->GetDesc(r, &sd);
    for (i = 0; i < sd.ConstantBuffers; i++) {
        D3D11_SHADER_BUFFER_DESC bd;
        ID3D11ShaderReflectionConstantBuffer* b = r->lpVtbl->GetConstantBufferByIndex(r, i);
        if (SUCCEEDED(b->lpVtbl->GetDesc(b, &bd))) total += bd.Variables;
    }
    names->v = (shader_variable*)calloc(total ? total : 1, sizeof *names->v);
    text_printf(t, "// %u instructions, %u constant buffers, %u bound resources\n",
                sd.InstructionCount, sd.ConstantBuffers, sd.BoundResources);
    for (i = 0; i < sd.BoundResources; i++) {
        D3D11_SHADER_INPUT_BIND_DESC bind;
        D3D11_SHADER_BUFFER_DESC bd;
        ID3D11ShaderReflectionConstantBuffer* b;
        if (FAILED(r->lpVtbl->GetResourceBindingDesc(r, i, &bind))) continue;
        if (bind.Type != D3D_SIT_CBUFFER) {
            text_printf(t, "// %s slot %u: %s\n", bind.Type == D3D_SIT_SAMPLER ? "sampler" : "resource",
                        bind.BindPoint, bind.Name);
            continue;
        }
        b = r->lpVtbl->GetConstantBufferByName(r, bind.Name);
        if (FAILED(b->lpVtbl->GetDesc(b, &bd))) continue;
        text_printf(t, "// cbuffer %s slot %u, %u bytes\n", bind.Name, bind.BindPoint, bd.Size);
        for (k = 0; k < bd.Variables; k++) {
            ID3D11ShaderReflectionVariable* v = b->lpVtbl->GetVariableByIndex(b, k);
            ID3D11ShaderReflectionType* type = v->lpVtbl->GetType(v);
            D3D11_SHADER_VARIABLE_DESC vd;
            D3D11_SHADER_TYPE_DESC td = { 0 };
            if (FAILED(v->lpVtbl->GetDesc(v, &vd))) continue;
            type->lpVtbl->GetDesc(type, &td);
            text_printf(t, "//   +%-5u %4u bytes  %s %ux%u%s  %s%s\n", vd.StartOffset, vd.Size,
                        td.Name ? td.Name : "?", td.Rows, td.Columns,
                        td.Class == D3D_SVC_MATRIX_ROWS ? " row_major" : td.Class == D3D_SVC_MATRIX_COLUMNS ? " column_major" : "",
                        vd.Name, vd.uFlags & D3D_SVF_USED ? "" : "  (unused)");
            if (names->v && (UINT)names->count < total) {
                shader_variable* n = &names->v[names->count++];
                n->slot = bind.BindPoint;
                n->offset = vd.StartOffset;
                n->size = vd.Size;
                n->columns = td.Columns;
                n->row_major = td.Class == D3D_SVC_MATRIX_ROWS;
                n->used = (vd.uFlags & D3D_SVF_USED) != 0;
                strncpy_s(n->name, sizeof n->name, vd.Name, _TRUNCATE);
            }
        }
    }
    r->lpVtbl->Release(r);
}

void shader_report(const char* folder, int record, shader_names* names)
{
    shader_record s;
    shader_facts facts;
    text_file t = { 0 };
    char path[MAX_PATH];
    void* code;
    HANDLE f;
    DWORD done;
    ID3DBlob* listing;

    memset(names, 0, sizeof *names);
    if (!shaders_get(record, &s)) return;
    names->hash = s.hash;
    names->stage = s.stage;
    code = malloc(s.size);
    if (!code) return;
    if (!shaders_read(record, code)) { free(code); return; }
    sprintf_s(path, MAX_PATH, "%s\\%cs_%016llx.dxbc", folder, s.stage, s.hash);
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, code, s.size, &done, NULL); CloseHandle(f); }

    load_compiler();
    sprintf_s(path, MAX_PATH, "%s\\%cs_%016llx.txt", folder, s.stage, s.hash);
    if (g_reflect && g_disassemble && text_open(&t, path)) {
        text_printf(&t, "// %cs %016llx, %u bytes\n", s.stage, s.hash, s.size);
        if (!shader_facts_read(code, s.size, &facts) || !facts.has_names)
            text_printf(&t, "// names were stripped (no RDEF part)\n");
        else
            reflect(&t, code, s.size, names);
        if (SUCCEEDED(g_disassemble(code, s.size, 0, NULL, &listing))) {
            const char* p = (const char*)ID3D10Blob_GetBufferPointer(listing);
            size_t left = strnlen(p, ID3D10Blob_GetBufferSize(listing));
            while (left) {   // in pieces: text_printf has a limit per call
                int n = left > 4000 ? 4000 : (int)left;
                text_printf(&t, "%.*s", n, p);
                p += n;
                left -= (size_t)n;
            }
            ID3D10Blob_Release(listing);
        }
        text_close(&t);
    }
    free(code);
}
