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
    int rt_enabled;      // [roundtrip] enabled
    int rt_on;           // at the start; the menu saves it
    int rt_key;          // [roundtrip] key
    int rt_timeout_ms;   // [roundtrip] timeout_ms
    int rt_min_free_mb;  // [roundtrip] min_free_mb
    int rt_retry_seconds;   // [roundtrip] retry_seconds
    uint64_t rt_shader;  // [roundtrip] shader
    // From [roundtrip] bypass and [dlaa], see read_dlaa in plugin.c
    int camera;          // read the camera and draw motion vectors
    int runtime;         // the helper runs DLSS; otherwise it copies
    int jitter, motion;  // 0: left out, to find faults
    int characters;      // motion of their own for animated characters
    int things;          // and for rigid things that move
    int show_motion;     // the motion vectors instead of the picture
    float fixed_jitter[2];   // pixels, instead of the usual jitter
    int small_scene;     // the scene is drawn small and stretched, without DLSS
    int mode;            // [dlaa] mode: 0 DLAA, 1 Quality, 2 Balanced, 3 Performance
    float texture_bias;  // [dlaa] texture_bias, on top of the usual one when the scene is small
    uint64_t shafts_shader;   // [dlaa] light_shafts_shader: tone mapping, which reads the light shafts
    uint64_t rays_shader;     // [dlaa] light_shafts_vertex_shader: their first pass
    uint64_t distortion_shader;   // [dlaa] distortion_shader: applies distortion to the scene
    int materials;       // [dlaa] materials: 0 leaves the game's materials that are wrong in the corner as they are
    int shadows;         // [dlaa] shadows: 0 leaves the size of the shadow maps as the small scene makes it
    int dust;            // [dlaa] dust: 0 lets DLSS soften the dust in light shafts
    int tears;           // [dlaa] tears: 0 lets DLSS smooth the static of the tears
    int detail;          // [dlaa] detail: the same for how characters far away are animated
    int occlusion;       // [dlaa] occlusion: 0 leaves the game's own ambient occlusion wrong in a small scene
    uint64_t occlusion_shader[3];   // HDAO twice, SSAO
    int configurator;    // [compatibility] advanced_configurator: 0 leaves the VBAO of that mod alone
    uint64_t shafts_shader2;  // the game's other tone mapping shader
    int preset;          // 11 is K, 0 the one NVIDIA recommends for the mode
    float exposure;      // [dlaa] exposure, given to DLSS; below 1 small lamps keep more light
    int exposure_key;    // [dlaa] exposure_key
    float sharpness;     // [dlaa] sharpness, 0 (off) to 1, after DLSS; the menu changes it
    int screen_text;     // [screen] text
    int menu_key;        // [screen] menu_key
} config;

extern config g_cfg;
extern char g_dir[MAX_PATH];   // folder of this plugin

void logf_(const char* fmt, ...);
void ini_write(const char* sec, const char* key, const char* value);
