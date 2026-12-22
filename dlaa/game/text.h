// A text file written through a small buffer.
#pragma once
#include "plugin.h"

typedef struct { HANDLE file; char* buffer; size_t used; } text_file;
int text_open(text_file* t, const char* path);
void text_printf(text_file* t, const char* fmt, ...);
void text_close(text_file* t);

// Appends to a fixed string, cutting off at the end.
typedef struct { char* p; size_t cap, used; } text_span;
void span_printf(text_span* s, const char* fmt, ...);
