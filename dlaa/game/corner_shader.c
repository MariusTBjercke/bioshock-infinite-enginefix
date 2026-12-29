// Glass, water, the lens of the sniper rifle and more materials read the scene beside their own place, by a distance
// in parts of the whole texture. With the scene in a corner that is full / small times too far. Others look up a
// pattern or a reflection by the place on the screen, which then is too large and not where it belongs.
//
// All of them get that place from one constant, ScreenPositionScaleBias. So the shader is changed to work out
// everything as at full size, and only the place where it reads a texture of the screen's size is made smaller:
//   first      S = ScreenPositionScaleBias * full / small, and S wherever the constant was
//   each read  U = min(saturate(place * small / full), the last pixel of the corner), and U as the place.
//              A place that is no number becomes 0, as in the sampler (motion blur of a thing that stands still)
//
// Direct3D refuses bytecode whose checksum is wrong, so that is worked out again: MD5 with an ending of its own.
// The original's checksum is worked out first. If that or anything else is not as expected, nothing is made.
#include "corner_shader.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { OP_CUSTOM = 53, OP_MIN = 51, OP_MUL = 56, OP_SAMPLE = 69, OP_SAMPLE_L = 72, OP_TEMPS = 104 };
enum { IS_TEMP = 0, IS_INPUT = 1, IS_OUTPUT = 2, IS_NUMBER = 4, IS_TEXTURE = 7, IS_CONSTANT = 8 };
#define DST_XY 0x00100032u
#define DST_XYZW 0x001000F2u
#define SRC_XYXX 0x00100046u
#define FLOAT4 0x00004002u
#define SATURATE (1u << 13)
#define LENGTH(n) ((UINT)(n) << 24)

static UINT rd32(const unsigned char* p) { UINT v; memcpy(&v, p, 4); return v; }

