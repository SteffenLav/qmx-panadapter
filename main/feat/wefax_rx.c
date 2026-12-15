// F10: see wefax_rx.h.
#include "wefax_rx.h"
#include "wefax_mode.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "storage/sd_archive.h"

#define DIR_PATH "/sdcard/qmx-panadapter/wefax"
#define STRIDE   ((WEFAX_W + 3) & ~3)
#define LPM      120

static const char *TAG = "wefax";

static EXT_RAM_BSS_ATTR wefax_t s_w;
static EXT_RAM_BSS_ATTR uint8_t s_pix[WEFAX_ROWS][WEFAX_W];
static EXT_RAM_BSS_ATTR uint8_t s_half[WEFAX_W];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_rows, s_shift;
static volatile bool s_new, s_receiving, s_save;
/* A start tone or phasing was heard for this page. Without one the rows are
 * noise: bench1 on 7880 kHz with no station saved a 616-row noise BMP every
 * 10 minutes overnight (16 files, 2026-12-15, 'receiving' false throughout,
 * no start tone in the log). A full page is only SAVED when this is set. */
static volatile bool s_seen;
static volatile uint32_t s_gen;
static volatile float s_level;
static volatile int s_auto;      // slant measured from phasing, ppm to add
static bool s_have_half;

static void on_line(const uint8_t line[WEFAX_W], void *u)
{
    (void)u;
    if (!s_have_half) {
        memcpy(s_half, line, WEFAX_W);
        s_have_half = true;
        return;
    }
    s_have_half = false;
    if (s_rows >= WEFAX_ROWS) {          // full with no stop tone: save, start again
        if (s_save) return;              // the screen has not saved it yet
        s_rows = 0;
        s_gen++;
    }
    uint8_t *row = s_pix[s_rows];
    for (int i = 0; i < WEFAX_W; i++) row[i] = (uint8_t)((s_half[i] + line[i]) / 2);
    s_rows++;
    if (s_rows == WEFAX_ROWS && s_seen) s_save = true;   // noise just wraps
}

// ⛔ on_event runs on the audio task (4 KB stack): it only queues.
static volatile uint8_t s_log_ev;          // bit per wefax_event_t
static volatile int s_log_row, s_log_ph, s_log_ppm;

void wefax_rx_service(void)
{
    const uint8_t ev = s_log_ev;
    if (!ev) return;
    s_log_ev = 0;
    if (ev & (1u << WEFAX_EV_SLANT))
        ESP_LOGI(TAG, "slant from %d phasing pulses: %+d ppm", s_log_ph, s_log_ppm);
    if (ev & ~(1u << WEFAX_EV_SLANT))
        ESP_LOGI(TAG, "%s at row %d",
                 ev & (1u << WEFAX_EV_STOP) ? "stop tone" : ev & (1u << WEFAX_EV_START) ? "start tone" : "phased",
                 s_log_row);
}

static void on_event(wefax_event_t ev, void *u)
{
    (void)u;
    if (ev == WEFAX_EV_START) {
        s_receiving = true;
        s_seen = true;
        s_new = true;
    } else if (ev == WEFAX_EV_STOP) {
        s_receiving = false;
        if (s_rows > 30) s_save = true;
        s_seen = false;
    }
    if (ev == WEFAX_EV_SLANT) {
        s_seen = true;
        s_auto = (int)lroundf(s_w.slant_ppm);
        s_log_ph = s_w.ph_n;
        s_log_ppm = s_auto;
    } else {
        s_log_row = s_rows;
    }
    s_log_ev |= (uint8_t)(1u << ev);
}

void wefax_rx_feed(const float *re, const float *im, int n, float fs_hz, float centre_hz)
{
    static float have_fs, have_c;
    if (fs_hz != have_fs || centre_hz != have_c) {
        have_fs = fs_hz;
        have_c = centre_hz;
        if (!wefax_init(&s_w, (int)fs_hz, centre_hz, LPM)) { have_fs = 0; return; }
        s_have_half = false;
    }
    if (s_new) { s_new = false; s_rows = 0; s_have_half = false; s_gen++; }
    s_w.step = (double)LPM / (60.0 * s_w.fs) * (1.0 + wefax_mode_slant() * 1e-6);
    int sh = 0;
    portENTER_CRITICAL(&s_mux);
    sh = s_shift;
    s_shift = 0;
    portEXIT_CRITICAL(&s_mux);
    if (sh) wefax_shift(&s_w, sh);

    wefax_feed(&s_w, re, im, n, on_line, on_event, NULL);

    float p = 0;
    for (int i = 0; i < n; i++) p += re[i] * re[i] + (im ? im[i] * im[i] : 0);
    // How much of the input is inside the decoder's filter: near 1 on a fax,
    // low on noise.
    float in = s_w.prev_re * s_w.prev_re + s_w.prev_im * s_w.prev_im;
    float q = p > 1e-12f ? in / (p / n) : 0;
    s_level = 0.9f * s_level + 0.1f * (q > 1 ? 1 : q);
}

void wefax_rx_new(void) { s_new = true; s_receiving = false; s_save = false; s_seen = false; }

// Move one row's content left by px, wrapping.
static void rotate_row(int y, int px)
{
    static EXT_RAM_BSS_ATTR uint8_t tmp[WEFAX_W];
    px %= WEFAX_W;
    if (px < 0) px += WEFAX_W;
    if (!px) return;
    memcpy(tmp, s_pix[y] + px, WEFAX_W - px);
    memcpy(tmp + WEFAX_W - px, s_pix[y], px);
    memcpy(s_pix[y], tmp, WEFAX_W);
}

