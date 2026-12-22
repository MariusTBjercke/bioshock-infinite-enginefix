#include "text.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define BUFFER (256 << 10)
#define LINE   8192

int text_open(text_file* t, const char* path)
{
    t->used = 0;
    t->buffer = (char*)malloc(BUFFER);
    t->file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (t->buffer && t->file != INVALID_HANDLE_VALUE) return 1;
    text_close(t);
    return 0;
}

static void flush(text_file* t)
{
    DWORD done;
    if (t->used) WriteFile(t->file, t->buffer, (DWORD)t->used, &done, NULL);
    t->used = 0;
}

void text_printf(text_file* t, const char* fmt, ...)
{
    va_list ap;
    int n;
    if (!t->buffer) return;
    if (t->used + LINE > BUFFER) flush(t);
    va_start(ap, fmt);
    n = _vsnprintf_s(t->buffer + t->used, LINE, _TRUNCATE, fmt, ap);
    va_end(ap);
    t->used += n < 0 ? LINE - 1 : (size_t)n;
}

void text_close(text_file* t)
{
    if (t->file && t->file != INVALID_HANDLE_VALUE) {
        if (t->buffer) flush(t);
        CloseHandle(t->file);
    }
    free(t->buffer);
    t->buffer = NULL;
    t->file = NULL;
}

void span_printf(text_span* s, const char* fmt, ...)
{
    va_list ap;
    int n;
    if (s->used + 1 >= s->cap) return;
    va_start(ap, fmt);
    n = _vsnprintf_s(s->p + s->used, s->cap - s->used, _TRUNCATE, fmt, ap);
    va_end(ap);
    s->used = n < 0 ? s->cap - 1 : s->used + (size_t)n;
}