static void block(UINT h[4], const unsigned char* p)
{
    static const UCHAR turn[4][4] = { { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 } };
    UINT m[16], a = h[0], b = h[1], c = h[2], d = h[3], f, next;
    int i, at;
    memcpy(m, p, sizeof m);
    for (i = 0; i < 64; i++) {
        switch (i / 16) {
        case 0: f = (b & c) | (~b & d); at = i; break;
        case 1: f = (d & b) | (~d & c); at = (5 * i + 1) & 15; break;
        case 2: f = b ^ c ^ d; at = (3 * i + 5) & 15; break;
        default: f = c ^ (b | ~d); at = (7 * i) & 15;
        }
        f += a + (UINT)(LONGLONG)floor(fabs(sin(i + 1.0)) * 4294967296.0) + m[at];
        next = b + _rotl(f, turn[i / 16][i % 4]);
        a = d; d = c; c = b; b = next;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}

static void checksum(const unsigned char* code, UINT size, UINT h[4])
{
    const unsigned char* p = code + 20;       // after "DXBC" and the checksum
    UINT n = size - 20, bits = n * 8, last = (n * 2) | 1, rest = n & 63, i;
    unsigned char b[64] = { 0 };
    h[0] = 0x67452301; h[1] = 0xEFCDAB89; h[2] = 0x98BADCFE; h[3] = 0x10325476;
    for (i = 0; i + 64 <= n; i += 64) block(h, p + i);
    if (rest >= 56) {
        memcpy(b, p + i, rest);
        b[rest] = 0x80;
        block(h, b);
        memset(b, 0, sizeof b);
        memcpy(b, &bits, 4);
    } else {
        memcpy(b, &bits, 4);
        memcpy(b + 4, p + i, rest);
        b[4 + rest] = 0x80;
    }
    memcpy(b + 60, &last, 4);
    block(h, b);
}

// ---- what the shader names ----------------------------------------------

#define SCREENS 8
typedef struct { UINT screen[SCREENS], constants; } slots;   // ~0u: not read

// All that materials read with the scene in the corner. Any other texture is a picture of its own.
static const char* const k_screen[SCREENS] = { "SceneColorTexture", "SceneDepthTexture", "SceneDepthTextureSmall", "DiffuseLightingTexture",
    "SpecularLightingTexture", "MaterialBufferTexture", "LightAttenuationTexture", "LightAttenuationTextureL" };

static int is_text(const unsigned char* d, UINT n, UINT at, const char* text)
{
    size_t length = strlen(text) + 1;
    return at < n && length <= n - at && !memcmp(d + at, text, length);
}

static UINT bound(const unsigned char* d, UINT n, UINT type, const char* name)
{
    UINT i, count = rd32(d + 8), at = rd32(d + 12);
    for (i = 0; i < count && at <= n && (i + 1) * 32 <= n - at; i++) {
        const unsigned char* b = d + at + i * 32;
        if (rd32(b + 4) == type && is_text(d, n, rd32(b), name)) return rd32(b + 20);
    }
    return ~0u;
}

// The constant has to be the first of its buffer, and used. The game's own shaders for the light shafts name it too,
// but get their place from the vertex shader, already in the corner: they are right as they are.
static int constant_is_used(const unsigned char* d, UINT n)
{
    UINT i, count = rd32(d), at = rd32(d + 4);
    for (i = 0; i < count && at <= n && (i + 1) * 24 <= n - at; i++) {
        const unsigned char* b = d + at + i * 24;
        UINT v = rd32(b + 8);
        if (is_text(d, n, rd32(b), "PSOffsetConstants"))
            return rd32(b + 4) && v <= n && n - v >= 16 && !rd32(d + v + 4) && rd32(d + v + 12) & 2 &&
                   is_text(d, n, rd32(d + v), "ScreenPositionScaleBias");
    }
    return 0;
}

static const unsigned char* part_at(const unsigned char* p, UINT size, UINT i, UINT* n)
{
    UINT at = rd32(p + 32 + i * 4);
    if (at > size - 8 || at % 4 || rd32(p + at + 4) > size - at - 8) return NULL;
    *n = rd32(p + at + 4);
    return p + at;
}

static UINT parts_of(const unsigned char* p, UINT size)
{
    UINT parts;
    if (size < 64 || size > 1u << 20 || memcmp(p, "DXBC", 4) || rd32(p + 24) != size) return 0;
    parts = rd32(p + 28);
    return parts <= 16 && 32 + parts * 4 <= size ? parts : 0;
}

static int read_slots(const unsigned char* p, UINT size, slots* s)
{
    UINT i, k, n, parts = parts_of(p, size);
    for (i = 0; i < parts; i++) {
        const unsigned char* d = part_at(p, size, i, &n);
        if (!d || memcmp(d, "RDEF", 4) || n < 28) continue;
        d += 8;
        for (k = 0; k < SCREENS; k++) s->screen[k] = bound(d, n, 2, k_screen[k]);   // type 2: texture, 0: constant buffer
        s->constants = bound(d, n, 0, "PSOffsetConstants");
        return s->constants != ~0u && constant_is_used(d, n);
    }
    return 0;
}

// ---- the instructions ---------------------------------------------------

typedef struct { UINT at, length, type, index[2]; int plain; } operand;   // plain: no index that is worked out

// The length of the operand at t[at], 0 when it is not understood.
static UINT read_operand(const UINT* t, UINT at, UINT end, operand* o, int nested)
{
    UINT token, i, dims, p = at;
    operand inner;
    if (p >= end) return 0;
    token = t[p++];
    if (token >> 31) p++;                                    // minus or an absolute value
    memset(o, 0, sizeof *o);
    o->at = at;
    o->type = (token >> 12) & 0xFF;
    o->plain = 1;
    dims = (token >> 20) & 3;
    if (o->type == 5 || dims == 3) return 0;                 // 64-bit numbers
    if (o->type == IS_NUMBER) p += (token & 3) == 2 ? 4 : 1;
    for (i = 0; i < dims; i++) {
        UINT how = (token >> (22 + 3 * i)) & 7;
        if (how != 0 && how != 2 && how != 3) return 0;
        if (how != 2) { if (p >= end) return 0; o->index[i] = t[p++]; }
        if (how) {
            UINT n = nested ? 0 : read_operand(t, p, end, &inner, 1);
            if (!n) return 0;
            o->plain = 0;
            p += n;
        }
    }
    if (p > end) return 0;
    return o->length = p - at;
}

static int is_declaration(UINT op) { return op == OP_CUSTOM || (op >= 88 && op <= 106) || (op >= 143 && op <= 162); }

typedef struct { UINT* t; UINT n; } tokens;
static void put(tokens* o, UINT v) { o->t[o->n++] = v; }
static void put4(tokens* o, float a, float b, float c, float d)
{
    float f[4];
    f[0] = a; f[1] = b; f[2] = c; f[3] = d;
    put(o, FLOAT4);
    memcpy(o->t + o->n, f, sizeof f);
    o->n += 4;
}

#define OPERANDS 8
// The operands of one instruction. "head": where they start.
static int read_operands(const UINT* t, UINT length, operand a[OPERANDS], UINT* n, UINT* head)
{
    UINT at = 1, i;
    for (i = 0; t[i] >> 31; i++) if (++at >= length) return 0;   // SM5 says more about the texture
    *head = at;
    for (*n = 0; at < length; at += a[(*n)++].length)
        if (*n == OPERANDS || !read_operand(t, at, length, &a[*n], 0)) return 0;
    return 1;
}

static int is_screen(const slots* s, const operand* a)
{
    int k;
    for (k = 0; k < SCREENS; k++) if (a->type == IS_TEXTURE && a->index[0] == s->screen[k]) return 1;
    return 0;
}

// ---- is it wrong in the corner? -----------------------------------------
// Not when the place goes from the constant straight into a read of the screen's textures, as in most materials.

enum { OP_BREAKC = 3, OP_CONTINUEC = 8, OP_DISCARD = 13, OP_DP2 = 15, OP_DP3 = 16, OP_DP4 = 17, OP_ENDIF = 21, OP_ENDLOOP = 22, OP_ENDSWITCH = 23,
       OP_IF = 31, OP_IMUL = 38, OP_LOOP = 48, OP_MAD = 50, OP_RETC = 63, OP_SWITCH = 76, OP_SINCOS = 77, OP_UDIV = 78, OP_UMUL = 81, OP_SWAPC = 142 };

static UINT parts_read(UINT token, UINT wanted)
{
    UINT i, parts = 0;
    if ((token & 3) != 2) return 15;
    if (((token >> 2) & 3) == 2) return 1u << ((token >> 4) & 3);
    if (((token >> 2) & 3) == 0) return (token >> 4) & 15;
    for (i = 0; i < 4; i++) if (wanted >> i & 1) parts |= 1u << ((token >> (4 + 2 * i)) & 3);
    return parts;
}

// 1: it is, or it is not understood well enough to say no.
static int is_wrong(const UINT* t, UINT count, const slots* s)
{
    static const UCHAR k_no_result[] = { OP_BREAKC, OP_CONTINUEC, OP_DISCARD, OP_IF, OP_RETC, OP_SWITCH };
    unsigned char place[256] = { 0 };      // the parts of each register that hold the place on the screen
    int pass, depth;
    for (pass = 0; pass < 2; pass++) {     // twice, for what a loop brings back to its start
        UINT at = 2, length;
        for (depth = 0; at < count; at += length) {
            operand a[OPERANDS];
            UINT op = t[at] & 0x7FF, n, head, i, results = 1, wanted = 15;
            int screen = 0, constant = 0;
            length = op == OP_CUSTOM ? (at + 1 < count ? t[at + 1] : 0) : (t[at] >> 24) & 127;
            if (!length || length > count - at) return 1;
            if (is_declaration(op)) continue;
            if (op == OP_IF || op == OP_LOOP || op == OP_SWITCH) depth++;
            if (op == OP_ENDIF || op == OP_ENDLOOP || op == OP_ENDSWITCH) depth--;
            if (!read_operands(t + at, length, a, &n, &head)) return 1;
            if (memchr(k_no_result, (int)op, sizeof k_no_result) && op < 256) results = 0;
            if (op == OP_SINCOS || op == OP_UDIV || op == OP_IMUL || op == OP_UMUL || op == OP_SWAPC) results = 2;
            for (i = 0; i < n; i++) {
                screen |= is_screen(s, &a[i]);
                if (a[i].type == IS_CONSTANT && a[i].index[0] == s->constants && (a[i].index[1] == 0 || !a[i].plain)) constant = 1;
            }
            if (constant && op != OP_MAD) return 1;
            if (results == 1 && n) wanted = parts_read(t[at + a[0].at], 15);
            if (op == OP_DP2) wanted = 3;
            if (op == OP_DP3) wanted = 7;
            if (op == OP_DP4 || op == OP_SAMPLE || op == OP_SAMPLE_L) wanted = 15;
            for (i = results; i < n; i++) {
                int read = (op == OP_SAMPLE || op == OP_SAMPLE_L) && i == 1;
                if (a[i].type != IS_TEMP) continue;
                if (a[i].index[0] >= sizeof place) return 1;
                if (place[a[i].index[0]] & parts_read(t[at + a[i].at], read ? 3 : wanted) && !(read && screen)) return 1;
            }
            for (i = 0; i < results && i < n; i++) {
                UINT parts = parts_read(t[at + a[i].at], 15);
                if (a[i].type != IS_TEMP) { if (constant) return 1; continue; }
                if (a[i].index[0] >= sizeof place) return 1;
                if (constant) place[a[i].index[0]] |= (unsigned char)parts;
                else if (depth <= 0) place[a[i].index[0]] &= (unsigned char)~parts;
            }
        }
    }
    return 0;
}

int corner_shader_fits(const void* code, UINT size)
{
    const unsigned char* p = (const unsigned char*)code;
    slots s;
    UINT i, n;
    if (!read_slots(p, size, &s)) return 0;
    for (i = 0; i < parts_of(p, size); i++) {
        const unsigned char* d = part_at(p, size, i, &n);
        if (d && (!memcmp(d, "SHEX", 4) || !memcmp(d, "SHDR", 4))) return n >= 12 && n % 4 == 0 && is_wrong((const UINT*)(d + 8), n / 4, &s);
    }
    return 0;
}

// ---- the change ---------------------------------------------------------

// One instruction, not a declaration. S and U are the numbers of the two new registers.
static int change(const UINT* t, UINT length, const slots* s, const float small_[2], const float last[2], UINT S, UINT U, tokens* o)
{
    operand a[OPERANDS];
    UINT op = t[0] & 0x7FF, n, i, k, head, start;
    int reads = 0;
    if (!read_operands(t, length, a, &n, &head)) return 0;
    for (i = 0; i < n; i++) {
        reads |= is_screen(s, &a[i]);
        if (a[i].type == IS_CONSTANT && a[i].index[0] == s->constants && !a[i].plain) return 0;
    }
    if (reads) {
        if ((op != OP_SAMPLE && op != OP_SAMPLE_L) || n < 4 || !a[1].plain || (a[1].type != IS_TEMP && a[1].type != IS_INPUT)) return 0;
        put(o, OP_MUL | SATURATE | LENGTH(8 + a[1].length));
        put(o, DST_XY); put(o, U);
        for (k = 0; k < a[1].length; k++) put(o, t[a[1].at + k]);
        put4(o, small_[0], small_[1], 0, 0);
        put(o, OP_MIN | LENGTH(10));
        put(o, DST_XY); put(o, U);
        put(o, SRC_XYXX); put(o, U);
        put4(o, last[0], last[1], 0, 0);
    }
    start = o->n;
    for (k = 0; k < head; k++) put(o, t[k]);
    for (i = 0; i < n; i++) {
        const UINT* from = t + a[i].at;
        if (reads && i == 1) { put(o, SRC_XYXX); put(o, U); }
        else if (a[i].type == IS_CONSTANT && a[i].index[0] == s->constants && a[i].index[1] == 0) {
            put(o, (from[0] & 0x80000FFFu) | 0x00100000u);   // the same parts of a register
            if (from[0] >> 31) put(o, from[1]);
            put(o, S);
        }
        else for (k = 0; k < a[i].length; k++) put(o, from[k]);
    }
    if (o->n - start > 127) return 0;
    o->t[start] = (o->t[start] & ~LENGTH(127)) | LENGTH(o->n - start);
    return 1;
}

static int rewrite(const UINT* t, UINT count, const slots* s, const float small_[2], const float last[2], tokens* o)
{
    UINT at = 2, S = ~0u;
    int begun = 0;
    if (count < 3 || t[1] != count) return 0;
    put(o, t[0]); put(o, 0);
    while (at < count) {
        UINT op = t[at] & 0x7FF, length = (t[at] >> 24) & 127, k;
        if (op == OP_CUSTOM) length = at + 1 < count ? t[at + 1] : 0;
        if (!length || length > count - at) return 0;
        if (is_declaration(op)) {
            if (begun && op != OP_CUSTOM) return 0;
            for (k = 0; k < length; k++) put(o, t[at + k]);
            if (op == OP_TEMPS) { S = t[at + 1]; o->t[o->n - 1] = S + 2; }
        } else {
            if (S > 4000) return 0;
            if (!begun) {
                put(o, OP_MUL | LENGTH(11));
                put(o, DST_XYZW); put(o, S);
                put(o, 0x00208E46u); put(o, s->constants); put(o, 0);   // the constant, x to w
                put4(o, 1 / small_[0], 1 / small_[1], 1 / small_[1], 1 / small_[0]);   // scale x y, then shift y x
                begun = 1;
            }
            if (!change(t + at, length, s, small_, last, S, S + 1, o)) return 0;
        }
        at += length;
    }
    o->t[1] = o->n;
    return begun;
}

void* corner_shader_code(const void* code, UINT size, UINT width, UINT height, UINT full_width, UINT full_height, UINT* new_size)
{
    const unsigned char* p = (const unsigned char*)code;
    unsigned char* out;
    slots s;
    float small_[2], last[2];
    UINT h[4], i, n, at, parts, done = 0;
    if (!read_slots(p, size, &s) || !width || !height) return NULL;
    checksum(p, size, h);
    if (memcmp(h, p + 4, sizeof h)) return NULL;
    small_[0] = (float)width / full_width; small_[1] = (float)height / full_height;
    last[0] = (width - 0.5f) / full_width; last[1] = (height - 0.5f) / full_height;
    out = (unsigned char*)calloc(1, size * 8 + 256);         // no instruction gets this much longer
    if (!out) return NULL;
    parts = parts_of(p, size);
    memcpy(out, p, 32);
    at = 32 + parts * 4;
    for (i = 0; i < parts; i++) {
        const unsigned char* d = part_at(p, size, i, &n);
        if (!d) break;
        memcpy(out + 32 + i * 4, &at, 4);
        memcpy(out + at, d, 8);
        if (!memcmp(d, "SHEX", 4) || !memcmp(d, "SHDR", 4)) {
            tokens o;
            o.t = (UINT*)(out + at + 8); o.n = 0;
            if (n % 4 || !rewrite((const UINT*)(d + 8), n / 4, &s, small_, last, &o)) break;
            n = o.n * 4;
            memcpy(out + at + 4, &n, 4);
            done++;
        } else memcpy(out + at + 8, d + 8, n);
        at += 8 + n;
    }
    if (i < parts || done != 1) { free(out); return NULL; }
    memcpy(out + 24, &at, 4);
    checksum(out, at, h);
    memcpy(out + 4, h, sizeof h);
    *new_size = at;
    return out;
}

// The code of the shader's instructions, inside "p". NULL when there is none.
static unsigned char* instructions_of(unsigned char* p, UINT size, UINT* count)
{
    UINT i, n;
    for (i = 0; i < parts_of(p, size); i++) {
        const unsigned char* d = part_at(p, size, i, &n);
        if (!d || (memcmp(d, "SHEX", 4) && memcmp(d, "SHDR", 4)) || n < 12 || n % 4) continue;
        *count = n / 4;
        return (unsigned char*)d + 8;
    }
    return NULL;
}

// HDAO looks 2 to 10 pixels away, whatever the size of the picture: "part of a register * a whole number", the register
// holds a sine or cosine. In a small scene that is too wide by full / small. Nothing else in the two shaders looks like that.
static int shorten(unsigned char* code, UINT count, float small_)
{
    UINT at = 2, length;
    int found = 0;
    for (; at < count; at += length) {
        const UINT op = rd32(code + at * 4);
        unsigned char* number = code + (at + 6) * 4;
        float v;
        length = (op & 0x7FF) == OP_CUSTOM ? (at + 1 < count ? rd32(code + at * 4 + 4) : 0) : (op >> 24) & 127;
        if (!length || length > count - at) return 0;
        if ((op & 0x7FF) != OP_MUL || length != 7 || rd32(code + (at + 5) * 4) != 0x00004001u) continue;
        memcpy(&v, number, sizeof v);
        if (fabsf(v) < 2 || fabsf(v) > 12 || v != floorf(v)) continue;
        v = v * small_ + (v < 0 ? -0.5f : 0.5f) * (1 - small_);   // the shader cuts to whole pixels, half of one on average
        memcpy(number, &v, sizeof v);
        found++;
    }
    return found;
}

// HDAO also works out where a pixel is in the view with place * 2 - 1, for the whole texture. In the corner the 2 has to
// be 2 * full / small. It is written into the shader, twice in a row: (0, 0, 2, 2) or (2, 2, 0, 0).
void* corner_occlusion_code(const void* code, UINT size, float grow_x, float grow_y)
{
    static const float k_two[2][4] = { { 0, 0, 2, 2 }, { 2, 2, 0, 0 } };
    unsigned char* out;
    UINT h[4], at, count;
    int found = 0, k;
    if (!parts_of((const unsigned char*)code, size)) return NULL;
    checksum((const unsigned char*)code, size, h);
    if (memcmp(h, (const unsigned char*)code + 4, sizeof h)) return NULL;
    out = (unsigned char*)malloc(size);
    if (!out) return NULL;
    memcpy(out, code, size);
    for (at = 32; at + 20 <= size; at += 4)
        for (k = 0; k < 2; k++) {
            float two[2];
            if (rd32(out + at) != FLOAT4 || memcmp(out + at + 4, k_two[k], 16)) continue;
            two[0] = 2 * grow_x; two[1] = 2 * grow_y;
            memcpy(out + at + (k ? 4 : 12), two, sizeof two);
            found++;
            break;
        }
    code = instructions_of(out, size, &count);
    if (!found || !code || !shorten((unsigned char*)code, count, 1 / grow_y)) { free(out); return NULL; }
    checksum(out, size, h);
    memcpy(out + 4, h, sizeof h);
    return out;
}

// SSAO (High and lower) looks around in parts of the whole texture, in directions from a small noise texture:
// noise * 2 - 1. Shorter directions make it narrower on the screen and leave the depth it compares with as it is.
void* corner_simple_occlusion_code(const void* code, UINT size, float grow_x, float grow_y)
{
    static const float k_two[4] = { 2, 2, 2, 2 }, k_one[4] = { -1, -1, -1, -1 };
    unsigned char *out, *place = NULL;
    UINT h[4], at;
    int k;
    if (!parts_of((const unsigned char*)code, size)) return NULL;
    checksum((const unsigned char*)code, size, h);
    if (memcmp(h, (const unsigned char*)code + 4, sizeof h)) return NULL;
    out = (unsigned char*)malloc(size);
    if (!out) return NULL;
    memcpy(out, code, size);
    for (at = 32; at + 40 <= size; at += 4) {
        if (rd32(out + at) != FLOAT4 || memcmp(out + at + 4, k_two, 16) || rd32(out + at + 20) != FLOAT4 || memcmp(out + at + 24, k_one, 16)) continue;
        if (place) { free(out); return NULL; }
        place = out + at;
    }
    if (!place) { free(out); return NULL; }
    for (k = 0; k < 4; k++) {           // x y and z w are two directions
        float two = 2 / (k & 1 ? grow_y : grow_x), one = -two / 2;
        memcpy(place + 4 + k * 4, &two, 4);
        memcpy(place + 24 + k * 4, &one, 4);
    }
    checksum(out, size, h);
    memcpy(out + 4, h, sizeof h);
    return out;
}

// The static: noise = (texture(place * 5 + a jump) - 0.5) * 2 + 1, by which the colour is multiplied. The four words of
// "* 2 + 1" are in the shader once, not far behind "- 0.5" and a 5 for both directions. That is so in all 480 shaders of
// the game's tears and in no other of its 7883 materials that use the place on the screen.
#define ONE_NUMBER 0x00004001u

static int is_number(const unsigned char* p, float v) { return rd32(p) == ONE_NUMBER && !memcmp(p + 4, &v, 4); }

static int has_fives(const unsigned char* p)     // a vector with two 5 and nothing else
{
    float v[4];
    int i, fives = 0;
    if (rd32(p) != FLOAT4) return 0;
    memcpy(v, p + 4, sizeof v);
    for (i = 0; i < 4; i++) { if (v[i] == 5) fives++; else if (v[i] != 0) return 0; }
    return fives == 2;
}

UINT corner_static_find(const void* code, UINT size)
{
    const unsigned char* p = (const unsigned char*)code;
    slots s;
    UINT at, found = 0, half = 0, five = 0;
    if (!read_slots(p, size, &s)) return 0;
    for (at = 32; at + 20 <= size; at += 4) {
        if (has_fives(p + at)) five = at;
        else if (is_number(p + at, -0.5f)) half = at;
        else if (is_number(p + at, 2) && is_number(p + at + 8, 1)) {
            if (found || !five || half < five || at - half > 64) return 0;
            found = at + 4;
        }
    }
    return found;
}

// Does nothing of what the instruction at "from" works out reach the shader's alpha or decide about a pixel?
static int only_in_color(const UINT* t, UINT count, UINT from)
{
    static const UCHAR k_no_result[] = { OP_BREAKC, OP_CONTINUEC, OP_DISCARD, OP_IF, OP_RETC, OP_SWITCH };
    unsigned char mark[256] = { 0 };       // the parts of each register that depend on it
    UINT at, length;
    int depth = 0;
    for (at = 2; at < from; at += length) {      // not one that is made in a branch: the other way may put something else there
        const UINT op = t[at] & 0x7FF;
        length = op == OP_CUSTOM ? t[at + 1] : (t[at] >> 24) & 127;
        if (!length || length > from - at) return 0;
        if (op == OP_IF || op == OP_SWITCH || op == OP_LOOP) depth++;
        if (op == OP_ENDIF || op == OP_ENDSWITCH || op == OP_ENDLOOP) depth--;
    }
    if (depth) return 0;
    for (at = from; at < count; at += length) {
        operand a[OPERANDS];
        const UINT op = t[at] & 0x7FF;
        UINT n, head, i, results = 1, wanted = 15;
        int marked = at == from;
        length = op == OP_CUSTOM ? (at + 1 < count ? t[at + 1] : 0) : (t[at] >> 24) & 127;
        if (!length || length > count - at || is_declaration(op) || op == OP_LOOP || !read_operands(t + at, length, a, &n, &head)) return 0;
        if (op == OP_IF || op == OP_SWITCH) depth++;
        if (op == OP_ENDIF || op == OP_ENDSWITCH) depth--;
        if (memchr(k_no_result, (int)op, sizeof k_no_result) && op < 256) results = 0;
        if (op == OP_SINCOS || op == OP_UDIV || op == OP_IMUL || op == OP_UMUL || op == OP_SWAPC) results = 2;
        if (results == 1 && n) wanted = parts_read(t[at + a[0].at], 15);
        if (op == OP_DP2) wanted = 3;
        if (op == OP_DP3) wanted = 7;
        if (op == OP_DP4 || op == OP_SAMPLE || op == OP_SAMPLE_L) wanted = 15;
        for (i = results; i < n; i++) {
            if (a[i].type != IS_TEMP) continue;
            if (a[i].index[0] >= sizeof mark) return 0;
            if (mark[a[i].index[0]] & parts_read(t[at + a[i].at], (op == OP_SAMPLE || op == OP_SAMPLE_L) && i == 1 ? 3 : wanted)) marked = 1;
        }
        if (marked && !results) return 0;
        for (i = 0; i < results && i < n; i++) {
            UINT parts = parts_read(t[at + a[i].at], 15);
            if (a[i].type == IS_OUTPUT && marked && parts & 8) return 0;
            if (a[i].type != IS_TEMP) continue;
            if (a[i].index[0] >= sizeof mark) return 0;
            if (marked) mark[a[i].index[0]] |= (unsigned char)parts;
            else if (depth <= 0) mark[a[i].index[0]] &= (unsigned char)~parts;
        }
    }
    return 1;
}

// The same static on what is translucent: tears that are not open yet, what is seen in them, the beam. There it is
//   place * 5 + a jump, a read of the noise there, noise * A + B
// with other numbers for each material. Returns where that last instruction starts, 0 when there is none or more than one.
static UINT find_grain(const UINT* t, UINT count)
{
    operand place = { 0 }, grain = { 0 };
    UINT at, length, found = 0, place_parts = 0, grain_parts = 0;
    for (at = 2; at < count; at += length) {
        operand a[OPERANDS];
        const UINT op = t[at] & 0x7FF;
        UINT n, head, i, parts;
        int fives = 0, constant = 0;
        length = op == OP_CUSTOM ? (at + 1 < count ? t[at + 1] : 0) : (t[at] >> 24) & 127;
        if (!length || length > count - at) return 0;
        if (is_declaration(op)) continue;
        if (!read_operands(t + at, length, a, &n, &head)) return 0;
        if (!n || a[0].type != IS_TEMP) continue;
        parts = parts_read(t[at + a[0].at], 15);
        if (op == OP_MAD && n == 4 && grain_parts && a[1].type == IS_TEMP && a[1].index[0] == grain.index[0] &&
            parts_read(t[at + a[1].at], parts) & grain_parts && t[at + a[2].at] == ONE_NUMBER && t[at + a[3].at] == ONE_NUMBER) {
            if (found) return 0;
            found = at;
        }
        for (i = 1; i < n; i++) {
            if (a[i].type == IS_NUMBER && has_fives((const unsigned char*)(t + at + a[i].at))) fives = 1;
            if (a[i].type == IS_CONSTANT) constant = 1;
        }
        i = op == OP_SAMPLE && n >= 2 && place_parts && a[1].type == IS_TEMP && a[1].index[0] == place.index[0] && (parts_read(t[at + a[1].at], 3) & place_parts);
        if (a[0].index[0] == place.index[0]) place_parts &= ~parts;
        if (a[0].index[0] == grain.index[0]) grain_parts &= ~parts;
        if (i) { grain = a[0]; grain_parts = parts; }
        if (op == OP_MAD && fives && constant) { place = a[0]; place_parts = parts; }
    }
    return found;
}

// Where in the bytecode the first of the two numbers is, 0 when the shader is not one of them or its static is in more than the color.
UINT corner_static_blended(const void* code, UINT size)
{
    unsigned char* p = (unsigned char*)code;
    slots s;
    UINT count, at = corner_static_find(code, size), from, length, number;
    const UINT* t;
    if (!read_slots(p, size, &s)) return 0;
    p = instructions_of(p, size, &count);
    if (!p) return 0;
    t = (const UINT*)p;
    if (at) {                                    // the instruction that this number is in
        number = (UINT)((const unsigned char*)code + at - p) / 4;
        for (from = 2; from < count; from += length) {
            length = (t[from] & 0x7FF) == OP_CUSTOM ? t[from + 1] : (t[from] >> 24) & 127;
            if (!length || length > count - from) return 0;
            if (from + length > number) break;
        }
        return from < count && only_in_color(t, count, from) ? at : 0;
    }
    from = find_grain(t, count);
    if (!from || !only_in_color(t, count, from)) return 0;
    return (UINT)(p - (const unsigned char*)code) + (from + ((t[from] >> 24) & 127) - 3) * 4;
}

void* corner_static_clean(const void* code, UINT size, UINT width, UINT height, UINT full_width, UINT full_height, UINT* new_size)
{
    static const float none = 0;
    UINT h[4], at = corner_static_find(code, size);
    unsigned char *clean, *corner;
    int blended = !at;
    if (blended) at = corner_static_blended(code, size);
    if (!at) return NULL;
    checksum((const unsigned char*)code, size, h);
    if (memcmp(h, (const unsigned char*)code + 4, sizeof h)) return NULL;
    clean = (unsigned char*)malloc(size);
    if (!clean) return NULL;
    memcpy(clean, code, size);
    if (blended) {                               // * 0 + what it is on average
        float number[2];
        memcpy(&number[0], clean + at, 4); memcpy(&number[1], clean + at + 8, 4);
        number[1] += number[0] / 2;
        memcpy(clean + at + 8, &number[1], 4);
    }
    memcpy(clean + at, &none, sizeof none);      // * 0 + 1
    checksum(clean, size, h);
    memcpy(clean + 4, h, sizeof h);
    *new_size = size;
    if (width == full_width && height == full_height) return clean;
    corner = (unsigned char*)corner_shader_code(clean, size, width, height, full_width, full_height, new_size);
    free(clean);
    return corner;
}

// Dust in a light shaft: two layers of one picture that slide, added to a mist that is two reads of another:
//   add  D.xyz, D, E          the layers
//   mul  D.xyz, D, a constant how strong
//   mad  X.xyz, M, N, D       mist * mist + dust; at most 8 instructions later
// Without the dust the last one becomes a mul, without the mist a mov, filled up with nop. All that follows multiplies, but
// for a colour that the editor adds to what is selected, which is 0 in the game.
enum { OP_ADD = 0, OP_MOV = 54, OP_NOP = 58 };
#define DST_XYZ 0x00100072u
#define SRC_XYZX 0x00100246u

// Where the "mad" starts, 0 for any other shader.
UINT corner_dust_find(const void* code, UINT size)
{
    unsigned char* p = (unsigned char*)code;
    slots s;
    UINT count, at, length, found = 0, sum = ~0u, dust = ~0u, since = 0;
    const UINT* t;
    // It has to fade in front of the scene by itself.
    if (!read_slots(p, size, &s) || s.screen[1] == ~0u) return 0;
    p = instructions_of(p, size, &count);
    if (!p) return 0;
    t = (const UINT*)p;
    for (at = 2; at < count; at += length, since++) {
        const UINT *i = t + at, op = i[0] & 0x7FF;
        length = op == OP_CUSTOM ? (at + 1 < count ? i[1] : 0) : (i[0] >> 24) & 127;
        if (!length || length > count - at) return 0;
        if (op == OP_ADD && length == 7 && i[1] == DST_XYZ && i[3] == SRC_XYZX && i[5] == SRC_XYZX && i[2] == i[4]) sum = i[2];
        else if (op == OP_MUL && length == 8 && i[1] == DST_XYZ && i[3] == SRC_XYZX && i[2] == i[4] && i[2] == sum && ((i[5] >> 12) & 0xFF) == IS_CONSTANT) { dust = sum; sum = ~0u; since = 0; }
        else {
            sum = ~0u;
            if (op != OP_MAD || length != 9 || i[1] != DST_XYZ || i[7] != SRC_XYZX || i[8] != dust || since > 8) continue;
            if (((i[3] >> 12) & 0xFF) != IS_TEMP || ((i[5] >> 12) & 0xFF) != IS_TEMP || i[3] >> 31 || i[5] >> 31) continue;
            if (found) return 0;
            found = (UINT)((const unsigned char*)i - (const unsigned char*)code);
        }
    }
    return found;
}

void* corner_dust_part(const void* code, UINT size, int dust)
{
    UINT h[4], at = corner_dust_find(code, size), i[9], k;
    unsigned char* out;
    if (!at) return NULL;
    checksum((const unsigned char*)code, size, h);
    if (memcmp(h, (const unsigned char*)code + 4, sizeof h)) return NULL;
    out = (unsigned char*)malloc(size);
    if (!out) return NULL;
    memcpy(out, code, size);
    memcpy(i, out + at, sizeof i);
    if (dust) { i[3] = i[7]; i[4] = i[8]; }
    k = dust ? 5 : 7;
    i[0] = (i[0] & ~(0x7FFu | LENGTH(127))) | (dust ? OP_MOV : OP_MUL) | LENGTH(k);
    for (; k < 9; k++) i[k] = OP_NOP | LENGTH(1);
    memcpy(out + at, i, sizeof i);
    checksum(out, size, h);
    memcpy(out + 4, h, sizeof h);
    return out;
}
