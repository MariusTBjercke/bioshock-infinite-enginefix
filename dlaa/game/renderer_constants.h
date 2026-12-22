// The renderer keeps six constant buffer objects for the vertex shader, and in each the memory that it
// gave to Direct3D last. So right after a draw its constants can be read there.
#pragma once
#include <windows.h>

int renderer_constants_known(const char* who);   // checks the code this relies on; "who" is for the log
// The memory of a slot, or NULL when it has fewer bytes than this. "size" (or NULL) gets what it has.
const float* renderer_constants(const void* renderer, int slot, UINT bytes, UINT* size);
UINT renderer_instances(const void* renderer);
