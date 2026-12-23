// Some of the game's materials move the scene picture by a number in the shader itself, in parts of the whole
// texture. This changes the number. Direct3D refuses bytecode whose checksum is wrong, so that is worked out again:
// MD5 with an ending of its own. The original's checksum is worked out first; if that is not right, nothing is made.
#include "shader_scale.h"
#include "shader_store.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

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

ID3D11PixelShader* shader_scaled(ID3D11Device* device, void* game_shader, float value, float x, float y)
{
    ID3D11PixelShader* made = NULL;
    shader_record s;
    unsigned char* code;
    float two[2];
    UINT h[4], i, at = 0, found = 0;
    int record = shaders_find(game_shader);
    if (!shaders_get(record, &s) || s.size < 64) return NULL;
    code = (unsigned char*)malloc(s.size);
    if (!code) return NULL;
    two[0] = two[1] = value;
    if (shaders_read(record, code) && !memcmp(code, "DXBC", 4)) {
        checksum(code, s.size, h);
        if (!memcmp(h, code + 4, sizeof h))
            for (i = 20; i + sizeof two <= s.size; i += 4) if (!memcmp(code + i, two, sizeof two)) { at = i; found++; }
        if (found == 1) {
            two[0] *= x; two[1] *= y;
            memcpy(code + at, two, sizeof two);
            checksum(code, s.size, h);
            memcpy(code + 4, h, sizeof h);
            if (FAILED(ID3D11Device_CreatePixelShader(device, code, s.size, NULL, &made))) made = NULL;
        }
    }
    free(code);
    return made;
}
