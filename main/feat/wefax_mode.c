// F10: see wefax_mode.h.
//
// NVS is written from the LVGL task and the web server task, both with
// internal-RAM stacks. Never call a setter from a PSRAM-stack task.
#include "wefax_mode.h"
#include "nvs.h"

#define NS "wefax"

// DWD Pinneberg and Northwood, assigned frequencies.
const wefax_station_t wefax_stations[] = {
    { "DWD 3855",   3855000 }, { "DWD 7880",   7880000 }, { "DWD 13882", 13882500 },
    { "GYA 2618",   2618500 }, { "GYA 4610",   4610000 }, { "GYA 8040",   8040000 },
    { "GYA 11086", 11086500 },
};
const int wefax_nstations = sizeof wefax_stations / sizeof wefax_stations[0];

static int s_en = -1, s_sel, s_stn, s_slant;    // s_en -1: not read yet

static void store(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, v);
    nvs_commit(h);
    nvs_close(h);
}

/* Read on the first use, which is in ui_init(), so the audio task, which also
 * asks, never reaches NVS. */
static void load_all(void)
{
    if (s_en >= 0) return;
    uint8_t en = 1, sel = 0, stn = 1;          // 7880 kHz
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "en", &en);
        nvs_get_u8(h, "sel", &sel);
        nvs_get_u8(h, "stn", &stn);
        int16_t sl = 0;
        nvs_get_i16(h, "slant", &sl);
        s_slant = sl;
        nvs_close(h);
    }
    s_sel = sel != 0;
    s_stn = stn < wefax_nstations ? stn : 1;
    s_en = en != 0;
}

bool wefax_mode_enabled(void) { load_all(); return s_en; }

void wefax_mode_set_enabled(bool on)
{
    if (wefax_mode_enabled() == on) return;
    s_en = on;
    store("en", on);
}

bool wefax_mode_active(void) { load_all(); return s_sel && s_en; }

void wefax_mode_select(bool wefax)
{
    load_all();
    if (s_sel == (int)wefax) return;
    s_sel = wefax;
    store("sel", wefax);
}

int wefax_mode_station(void) { load_all(); return s_stn; }

void wefax_mode_set_station(int i)
{
    load_all();
    if (i < 0 || i >= wefax_nstations || i == s_stn) return;
    s_stn = i;
    store("stn", (uint8_t)i);
}

int wefax_mode_slant(void) { load_all(); return s_slant; }

void wefax_mode_set_slant(int ppm)
{
    load_all();
    if (ppm > 2000) ppm = 2000;
    if (ppm < -2000) ppm = -2000;
    if (ppm == s_slant) return;
    s_slant = ppm;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i16(h, "slant", (int16_t)ppm);
    nvs_commit(h);
    nvs_close(h);
}
