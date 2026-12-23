#include "panel.h"
#include "helper_client.h"
#include "roundtrip.h"
#include "screen_text.h"
#include "text.h"
#include <stdio.h>
#include <string.h>

#define MESSAGE_MS 3000
#define GAVE_UP_MS 10000
#define NOTHING_MS 10000         // on, and no picture came back for so long

enum { ROW_DLAA, ROW_MODE, ROW_SHARP, ROW_LAMPS, ROW_MODEL, ROWS };
static int g_open, g_row, g_pressed;
static ULONGLONG g_until;              // the message goes away
static ULONGLONG g_cameAt;             // the last picture from DLSS, or when it was switched on
static float g_lamps;                  // the value - goes back to
static const float k_lamps[] = { 1, 0.5f, 0.25f, 0.1f, 0.05f, 0.02f };
#define LAMPS ((int)(sizeof k_lamps / sizeof *k_lamps))

static struct { double last, sum, worst, wait, helper, next; UINT frames, came; } g_n;
static struct { double ms, worst, wait, helper; } g_shown;

void __cdecl dlaa_panel_press(int key) { g_pressed = key; }

static int pressed(int key)
{
    static struct { unsigned char down, polled; } k[256];
    DWORD pid = 0;
    int down, press;
    SHORT now;
    if (!key) return 0;
    if (g_pressed == key) { g_pressed = 0; return 1; }
    // The lowest bit is a press since the last look, also when the key is up again. The first one may be old.
    now = GetAsyncKeyState(key);
    down = (now & 0x8000) != 0;
    press = !k[key].down && (down || (now & 1)) && k[key].polled;
    k[key].down = (unsigned char)down;
    k[key].polled = 1;
    if (press) GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return press && pid == GetCurrentProcessId();
}

static void set_lamps(float to, int keep)
{
    char text[16];
    roundtrip_set_exposure(to);
    if (to != 1) g_lamps = to;
    sprintf_s(text, sizeof text, "%g", to);
    logf_("dlaa: exposure %s", text);
    if (keep) ini_write("dlaa", "exposure", text);
}

// By the player, so the next start is the same. When it gives up by itself, nothing is saved.
static void set_on(int on)
{
    dlaa_roundtrip_switch(on);
    ini_write("roundtrip", "on", on ? "1" : "0");
}

static void change(int by)
{
    static const char* const k_model[] = { "Auto", "K", "L", "M" };   // 0, 11, 12, 13
    int i;
    if (g_row == ROW_DLAA) set_on(!roundtrip_look().on);
    if (g_row == ROW_MODE) {
        // From Performance on the left to DLAA on the right, and no further: right is always better.
        i = g_cfg.mode - by;
        if (i < 0 || i >= MODES) return;
        roundtrip_set_mode(i);
        ini_write("dlaa", "mode", roundtrip_mode_name(g_cfg.mode));
    }
    if (g_row == ROW_SHARP) {
        char text[16];
        i = (int)(g_cfg.sharpness * 10 + 0.5f) + by;
        g_cfg.sharpness = (i < 0 ? 0 : i > 10 ? 10 : i) / 10.0f;
        sprintf_s(text, sizeof text, "%g", g_cfg.sharpness);
        logf_("dlaa: sharpness %s", text);
        ini_write("dlaa", "sharpness", text);
    }
    if (g_row == ROW_LAMPS) {
        float now = roundtrip_look().exposure;
        for (i = 0; i < LAMPS - 1 && k_lamps[i] > now + 0.001f; i++) { }
        i += by;
        set_lamps(k_lamps[i < 0 ? 0 : i >= LAMPS ? LAMPS - 1 : i], 1);
    }
    if (g_row == ROW_MODEL) {
        i = ((g_cfg.preset ? g_cfg.preset - 10 : 0) + by + 4) % 4;
        g_cfg.preset = i ? i + 10 : 0;
        logf_("dlaa: preset %s", k_model[i]);
        ini_write("dlaa", "preset", k_model[i]);
        roundtrip_restart();
    }
}

static void keys(void)
{
    int show = 0, up, down, left, right;
    if (pressed(g_cfg.rt_key)) { set_on(!roundtrip_look().on); show = 1; }
    if (g_cfg.runtime && pressed(g_cfg.exposure_key)) { set_lamps(roundtrip_look().exposure == 1 ? g_lamps : 1, 0); show = 1; }
    if (pressed(g_cfg.menu_key)) g_open = !g_open;
    // Looked at also while the menu is closed. Otherwise a press from then, in the game, counts when it opens.
    // Without Num Lock the number pad gives the arrow keys.
    up = pressed(VK_NUMPAD8) | pressed(VK_UP);
    down = pressed(VK_NUMPAD2) | pressed(VK_DOWN);
    left = pressed(VK_NUMPAD4) | pressed(VK_LEFT);
    right = pressed(VK_NUMPAD6) | pressed(VK_RIGHT);
    if (g_open) {
        if (up) g_row = (g_row + ROWS - 1) % ROWS;
        if (down) g_row = (g_row + 1) % ROWS;
        if (left) change(-1);
        if (right) change(1);
    }
    if (show) g_until = GetTickCount64() + MESSAGE_MS;
}

