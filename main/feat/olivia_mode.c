// F07/F08: see olivia_mode.h.
//
// NVS is written from the LVGL task and the web server task, both with
// internal-RAM stacks. Never call a setter from a PSRAM-stack task.
#include "olivia_mode.h"
#include <stdio.h>
#include "nvs.h"

#define NS "olivia"

static int s_en = -1, s_sel = -1, s_idx;    // -1: not read yet

static int load(const char *key, uint8_t def)
{
    nvs_handle_t h;
    uint8_t v = def;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, key, &v) != ESP_OK) v = def;
        nvs_close(h);
    }
    return v;
}

static void store(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, v);
    nvs_commit(h);
    nvs_close(h);
}

/* Read on the first use. That use is in ui_init() (the page build), so the
 * audio task, which also asks, never reaches NVS. */
static void load_all(void)
{
    if (s_en >= 0) return;
    s_sel = load("sel", 0) != 0;
    s_idx = load("mode", 0);                    // 0 = 8/250
    if (s_idx >= olivia_nmodes) s_idx = 0;
    s_en = load("en", 1) != 0;
}

bool olivia_mode_enabled(void)
{
    load_all();
    return s_en;
}

void olivia_mode_set_enabled(bool on)
{
    if (olivia_mode_enabled() == on) return;
    s_en = on;
    store("en", on);
}

bool olivia_mode_active(void)
{
    load_all();
    return s_sel && s_en;
}

void olivia_mode_select(bool olivia)
{
    load_all();
    if (s_sel == (int)olivia) return;
    s_sel = olivia;
    store("sel", olivia);
}

int olivia_mode_index(void)
{
    load_all();
    return s_idx;
}

olivia_mode_t olivia_mode_get(void)
{
    return olivia_modes[olivia_mode_index()];
}

void olivia_mode_set_index(int i)
{
    if (i < 0 || i >= olivia_nmodes || i == olivia_mode_index()) return;
    s_idx = i;
    store("mode", (uint8_t)i);
}

const char *olivia_mode_submode(char *buf, size_t len)
{
    // The ADIF 3.1.6 OLIVIA submodes; the other three modes have none.
    static const olivia_mode_t ADIF[] = {
        {4, 125}, {4, 250}, {8, 250}, {8, 500}, {16, 500}, {16, 1000}, {32, 1000},
    };
    olivia_mode_t m = olivia_mode_get();
    for (unsigned i = 0; i < sizeof ADIF / sizeof ADIF[0]; i++)
        if (ADIF[i].tones == m.tones && ADIF[i].bw == m.bw) {
            snprintf(buf, len, "OLIVIA %d/%d", m.tones, m.bw);
            return buf;
        }
    return NULL;
}

uint32_t olivia_mode_dial_hz(uint32_t band_hz, int region)
{
    // Olivia Digital DXers Club table (oliviadigitalmode.org, read 2026-12-12):
    // centre frequency minus 1500 Hz.
    static const uint32_t F[] = { 1837500, 3581500, 7071000, 10141500, 14071000,
                                  18097500, 21071000, 24921000, 28121000 };
    for (unsigned i = 0; i < sizeof F / sizeof F[0]; i++) {
        uint32_t d = band_hz > F[i] ? band_hz - F[i] : F[i] - band_hz;
        if (d >= 1500000u) continue;
        if (region == 2 && F[i] == 1837500) return 1825500;
        if (region == 2 && F[i] == 7071000) return 7038500;
        return F[i];
    }
    return 0;
}
