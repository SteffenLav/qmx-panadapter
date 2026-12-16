/* F34: waterfall on the FT8 left pane, two cycles high (30 s on FT8, 15 s on
 * FT4), newest row at the top.
 *
 * The rows are kept as levels in a ring, so the TX tone picker and the web page
 * (GET /api/wf) show the same picture. The web spectrum stream is paused on the
 * FT8 page to protect the slot timing, so the page cannot make its own rows.
 *
 * No DSP of its own: it samples the spectrum fft_task already publishes about
 * five times a second in FT8 mode, holds the maximum, and emits a row. */
#include "ui/ft8_wf.h"

#include <string.h>
#include <sys/time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "dsp/dsp.h"
#include "ft8_tx.h"
#include "ft8_qso.h"
#include "ft8_test.h"      // ft8_op_mode_slot_ms
#include "ui/ft8_tone_modal.h"
#include "ui/ui_theme.h"

#define WF_W      288
#define WF_H      FT8_WF_ROWS
#define WF_CELLS  FT8_WF_COLS
#define WF_TAB    (WF_W - WF_CELLS)   // parity tab at the right edge
#define TICK_MS   150
#define HZ_LO     FT8_TX_TONE_MIN_HZ
#define HZ_HI     FT8_TX_TONE_MAX_HZ
#define BIN_HZ    (48000.0f / DSP_FFT_SIZE)

static const char *TAG = "ft8_wf";

static lv_obj_t *s_cv, *s_mine, *s_partner;
static uint16_t *s_px;          // PSRAM, the canvas buffer
static float    *s_spec;        // PSRAM, last spectrum
static float    *s_hold;        // PSRAM, max-hold per column for the row in progress
static uint32_t  s_stride_px;
static int64_t   s_row_start_ms;
static bool      s_have;
static uint8_t  *s_ring;        // PSRAM, FT8_WF_ROWS x (flags + FT8_WF_COLS levels)
static volatile uint32_t s_seq;      // rows ever emitted
static volatile uint32_t s_first;    // oldest row that belongs to this picture
#define ROW_BYTES (1 + WF_CELLS)
static int       s_last_parity = -1;

static int64_t now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

uint16_t ft8_wf_colour(uint8_t level)
{
    if (level == FT8_WF_LEVEL_TX) return lv_color_to_u16(lv_color_hex(FT8_TONE_COL_UNKNOWN));
    float t = level / 254.0f;
    static const uint8_t stop[5][3] = {
        { 8, 14, 40 }, { 20, 50, 130 }, { 0, 160, 170 }, { 240, 200, 40 }, { 255, 255, 255 }
    };
    if (t > 0.999f) t = 0.999f;
    float f = t * 4.0f;
    int i = (int)f;
    f -= i;
    uint8_t c[3];
    for (int k = 0; k < 3; k++) c[k] = (uint8_t)(stop[i][k] + f * (stop[i + 1][k] - stop[i][k]));
    return lv_color_to_u16(lv_color_make(c[0], c[1], c[2]));
}

static void clear_hold(void)
{
    for (int x = 0; x < WF_CELLS; x++) s_hold[x] = -500.0f;
    s_have = false;
}

static void accumulate(void)
{
    if (dsp_get_spectrum(s_spec) != ESP_OK) return;
    // Baseband: the QMX puts the dial at +12 kHz; the line-in jack is plain audio.
    const float base = dsp_source_is_real() ? 0.0f : 12000.0f;
    for (int x = 0; x < WF_CELLS; x++) {
        float hz = HZ_LO + (x + 0.5f) * (HZ_HI - HZ_LO) / WF_CELLS;
        float b  = (base + hz) / BIN_HZ;
        int i = (int)b;
        float v = s_spec[i] + (b - i) * (s_spec[i + 1] - s_spec[i]);
        if (v > s_hold[x]) s_hold[x] = v;
    }
    s_have = true;
}

/* Noise floor of the row: the 30th percentile, so stations do not raise it. */
static float row_floor(void)
{
    static float tmp[WF_CELLS];
    int n = 0;
    for (int x = 0; x < WF_CELLS; x += 3) {
        float v = s_hold[x];
        int j = n++;
        while (j > 0 && tmp[j - 1] > v) { tmp[j] = tmp[j - 1]; j--; }
        tmp[j] = v;
    }
    return tmp[n * 3 / 10];
}