static void count(const roundtrip_state_now* r)
{
    double t = now_ms();
    if (g_n.last > 0 && t - g_n.last < 1000) {
        g_n.frames++;
        g_n.sum += t - g_n.last;
        g_n.worst = max(g_n.worst, t - g_n.last);
        if (r->came_back) { g_n.came++; g_n.wait += r->wait_ms; g_n.helper += r->helper_ms; }
    }
    g_n.last = t;
    if (t < g_n.next) return;
    g_shown.ms = g_n.frames ? g_n.sum / g_n.frames : 0;
    g_shown.worst = g_n.worst;
    g_shown.wait = g_n.came ? g_n.wait / g_n.came : 0;
    g_shown.helper = g_n.came ? g_n.helper / g_n.came : 0;
    memset(&g_n, 0, sizeof g_n);
    g_n.last = t;
    g_n.next = t + 500;
}

static void row(text_span* s, int which, const char* name, const char* value)
{
    span_printf(s, "%s %s: %s\n", g_open && g_row == which ? ">" : "  ", name, value);
}

static void write(text_span* s, const roundtrip_state_now* r)
{
    char text[64];
    row(s, ROW_DLAA, g_cfg.mode ? "DLSS" : "DLAA", !r->on ? "OFF" : r->ready ? "ON" : "starting...");
    if (!r->on && r->why) span_printf(s, "     %s\n", r->why);
    if (r->on && g_cfg.runtime && GetTickCount64() - g_cameAt > NOTHING_MS)
        span_printf(s, "     No picture reaches DLSS here. In the game it needs bloom on and ScreenPercentage 100\n");
    if (r->width) sprintf_s(text, sizeof text, "%s (%ux%u)", roundtrip_mode_name(g_cfg.mode), r->width, r->height);
    else sprintf_s(text, sizeof text, "%s", roundtrip_mode_name(g_cfg.mode));
    if (g_cfg.mode || g_open) row(s, ROW_MODE, "Mode", text);
    if (r->on && r->no_small) span_printf(s, "     The scene is not drawn small: %s\n", r->no_small);
    sprintf_s(text, sizeof text, g_cfg.sharpness > 0 ? "%.0f%%" : "off", g_cfg.sharpness * 100);
    if (g_open) row(s, ROW_SHARP, "Sharpness", text);
    sprintf_s(text, sizeof text, r->exposure == 1 ? "as DLSS makes them" : "brighter (%g)", r->exposure);
    row(s, ROW_LAMPS, "Small lamps", text);
    if (!g_open) return;
    sprintf_s(text, sizeof text, g_cfg.preset ? "%c" : "Auto (%c)", 'A' + r->model - 1);
    row(s, ROW_MODEL, "DLSS model", text);
    if (g_shown.ms > 0) span_printf(s, "   %.0f fps, %.1f ms a frame, slowest %.1f ms\n", 1000 / g_shown.ms, g_shown.ms, g_shown.worst);
    if (g_shown.wait > 0) span_printf(s, "   Waiting for the picture %.1f ms, DLSS itself %.1f ms\n", g_shown.wait, g_shown.helper);
    span_printf(s, "   Arrow keys, or 8 2 4 6 on the number pad\n   NVIDIA DLSS, (c) NVIDIA Corporation");
}

void panel_frame(ID3D11Device* device, ID3D11DeviceContext* context, IDXGISwapChain* swap)
{
    static int broken;
    static const char* told;
    char text[1024] = "";
    text_span s = { text, sizeof text, 0 };
    roundtrip_state_now r;
    if (!roundtrip_enabled()) return;
    if (!g_lamps) g_lamps = g_cfg.exposure == 1 ? 0.1f : g_cfg.exposure;
    keys();
    r = roundtrip_look();
    count(&r);
    if (r.came_back || !r.on) g_cameAt = GetTickCount64();
    // It gave up by itself: say so, nobody pressed a key.
    if (r.why != told && r.why && !r.on) g_until = GetTickCount64() + GAVE_UP_MS;
    told = r.why;
    if (broken || !g_cfg.screen_text || (!g_open && GetTickCount64() >= g_until)) return;
    write(&s, &r);
    __try { screen_text_draw(device, context, swap, text); }
    __except (EXCEPTION_EXECUTE_HANDLER) { broken = 1; logf_("screen: an exception while drawing text, no more text"); }
}
