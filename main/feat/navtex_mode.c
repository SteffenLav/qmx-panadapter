// F09: see navtex_mode.h. NVS only from tasks with an internal stack, as in
// wefax_mode.c.
#include "navtex_mode.h"
#include "nvs.h"

#define NS "navtex"

static int s_en = -1, s_sel;    // s_en -1: not read yet

static void store(const char *key, bool v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, v);
    nvs_commit(h);
    nvs_close(h);
}

static void load_all(void)
{
    if (s_en >= 0) return;
    uint8_t en = 1, sel = 0;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "en", &en);
        nvs_get_u8(h, "sel", &sel);
        nvs_close(h);
    }
    s_sel = sel != 0;
    s_en = en != 0;
}

bool navtex_mode_enabled(void) { load_all(); return s_en; }

void navtex_mode_set_enabled(bool on)
{
    if (navtex_mode_enabled() == on) return;
    s_en = on;
    store("en", on);
}

bool navtex_mode_active(void) { load_all(); return s_sel && s_en; }

void navtex_mode_select(bool navtex)
{
    load_all();
    if (s_sel == (int)navtex) return;
    s_sel = navtex;
    store("sel", navtex);
}

uint32_t navtex_mode_dial_hz(void)
{
    uint32_t hz = 0;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, "dial", &hz);
        nvs_close(h);
    }
    return hz ? hz : NAVTEX_DIAL_HZ;
}

void navtex_mode_set_dial_hz(uint32_t hz)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "dial", hz);
    nvs_commit(h);
    nvs_close(h);
}
