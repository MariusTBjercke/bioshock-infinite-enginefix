// The 64-bit helper: starting it and talking to it over its pipe (include/dsf_dlss5_protocol.h).
// All of it may wait, so everything but helper_ask() with a short limit belongs to our own thread.
#pragma once
#include "plugin.h"
#include "../include/dsf_dlss5_protocol.h"

#define HELPER_FOLDER "dlaa"                      // below the plugin's own folder
#define HELPER_EXE    "dsf-dlss5-helper.exe"

typedef struct { HANDLE process, job, pipe, event; DWORD pid; } helper;

// These return NULL when it went well, and otherwise why not (text that stays valid).
const char* helper_start(helper* h, const char* options);
const char* helper_ask(helper* h, int type, const void* question, UINT question_size,
                       int answer_type, void* answer, UINT answer_size, double limit_ms);

int helper_installed(void);
int helper_has_runtime(void);   // nvngx_dlss.dll is next to it; the helper checks its signature
void helper_stop(helper* h);   // asks it to end, and ends it when it does not
double now_ms(void);