static void emit_row(int parity)
{
    memmove(s_px + s_stride_px, s_px, (size_t)s_stride_px * (WF_H - 1) * sizeof(uint16_t));

    const bool tx = ft8_tx_get_status(NULL, 0, NULL) == FT8_TX_ACTIVE;
    const bool edge = parity != s_last_parity && s_last_parity >= 0;
    s_last_parity = parity;

    uint8_t *row = s_ring + (s_seq % FT8_WF_ROWS) * ROW_BYTES;
    row[0] = (uint8_t)((parity ? FT8_WF_ODD : 0) | (edge ? FT8_WF_EDGE : 0));
    const float floor_db = s_have ? row_floor() : 0.0f;
    for (int x = 0; x < WF_CELLS; x++) {
        uint8_t level = FT8_WF_LEVEL_TX;
        if (!tx && s_have) {
            float t = (s_hold[x] - floor_db - 3.0f) / 22.0f;
            level = (uint8_t)(t <= 0 ? 0 : t >= 1 ? 254 : t * 254.0f);
        }
        row[1 + x] = level;
    }
    s_seq++;

    const uint16_t line = lv_color_to_u16(lv_color_hex(0x8890a0));
    const uint16_t tab  = lv_color_to_u16(lv_color_hex(parity == 0 ? UI_COLOR_PRIMARY_BORDER : 0xE09040));
    for (int x = 0; x < WF_CELLS; x++)
        s_px[x] = (edge && (x & 7) < 3) ? line : ft8_wf_colour(row[1 + x]);
    for (int x = WF_CELLS; x < WF_W; x++) s_px[x] = tab;
    lv_obj_invalidate(s_cv);
}

uint32_t ft8_wf_seq(void) { return s_seq; }

uint32_t ft8_wf_oldest(void)
{
    const uint32_t seq = s_seq, first = s_first;
    const uint32_t ring = seq > FT8_WF_ROWS ? seq - FT8_WF_ROWS : 0;
    return first > ring ? first : ring;
}

bool ft8_wf_row(uint32_t seq, uint8_t *flags, uint8_t *levels)
{
    if (!s_ring || seq >= s_seq || seq < ft8_wf_oldest()) return false;
    const uint8_t *row = s_ring + (seq % FT8_WF_ROWS) * ROW_BYTES;
    *flags = row[0];
    memcpy(levels, row + 1, WF_CELLS);
    return true;
}

static void place_marker(lv_obj_t *m, int hz)
{
    if (hz < HZ_LO || hz > HZ_HI) { lv_obj_add_flag(m, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(m, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(m, (hz - HZ_LO) * WF_CELLS / (HZ_HI - HZ_LO) - 1);
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_cv || !lv_obj_is_visible(s_cv)) return;

    int slot_ms = ft8_op_mode_slot_ms();
    if (slot_ms <= 0) slot_ms = 15000;
    const int row_ms = 2 * slot_ms / WF_H;
    const int64_t now = now_ms();

    // Back on the page after a pause: the old picture is not the last 30 s.
    if (now - s_row_start_ms > 2000 + row_ms) {
        memset(s_px, 0, (size_t)s_stride_px * WF_H * sizeof(uint16_t));
        clear_hold();
        s_last_parity = -1;
        s_first = s_seq;
        s_row_start_ms = now;
        lv_obj_invalidate(s_cv);
    }

    accumulate();
    if (now - s_row_start_ms >= row_ms) {
        emit_row((int)((s_row_start_ms + row_ms / 2) / slot_ms) & 1);
        clear_hold();
        s_row_start_ms = now - (now % row_ms);
    }

    // Same expression as the TX tone button, so button and marker agree.
    int mine = ft8_qso_get_tx_tone_hz();
    if (mine <= 0) mine = ft8_tx_get_tone_hz();
    if (mine <= 0) mine = ft8_tx_get_tone_pref_hz();
    int partner = 0;
    if (!ft8_qso_get_priority_freq(&partner)) partner = 0;
    place_marker(s_mine, mine);
    place_marker(s_partner, partner);
}

static lv_obj_t *make_marker(uint32_t colour)
{
    lv_obj_t *m = lv_obj_create(s_cv);
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, 2, WF_H);
    lv_obj_set_style_bg_color(m, lv_color_hex(colour), 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_80, 0);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(m, LV_OBJ_FLAG_HIDDEN);
    return m;
}

void ft8_wf_create(lv_obj_t *parent, int x, int y)
{
    const uint32_t stride = lv_draw_buf_width_to_stride(WF_W, LV_COLOR_FORMAT_RGB565);
    s_stride_px = stride / sizeof(uint16_t);
    s_px   = heap_caps_aligned_calloc(64, 1, (size_t)stride * WF_H, MALLOC_CAP_SPIRAM);
    s_spec = heap_caps_malloc(DSP_FFT_SIZE * sizeof(float), MALLOC_CAP_SPIRAM);
    s_hold = heap_caps_malloc(WF_CELLS * sizeof(float), MALLOC_CAP_SPIRAM);
    s_ring = heap_caps_calloc(FT8_WF_ROWS, ROW_BYTES, MALLOC_CAP_SPIRAM);
    if (!s_px || !s_spec || !s_hold || !s_ring) {
        ESP_LOGE(TAG, "no PSRAM for the FT8 waterfall");
        return;
    }
    clear_hold();

    s_cv = lv_canvas_create(parent);
    lv_canvas_set_buffer(s_cv, s_px, WF_W, WF_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_cv, x, y);
    lv_obj_remove_flag(s_cv, LV_OBJ_FLAG_CLICKABLE);

    s_partner = make_marker(FT8_TONE_COL_PARTNER);
    s_mine    = make_marker(FT8_TONE_COL_PICK);
    lv_timer_create(tick_cb, TICK_MS, NULL);
}
