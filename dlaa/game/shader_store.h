// What Direct3D 11 cannot tell later: the bytecode behind a shader object and the elements of an
// input layout. The bytecode goes to a temporary file (Windows deletes it when the game ends),
// so thousands of shaders cost about 40 bytes each in the 32-bit game.
#pragma once
#include "plugin.h"
#include <d3d11.h>

// What characters.c and things.c have to know of a vertex shader (skin_shader.c).
typedef struct {
    USHORT bones, origin, extension;   // bones 0: it is none for characters; offsets in slot 0
    USHORT rigid;                      // places a rigid thing: LocalToWorld is the start of slot 0, the view of slot 1
} shader_skin;

enum { TEAR_SOLID = 1, TEAR_BLENDED = 2 };       // for which draws

typedef struct {
    uint64_t hash;       // FNV-1a 64 of the bytecode, the same in every session
    LONGLONG offset;     // in the temporary file, -1 when it was not kept
    UINT size;
    char stage;          // 'v', 'g', 'p' or 'c'
    char tear;           // it has the static of the game's tears (tear_static.c): TEAR_SOLID, TEAR_BLENDED or both
    char dust;           // a light shaft with dust that slides over it (shaft_dust.c)
    char uses_place;     // a material that is wrong in the corner (corner_shader.c)
    shader_skin skin;
} shader_record;

typedef struct { char name[14]; UCHAR index, slot, instanced; UINT format, offset; } layout_element;
typedef struct {
    int count;
    int skinned;         // has BLENDINDICES or BLENDWEIGHT
    layout_element e[1];
} layout_record;

void shaders_init(void);
void shaders_add(void* object, char stage, const void* code, SIZE_T size);
int shaders_find(void* object);                       // record number or -1
uint64_t shaders_hash(void* object);                  // 0 when it is not known
int shaders_uses_place(void* object);                 // its record number if it is one, otherwise -1
int shaders_tear(void* object);                       // the same for the static of a tear
int shaders_dust(void* object);                       // the same for the dust in a light shaft
int shaders_get(int record, shader_record* out);
int shaders_read(int record, void* out);              // record.size bytes
int shaders_count(void);
void shaders_skin(void* object, shader_skin* out);
void skin_shader_read(const void* code, UINT size, shader_skin* out);

void layouts_add(void* object, const D3D11_INPUT_ELEMENT_DESC* e, UINT n);
int layouts_find(void* object);                       // record number or -1
const layout_record* layouts_get(int record);         // stays valid
