// BioShock Infinite DLAA experiment - an .asi plugin for BioShock Infinite: Legacy Edition (x86).
//
// It hooks the game's renderer (d3d_hooks.c), writes down one frame when a key is pressed (trace.c) and,
// with [roundtrip] enabled=1, sends every frame through a 64-bit helper (roundtrip.c), which can run
// DLAA. It never writes to game files or saves, only to its own log and to the dlaa-trace folder next to
// it. It does nothing in another program, in another build of the game
// or when the game does not use Direct3D 11.

#include "../../src/version.h"
#include "plugin.h"
#include "d3d_hooks.h"
#include "roundtrip.h"
#include "trace.h"
#include <share.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAME_EXE "BioShockInfinite.exe"

config g_cfg;
char g_dir[MAX_PATH];

static FILE* g_log;
static CRITICAL_SECTION g_logLock;
static char g_ini[MAX_PATH];

void logf_(const char* fmt, ...)
{
    SYSTEMTIME st;
    va_list ap;
    if (!g_log) return;
    GetLocalTime(&st);
    EnterCriticalSection(&g_logLock);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

static int ini_int(const char* sec, const char* key, int def, int low, int high)
{
    int v = (int)GetPrivateProfileIntA(sec, key, def, g_ini);
    return v < low ? low : v > high ? high : v;
}

// "F1" to "F24", or a virtual key code as a number. 0 when it is neither.
static int ini_key(const char* sec, const char* key, const char* def)
{
    char text[32];
    int f, v;
    GetPrivateProfileStringA(sec, key, def, text, sizeof text, g_ini);
    if (text[0] == 'F' || text[0] == 'f') {
        f = atoi(text + 1);
        return f >= 1 && f <= 24 ? VK_F1 + f - 1 : 0;
    }
    v = (int)strtol(text, NULL, 0);
    return v > 0 && v < 255 ? v : 0;
}

void ini_write(const char* sec, const char* key, const char* value)
{
    if (!WritePrivateProfileStringA(sec, key, value, g_ini)) logf_("ini: %s cannot be written (%lu)", key, GetLastError());
}

static uint64_t ini_hash(const char* sec, const char* key, const char* def)
{
    char text[32];
    GetPrivateProfileStringA(sec, key, def, text, sizeof text, g_ini);
    return _strtoui64(text, NULL, 16);
}

static float ini_float(const char* sec, const char* key, const char* def, float most)
{
    char text[32];
    float v;
    GetPrivateProfileStringA(sec, key, def, text, sizeof text, g_ini);
    v = (float)atof(text);
    return v < -most ? -most : v > most ? most : v == v ? v : 0;
}

static void read_dlaa(void)
{
    char preset[8], mode[16];
    int bypass = ini_int("roundtrip", "bypass", 0, 0, 1), copy = ini_int("dlaa", "debug_copy", 0, 0, 1), looks;
    GetPrivateProfileStringA("dlaa", "preset", "Auto", preset, sizeof preset, g_ini);
    g_cfg.preset = !_stricmp(preset, "K") ? 11 : !_stricmp(preset, "L") ? 12 : !_stricmp(preset, "M") ? 13 : 0;
    GetPrivateProfileStringA("dlaa", "mode", "DLAA", mode, sizeof mode, g_ini);
    for (g_cfg.mode = MODES - 1; g_cfg.mode > 0 && _stricmp(mode, roundtrip_mode_name(g_cfg.mode)); g_cfg.mode--) { }
    g_cfg.texture_bias = ini_float("dlaa", "texture_bias", "0", 3);
    g_cfg.exposure = ini_float("dlaa", "exposure", "0.1", 10);
    if (g_cfg.exposure < 0.01f) g_cfg.exposure = 0.01f;   // less, and dark places lose their steps
    g_cfg.exposure_key = ini_key("dlaa", "exposure_key", "0x6D");
    g_cfg.sharpness = max(0, ini_float("dlaa", "sharpness", "0", 1));
    g_cfg.show_motion = ini_int("dlaa", "debug_motion", 0, 0, 1);
    g_cfg.fixed_jitter[0] = ini_float("dlaa", "debug_jitter_x", "0", 200);
    g_cfg.fixed_jitter[1] = ini_float("dlaa", "debug_jitter_y", "0", 200);
    g_cfg.small_scene = ini_int("dlaa", "small_scene", 0, 0, 1);
    g_cfg.shafts_shader = ini_hash("dlaa", "light_shafts_shader", "4ab9826300c38429");
    g_cfg.distortion_shader = ini_hash("dlaa", "distortion_shader", "318c5000c6939479");
    g_cfg.rays_shader = ini_hash("dlaa", "light_shafts_vertex_shader", "7a03fde08a95596b");
    g_cfg.shafts_shader2 = ini_hash("dlaa", "light_shafts_shader_2", "4166f71cb97bbdc7");
    g_cfg.shadows = GetPrivateProfileIntA("dlaa", "shadows", 1, g_ini);
    g_cfg.tears = GetPrivateProfileIntA("dlaa", "tears", 1, g_ini);
    g_cfg.dust = GetPrivateProfileIntA("dlaa", "dust", 1, g_ini);
    g_cfg.detail = GetPrivateProfileIntA("dlaa", "detail", 1, g_ini);
    g_cfg.occlusion = GetPrivateProfileIntA("dlaa", "occlusion", 1, g_ini);
    g_cfg.occlusion_shader[0] = ini_hash("dlaa", "occlusion_shader", "f16641f4b22e2d04");
    g_cfg.occlusion_shader[1] = ini_hash("dlaa", "occlusion_shader_2", "51d074f41d0be508");
    g_cfg.occlusion_shader[2] = ini_hash("dlaa", "occlusion_shader_3", "a04b6537435551d5");
    g_cfg.configurator = GetPrivateProfileIntA("compatibility", "advanced_configurator", 1, g_ini);
    g_cfg.materials = GetPrivateProfileIntA("dlaa", "materials", 1, g_ini);
    looks = g_cfg.small_scene || g_cfg.show_motion || g_cfg.fixed_jitter[0] != 0 || g_cfg.fixed_jitter[1] != 0;
    g_cfg.camera = !bypass || looks;
    g_cfg.runtime = !bypass && !looks && !copy;
    g_cfg.jitter = !bypass && !looks && !ini_int("dlaa", "no_jitter", 0, 0, 1);
    g_cfg.motion = !ini_int("dlaa", "no_motion", 0, 0, 1);
    g_cfg.characters = g_cfg.camera && g_cfg.motion && ini_int("dlaa", "characters", 1, 0, 1);
    g_cfg.things = g_cfg.camera && g_cfg.motion && ini_int("dlaa", "things", 1, 0, 1);
}

static int host_is_game(void)
{
    char exe[MAX_PATH];
    const char* name;
    if (!GetModuleFileNameA(NULL, exe, MAX_PATH)) return 0;
    name = strrchr(exe, '\\');
    return _stricmp(name ? name + 1 : exe, GAME_EXE) == 0;
}

static void open_log(void)
{
    char path[MAX_PATH], prev[MAX_PATH];
    sprintf_s(path, MAX_PATH, "%s\\" FILE_STEM ".log", g_dir);
    sprintf_s(prev, MAX_PATH, "%s\\" FILE_STEM ".prev.log", g_dir);
    MoveFileExA(path, prev, MOVEFILE_REPLACE_EXISTING);
    g_log = _fsopen(path, "w", _SH_DENYWR);
}

static void attach(HINSTANCE inst)
{
    HMODULE pinned;
    char* slash;

    InitializeCriticalSection(&g_logLock);
    GetModuleFileNameA(inst, g_dir, MAX_PATH);
    slash = strrchr(g_dir, '\\');
    if (slash) *slash = 0;
    sprintf_s(g_ini, MAX_PATH, "%s\\" FILE_STEM ".ini", g_dir);
    if (ini_int("general", "log", 1, 0, 1)) open_log();
    logf_("BioShock Infinite DLSS " ENGINEFIX_VERSION);
    if (!ini_int("general", "enabled", 1, 0, 1)) {
        logf_("general: enabled=0 - nothing is hooked");
        return;
    }
    g_cfg.key = ini_key("trace", "key", "0");
    g_cfg.frames = ini_int("trace", "frames", 1, 1, 4);
    g_cfg.pictures = ini_int("trace", "pictures", 0, 0, 1);
    g_cfg.picture_width = ini_int("trace", "picture_width", 1280, 64, 8192);
    g_cfg.pictures_max = ini_int("trace", "pictures_max", 60, 0, 1000);
    g_cfg.constants_draws = ini_int("trace", "constants_draws", 24, 0, 1000);
    g_cfg.min_free_mb = ini_int("trace", "min_free_mb", 300, 0, 4000);
    g_cfg.rt_enabled = ini_int("roundtrip", "enabled", 1, 0, 1);
    g_cfg.rt_on = ini_int("roundtrip", "on", 0, 0, 1);
    g_cfg.rt_key = ini_key("roundtrip", "key", "0x6A");
    g_cfg.rt_timeout_ms = ini_int("roundtrip", "timeout_ms", 100, 5, 1000);
    g_cfg.rt_min_free_mb = ini_int("roundtrip", "min_free_mb", 400, 0, 4000);
    g_cfg.rt_retry_seconds = ini_int("roundtrip", "retry_seconds", 10, 1, 600);
    g_cfg.rt_shader = ini_hash("roundtrip", "shader", "554103251cc8923d");
    g_cfg.screen_text = ini_int("screen", "text", 1, 0, 1);
    g_cfg.menu_key = ini_key("screen", "menu_key", "0x6B");
    read_dlaa();
    logf_("config: key=0x%02X frames=%d pictures=%d picture_width=%d pictures_max=%d "
          "constants_draws=%d min_free_mb=%d", g_cfg.key, g_cfg.frames,
          g_cfg.pictures, g_cfg.picture_width, g_cfg.pictures_max, g_cfg.constants_draws,
          g_cfg.min_free_mb);

    // The hooks stay for the life of the process, so the code must too.
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            (LPCSTR)(void*)attach, &pinned)) {
        logf_("cannot pin the plugin (%lu) - nothing is hooked", GetLastError());
        return;
    }
    d3d_hooks_install();
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        if (host_is_game()) attach(inst);
    }
    return TRUE;
}
