// Shared by the parts of bioshock_infinite_dlaa.asi (x86, C).
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#define FILE_STEM "bioshock_infinite_dlaa"

typedef struct {
    int key;             // [trace] key, virtual key code
    int frames;          // [trace] frames, 1 to 4
    int pictures;        // [trace] pictures
    int picture_width;   // [trace] picture_width: a picture is thinned out to at most this
    int pictures_max;    // [trace] pictures_max
    int constants_draws; // [trace] constants_draws
    int min_free_mb;     // [trace] min_free_mb
    int late_seconds;    // [hooks] late_seconds
} config;

extern config g_cfg;
extern char g_dir[MAX_PATH];   // folder of this plugin

void logf_(const char* fmt, ...);
