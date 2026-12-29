#include "shader_store.h"
#include "corner_shader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Object pointer to record number. An address that is used again just gets its new record, since
// every creation passes through here.
typedef struct { void* object; int record; } map_entry;
typedef struct { map_entry* e; UINT cap, used; } map;

static SRWLOCK g_lock = SRWLOCK_INIT;
static map g_shaderMap, g_layoutMap;
static shader_record* g_records;
static int g_count, g_cap;
static int* g_byHash;           // open addressing over g_records, record + 1
static UINT g_byHashCap;
static HANDLE g_file = INVALID_HANDLE_VALUE;
static LONGLONG g_fileSize;
static layout_record* g_layouts[2048];
static int g_layoutCount;

static UINT slot_of(const void* p, UINT cap) { return (UINT)(((uintptr_t)p >> 3) * 2654435761u) & (cap - 1); }

static int map_find(const map* m, void* object)
{
    UINT i;
    if (!m->cap) return -1;
    for (i = slot_of(object, m->cap); m->e[i].object; i = (i + 1) & (m->cap - 1))
        if (m->e[i].object == object) return m->e[i].record;
    return -1;
}

static void map_put(map* m, void* object, int record)
{
    UINT i;
    if ((m->used + 1) * 4 > m->cap * 3) {
        map bigger = { 0 };
        bigger.cap = m->cap ? m->cap * 2 : 1024;
        bigger.e = (map_entry*)calloc(bigger.cap, sizeof *bigger.e);
        if (!bigger.e) return;
        for (i = 0; i < m->cap; i++) if (m->e[i].object) map_put(&bigger, m->e[i].object, m->e[i].record);
        free(m->e);
        *m = bigger;
    }
    for (i = slot_of(object, m->cap); m->e[i].object; i = (i + 1) & (m->cap - 1))
        if (m->e[i].object == object) { m->e[i].record = record; return; }
    m->e[i].object = object;
    m->e[i].record = record;
    m->used++;
}

static uint64_t fnv(const void* data, SIZE_T n)
{
    const unsigned char* p = (const unsigned char*)data;
    uint64_t h = 14695981039346656037ull;
    while (n--) h = (h ^ *p++) * 1099511628211ull;
    return h;
}

void shaders_init(void)
{
    char dir[MAX_PATH], path[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, dir) || !GetTempFileNameA(dir, "dla", 0, path)) return;
    g_file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (g_file == INVALID_HANDLE_VALUE) logf_("shaders: no temporary file (%lu), bytecode is not kept", GetLastError());
}

static int by_hash(uint64_t hash, int add)
{
    UINT i;
    int k;
    if ((UINT)(g_count + 1) * 2 > g_byHashCap) {
        UINT cap = g_byHashCap ? g_byHashCap * 2 : 4096;
        int* t = (int*)calloc(cap, sizeof *t);
        if (!t) return -1;
        for (k = 0; k < g_count; k++) {
            for (i = (UINT)g_records[k].hash & (cap - 1); t[i]; i = (i + 1) & (cap - 1)) { }
            t[i] = k + 1;
        }
        free(g_byHash);
        g_byHash = t;
        g_byHashCap = cap;
    }
    for (i = (UINT)hash & (g_byHashCap - 1); g_byHash[i]; i = (i + 1) & (g_byHashCap - 1))
        if (g_records[g_byHash[i] - 1].hash == hash) return g_byHash[i] - 1;
    if (add >= 0) g_byHash[i] = add + 1;
    return -1;
}

void shaders_add(void* object, char stage, const void* code, SIZE_T size)
{
    uint64_t hash = fnv(code, size);
    int r;
    AcquireSRWLockExclusive(&g_lock);
    r = by_hash(hash, -1);
    if (r < 0) {
        if (g_count == g_cap) {
            int cap = g_cap ? g_cap * 2 : 1024;
            shader_record* bigger = (shader_record*)realloc(g_records, (size_t)cap * sizeof *bigger);
            if (bigger) { g_records = bigger; g_cap = cap; }
        }
        if (g_count < g_cap && g_byHash) {
            shader_record* s = &g_records[g_count];
            OVERLAPPED at = { 0 };
            DWORD done = 0;
            s->hash = hash;
            s->size = (UINT)size;
            s->stage = stage;
            s->offset = -1;
            memset(&s->skin, 0, sizeof s->skin);
            s->tear = stage != 'p' ? 0 : (corner_static_find(code, (UINT)size) ? TEAR_SOLID : 0) | (corner_static_blended(code, (UINT)size) ? TEAR_BLENDED : 0);
            s->dust = stage == 'p' && corner_dust_find(code, (UINT)size) != 0;
            s->uses_place = stage == 'p' && corner_shader_fits(code, (UINT)size);
            if (stage == 'v') skin_shader_read(code, (UINT)size, &s->skin);
            at.Offset = (DWORD)g_fileSize;
            at.OffsetHigh = (DWORD)(g_fileSize >> 32);
            if (g_file != INVALID_HANDLE_VALUE && WriteFile(g_file, code, (DWORD)size, &done, &at) && done == size) {
                s->offset = g_fileSize;
                g_fileSize += (LONGLONG)size;
            }
            by_hash(hash, g_count);
            r = g_count++;
        }
    }
    if (r >= 0) map_put(&g_shaderMap, object, r);
    ReleaseSRWLockExclusive(&g_lock);
}