void wefax_rx_shift(int px)
{
    px %= WEFAX_W;
    if (px < 0) px += WEFAX_W;
    if (!px) return;
    for (int y = 0; y < s_rows; y++) rotate_row(y, px);
    portENTER_CRITICAL(&s_mux);
    s_shift += px;
    portEXIT_CRITICAL(&s_mux);
    s_gen++;
}

void wefax_rx_slant(int d)
{
    int was = wefax_mode_slant();
    wefax_mode_set_slant(was + d);
    d = wefax_mode_slant() - was;
    /* The newest row stays; a row of age n lines moves by what the new clock
     * would have moved it. One row is two lines. */
    const int rows = s_rows;
    for (int y = 0; y < rows; y++) {
        /* The difference of the two rounded totals, not the rounded difference:
         * a 5 ppm step is under half a pixel for the newest 55 rows, and many
         * such steps must still move them. */
        const double k = 1e-6 * WEFAX_W * 2 * (rows - y);
        rotate_row(y, (int)(lround((was + d) * k) - lround(was * k)));
    }
    s_gen++;
}

int wefax_rx_take_auto_slant(void)
{
    int d = s_auto;
    s_auto = 0;
    return d;
}

int  wefax_rx_rows(void) { return s_rows; }
uint32_t wefax_rx_gen(void) { return s_gen; }
const uint8_t *wefax_rx_row(int y) { return y >= 0 && y < s_rows ? s_pix[y] : NULL; }
float wefax_rx_level(void) { return s_level; }
bool wefax_rx_receiving(void) { return s_receiving; }

bool wefax_rx_take_save(void)
{
    if (!s_save) return false;
    s_save = false;
    return true;
}

static void le32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// 8-bit grey BMP, rows top down (negative height).
bool wefax_rx_save(char *name, size_t len)
{
    int rows = s_rows;
    if (rows <= 0 || !sd_archive_is_mounted()) return false;
    mkdir("/sdcard/qmx-panadapter", 0775);
    mkdir(DIR_PATH, 0775);
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    char base[40], path[80];
    strftime(base, sizeof base, "WEFAX_%Y%m%d_%H%M%S.bmp", &tm);
    snprintf(path, sizeof path, "%s/%s", DIR_PATH, base);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    uint8_t h[54] = { 'B', 'M' };
    const uint32_t off = 54 + 1024, data = STRIDE * rows;
    le32(h + 2, off + data);
    le32(h + 10, off);
    le32(h + 14, 40);
    le32(h + 18, WEFAX_W);
    le32(h + 22, (uint32_t)-rows);
    h[26] = 1;
    h[28] = 8;
    le32(h + 34, data);
    bool ok = fwrite(h, 1, sizeof h, f) == sizeof h;
    for (int i = 0; ok && i < 256; i++) {
        uint8_t c[4] = { i, i, i, 0 };
        ok = fwrite(c, 1, 4, f) == 4;
    }
    const uint8_t pad[3] = { 0 };
    for (int y = 0; ok && y < rows; y++)
        ok = fwrite(s_pix[y], 1, WEFAX_W, f) == WEFAX_W &&
             fwrite(pad, 1, STRIDE - WEFAX_W, f) == STRIDE - WEFAX_W;
    ok = fclose(f) == 0 && ok;
    if (!ok) { remove(path); return false; }
    if (name) snprintf(name, len, "%s", base);
    ESP_LOGI(TAG, "saved %s, %d rows", path, rows);
    return true;
}

static int newest_first(const void *a, const void *b) { return strcmp((const char *)b, (const char *)a); }

int wefax_rx_list(char names[][40], int max)
{
    DIR *d = sd_archive_is_mounted() ? opendir(DIR_PATH) : NULL;
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strlen(e->d_name) >= 40 || !strstr(e->d_name, ".bmp")) continue;
        if (n < max) {
            strcpy(names[n++], e->d_name);
        } else {                                   // keep the newest max
            qsort(names, n, 40, newest_first);
            if (strcmp(e->d_name, names[n - 1]) > 0) strcpy(names[n - 1], e->d_name);
        }
    }
    closedir(d);
    qsort(names, n, 40, newest_first);
    return n;
}

bool wefax_rx_load(const char *name, uint8_t *pix, int *rows)
{
    char path[96];
    snprintf(path, sizeof path, "%s/%s", DIR_PATH, name);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t h[54];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h && h[0] == 'B' && h[28] == 8;
    int32_t w = h[18] | h[19] << 8 | h[20] << 16 | (uint32_t)h[21] << 24;
    int32_t r = -(int32_t)(h[22] | h[23] << 8 | h[24] << 16 | (uint32_t)h[25] << 24);
    ok = ok && w == WEFAX_W && r > 0 && r <= WEFAX_ROWS && !fseek(f, 54 + 1024, SEEK_SET);
    for (int y = 0; ok && y < r; y++)
        ok = fread(pix + y * WEFAX_W, 1, WEFAX_W, f) == WEFAX_W && !fseek(f, STRIDE - WEFAX_W, SEEK_CUR);
    fclose(f);
    if (ok) *rows = r;
    return ok;
}
