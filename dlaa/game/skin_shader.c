// Is this vertex shader one of the game's for characters, and where are the constants of the mesh? Or is it
// one for rigid things?
// All 31 in the traces are alike in what counts here.
#include "shader_store.h"
#include <string.h>

static UINT rd32(const unsigned char* p) { UINT v; memcpy(&v, p, 4); return v; }

typedef struct { const unsigned char* d; UINT n; } part;

static part find(const unsigned char* p, UINT size, const char* a, const char* b)
{
    part none = { NULL, 0 }, r;
    UINT parts, i;
    if (size < 32 || memcmp(p, "DXBC", 4)) return none;
    parts = rd32(p + 28);
    if (parts > 64 || 32 + parts * 4 > size) return none;
    for (i = 0; i < parts; i++) {
        UINT at = rd32(p + 32 + i * 4);
        if (at > size - 8 || rd32(p + at + 4) > size - at - 8) continue;
        r.d = p + at + 8;
        r.n = rd32(p + at + 4);
        if (!memcmp(p + at, a, 4) || !memcmp(p + at, b, 4)) return r;
    }
    return none;
}

static int is_text(part p, UINT at, const char* text)
{
    size_t n = strlen(text) + 1;
    return at < p.n && n <= p.n - at && !memcmp(p.d + at, text, n);
}

// Inputs: name, index, system value, type (1 uint, 3 float), register, mask.
static int input_at(part s, const char* name, UINT type, UINT reg)
{
    UINT i, count = s.n >= 8 ? rd32(s.d) : 0;
    for (i = 0; i < count && 8 + (i + 1) * 24 <= s.n; i++) {
        const unsigned char* e = s.d + 8 + i * 24;
        if (is_text(s, rd32(e), name) && !rd32(e + 4)) return rd32(e + 12) == type && rd32(e + 16) == reg;
    }
    return 0;
}

// The slot that a constant buffer is bound to, or -1.
static int slot_of(part r, UINT name)
{
    UINT i, count = rd32(r.d + 8), at = rd32(r.d + 12);
    const char* text = (const char*)r.d + name;
    if (name >= r.n || strnlen(text, r.n - name) == r.n - name) return -1;
    for (i = 0; i < count && at <= r.n && (i + 1) * 32 <= r.n - at; i++) {
        const unsigned char* b = r.d + at + i * 32;
        if (rd32(b + 4) == 0 && is_text(r, rd32(b), text)) return (int)rd32(b + 20);   // type 0: constant buffer
    }
    return -1;
}

// Offset of a used variable in the buffer of this slot, or -1.
static int variable_at(part r, int slot, const char* name)
{
    UINT i, k, count, at, step;
    if (r.n < 28) return -1;
    count = rd32(r.d);
    at = rd32(r.d + 4);
    step = r.d[17] >= 5 ? 40 : 24;   // shader model 5 has more about each variable
    for (i = 0; i < count && at <= r.n && (i + 1) * 24 <= r.n - at; i++) {
        const unsigned char* b = r.d + at + i * 24;
        UINT n = rd32(b + 4), v = rd32(b + 8);
        if (slot_of(r, rd32(b)) != slot) continue;
        for (k = 0; k < n && v <= r.n && (k + 1) * step <= r.n - v; k++) {
            const unsigned char* e = r.d + v + k * step;
            if (rd32(e + 12) & 2 && is_text(r, rd32(e), name)) return (int)rd32(e + 4);
        }
    }
    return -1;
}

// Nothing but constants, in the slots 0 and 1: then the draw can be repeated with these two.
static int only_two_slots(part r)
{
    UINT i, count = rd32(r.d + 8), at = rd32(r.d + 12);
    if (!count || count > 2) return 0;
    for (i = 0; i < count; i++) {
        if (at > r.n || (i + 1) * 32 > r.n - at || rd32(r.d + at + i * 32 + 4) || rd32(r.d + at + i * 32 + 20) > 1) return 0;
    }
    return 1;
}

void skin_shader_read(const void* code, UINT size, shader_skin* out)
{
    part in = find((const unsigned char*)code, size, "ISGN", "ISGN");
    part r = find((const unsigned char*)code, size, "RDEF", "RDEF");
    int origin, extension;
    memset(out, 0, sizeof *out);
    if (r.d && r.n >= 28) out->rigid = only_two_slots(r) && !variable_at(r, 0, "LocalToWorld") && !variable_at(r, 1, "ViewProjectionMatrix");
    if (!in.d || !r.d || r.n < 28 || !input_at(in, "BLENDINDICES", 1, 3)) return;
    if (!input_at(in, "POSITION", 3, 0) || !input_at(in, "BLENDWEIGHT", 3, 4)) return;
    origin = variable_at(r, 0, "MeshOrigin");
    extension = variable_at(r, 0, "MeshExtension");
    if (origin < 0 || extension < 0 || origin > 4000 || extension > 4000 || origin % 16 || extension % 16) return;
    if (variable_at(r, 0, "LocalToWorld") || variable_at(r, 1, "ViewProjectionMatrix") || variable_at(r, 3, "BoneMatrices")) return;
    out->origin = (USHORT)origin;
    out->extension = (USHORT)extension;
    out->bones = 1;
}