int shaders_find(void* object)
{
    int r;
    AcquireSRWLockShared(&g_lock);
    r = map_find(&g_shaderMap, object);
    ReleaseSRWLockShared(&g_lock);
    return r;
}

uint64_t shaders_hash(void* object)
{
    uint64_t hash;
    int r;
    AcquireSRWLockShared(&g_lock);
    r = map_find(&g_shaderMap, object);
    hash = r >= 0 ? g_records[r].hash : 0;
    ReleaseSRWLockShared(&g_lock);
    return hash;
}

int shaders_uses_place(void* object)
{
    int r;
    AcquireSRWLockShared(&g_lock);
    r = map_find(&g_shaderMap, object);
    if (r >= 0 && !g_records[r].uses_place) r = -1;
    ReleaseSRWLockShared(&g_lock);
    return r;
}

int shaders_tear(void* object)
{
    int r;
    AcquireSRWLockShared(&g_lock);
    r = map_find(&g_shaderMap, object);
    if (r >= 0 && !g_records[r].tear) r = -1;
    ReleaseSRWLockShared(&g_lock);
    return r;
}

int shaders_dust(void* object)
{
    int r;
    AcquireSRWLockShared(&g_lock);
    r = map_find(&g_shaderMap, object);
    if (r >= 0 && !g_records[r].dust) r = -1;
    ReleaseSRWLockShared(&g_lock);
    return r;
}

void shaders_skin(void* object, shader_skin* out)
{
    int r;
    memset(out, 0, sizeof *out);
    AcquireSRWLockShared(&g_lock);
    r = map_find(&g_shaderMap, object);
    if (r >= 0) *out = g_records[r].skin;
    ReleaseSRWLockShared(&g_lock);
}

int shaders_get(int record, shader_record* out)
{
    int ok;
    AcquireSRWLockShared(&g_lock);
    ok = record >= 0 && record < g_count;
    if (ok) *out = g_records[record];
    ReleaseSRWLockShared(&g_lock);
    return ok;
}

int shaders_read(int record, void* out)
{
    shader_record s;
    OVERLAPPED at = { 0 };
    DWORD done = 0;
    if (!shaders_get(record, &s) || s.offset < 0) return 0;
    at.Offset = (DWORD)s.offset;
    at.OffsetHigh = (DWORD)(s.offset >> 32);
    return ReadFile(g_file, out, s.size, &done, &at) && done == s.size;
}

int shaders_count(void) { return g_count; }

void layouts_add(void* object, const D3D11_INPUT_ELEMENT_DESC* e, UINT n)
{
    layout_record* l;
    size_t size = offsetof(layout_record, e) + n * sizeof l->e[0];
    UINT i;
    int r;
    if (!n || n > 32) return;
    l = (layout_record*)calloc(1, size);
    if (!l) return;
    l->count = (int)n;
    for (i = 0; i < n; i++) {
        strncpy_s(l->e[i].name, sizeof l->e[i].name, e[i].SemanticName, _TRUNCATE);
        l->e[i].index = (UCHAR)e[i].SemanticIndex;
        l->e[i].slot = (UCHAR)e[i].InputSlot;
        l->e[i].instanced = e[i].InputSlotClass == D3D11_INPUT_PER_INSTANCE_DATA;
        l->e[i].format = e[i].Format;
        l->e[i].offset = e[i].AlignedByteOffset;
        if (!_strnicmp(e[i].SemanticName, "BLENDIND", 8) || !_strnicmp(e[i].SemanticName, "BLENDWEIGHT", 11))
            l->skinned = 1;
    }
    AcquireSRWLockExclusive(&g_lock);
    for (r = 0; r < g_layoutCount; r++)
        if (g_layouts[r]->count == l->count && !memcmp(g_layouts[r], l, size)) break;
    if (r < g_layoutCount) free(l);
    else if (g_layoutCount < (int)(sizeof g_layouts / sizeof g_layouts[0])) g_layouts[g_layoutCount++] = l;
    else { free(l); r = -1; }
    if (r >= 0) map_put(&g_layoutMap, object, r);
    ReleaseSRWLockExclusive(&g_lock);
}

int layouts_find(void* object)
{
    int r;
    AcquireSRWLockShared(&g_lock);
    r = map_find(&g_layoutMap, object);
    ReleaseSRWLockShared(&g_lock);
    return r;
}

const layout_record* layouts_get(int record)
{
    return record >= 0 && record < g_layoutCount ? g_layouts[record] : NULL;
}
