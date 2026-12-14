// F11: see sstv_mode.h. NVS only from tasks with an internal stack, as in
// wefax_mode.c.
#include "sstv_mode.h"
#include "nvs.h"
#include "cat/cat.h"

#define NS "sstv"

const uint32_t sstv_freqs[] = { 3730000, 7165000, 7171000, 14230000, 14233000,
                                21340000, 28680000 };
const int sstv_nfreqs = sizeof sstv_freqs / sizeof sstv_freqs[0];
static const char *const FREQ_BAND[] = { "80", "40", "40", "20", "20", "15", "10" };
#define FREQ_DEF 3                      // 14230

bool sstv_mode_freq_ok(int i)
{
    return i >= 0 && i < sstv_nfreqs && cat_radio_has_band(FREQ_BAND[i]);
}

static int s_en = -1, s_sel, s_frq, s_txm;     // s_en -1: not read yet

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
    uint8_t en = 1, sel = 0, frq = FREQ_DEF, txm = 0;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "en", &en);
        nvs_get_u8(h, "sel", &sel);
        nvs_get_u8(h, "frq", &frq);
        nvs_get_u8(h, "txm", &txm);
        nvs_close(h);
    }
    s_sel = sel != 0;
    s_frq = frq < sstv_nfreqs ? frq : FREQ_DEF;
    s_txm = txm < 3 ? txm : 0;
    s_en = en != 0;
}

bool sstv_mode_enabled(void) { load_all(); return s_en; }

void sstv_mode_set_enabled(bool on)
{
    if (sstv_mode_enabled() == on) return;
    s_en = on;
    store("en", on);
}

bool sstv_mode_active(void) { load_all(); return s_sel && s_en; }

void sstv_mode_select(bool sstv)
{
    load_all();
    if (s_sel == (int)sstv) return;
    s_sel = sstv;
    store("sel", sstv);
}

int sstv_mode_freq(void) { load_all(); return s_frq; }

void sstv_mode_set_freq(int i)
{
    load_all();
    if (i < 0 || i >= sstv_nfreqs || i == s_frq) return;
    s_frq = i;
    store("frq", (uint8_t)i);
}

int sstv_mode_tx(void) { load_all(); return s_txm; }

void sstv_mode_set_tx(int i)
{
    load_all();
    if (i < 0 || i > 2 || i == s_txm) return;
    s_txm = i;
    store("txm", (uint8_t)i);
}

uint32_t sstv_mode_dial_hz(void)
{
    const int i = sstv_mode_freq();
    return sstv_freqs[sstv_mode_freq_ok(i) ? i : FREQ_DEF];
}

uint32_t sstv_mode_band_dial_hz(uint32_t band_hz)
{
    // the one last picked wins where a band has two
    const uint32_t last = sstv_mode_dial_hz();
    if (last + 500000 > band_hz && last < band_hz + 500000) return last;
    for (int i = 0; i < sstv_nfreqs; i++)
        if (sstv_mode_freq_ok(i) && sstv_freqs[i] + 500000 > band_hz &&
            sstv_freqs[i] < band_hz + 500000)
            return sstv_freqs[i];
    return 0;
}
