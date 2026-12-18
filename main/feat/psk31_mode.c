// F06: see psk31_mode.h.
//
// NVS is written from the LVGL task and the web server task, both with
// internal-RAM stacks. Never call a setter from a PSRAM-stack task.
#include "psk31_mode.h"
#include "nvs.h"

#define NS "psk31"

static int s_loaded, s_sel, s_63;

static int load(const char *key, uint8_t def)
{
    nvs_handle_t h;
    uint8_t v = def;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, key, &v) != ESP_OK) v = def;
        nvs_close(h);
    }
    return v != 0;
}

static void store(const char *key, bool v)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, v);
    nvs_commit(h);
    nvs_close(h);
}

/* Read both flags on the first use. That use is in ui_init() (the page build),
 * so the audio task, which also asks, never reaches NVS. */
static void load_all(void)
{
    if (s_loaded) return;
    s_sel = load("sel", 0);
    s_63 = load("b63", 0);
    s_loaded = 1;
}

bool psk31_mode_is_63(void)
{
    load_all();
    return s_63;
}

void psk31_mode_set_63(bool on)
{
    if (psk31_mode_is_63() == on) return;
    s_63 = on;
    store("b63", on);
}

bool psk31_mode_active(void)
{
    load_all();
    return s_sel;
}

void psk31_mode_select(bool psk31)
{
    load_all();
    if (s_sel == (int)psk31) return;
    s_sel = psk31;
    store("sel", psk31);
}

uint32_t psk31_mode_dial_hz(uint32_t band_hz)
{
    static const uint32_t F[] = { 1838000, 3580000, 7040000, 10142000, 14070000,
                                  18100000, 21070000, 24920000, 28120000 };
    for (unsigned i = 0; i < sizeof F / sizeof F[0]; i++) {
        uint32_t d = band_hz > F[i] ? band_hz - F[i] : F[i] - band_hz;
        if (d < 1500000u) return F[i];
    }
    return 0;
}
