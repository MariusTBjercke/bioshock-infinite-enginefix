// Reads shader bytecode: a few facts while tracing, the full report afterwards.
#pragma once
#include "plugin.h"

#define CB_SLOTS 14
typedef struct {
    UINT cb_bytes[CB_SLOTS];   // size the shader declares for each constant buffer, 0 = not used
    int skinned;               // reads BLENDINDICES (vertex shader)
    int has_names;             // the RDEF part with variable names is there
} shader_facts;
int shader_facts_read(const void* code, UINT size, shader_facts* out);

typedef struct { UINT slot, offset, size, columns; int used, row_major; char name[56]; } shader_variable;
typedef struct { uint64_t hash; char stage; int count; shader_variable* v; } shader_names;

// Writes <folder>\<stage>s_<hash>.dxbc and .txt and returns the constant names. Loads
// d3dcompiler_47.dll on first use; without it only the bytecode is written.
void shader_report(const char* folder, int record, shader_names* names);
