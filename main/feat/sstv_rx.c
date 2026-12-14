// F11: see sstv_rx.h.
#include "sstv_rx.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage/sd_archive.h"

#define DIR_PATH "/sdcard/qmx-panadapter/sstv"
#define ROW_B    (SSTV_W * 3)

static const char *TAG = "sstv";

static EXT_RAM_BSS_ATTR sstv_t s_s;
static EXT_RAM_BSS_ATTR uint16_t s_pix[SSTV_H][SSTV_W];
static volatile int s_rows;
static volatile bool s_new, s_save;
static volatile int s_want = -1;      // manual start asked for by the screen
static volatile bool s_log_manual;
static volatile uint32_t s_gen;
static volatile float s_level;
static const char *volatile s_name;
static volatile bool s_receiving;
// ⛔ The decoder runs on the audio task (4 KB stack): a log there crashed the
// Tab5 at the first header. It queues here; sstv_rx_service() logs.
static volatile bool s_log_head, s_log_done;
static volatile uint32_t s_log_stack;

static void on_line(int y, const uint8_t *rgb, void *u)
{
    (void)u;
    if (y < 0 || y >= SSTV_H) return;
    for (int x = 0; x < SSTV_W; x++, rgb += 3)
        s_pix[y][x] = (uint16_t)(((rgb[0] >> 3) << 11) | ((rgb[1] >> 2) << 5) | (rgb[2] >> 3));
    if (y >= s_rows) s_rows = y + 1;
}

static void on_event(int mode, void *u)
{
    (void)u;
    if (mode >= 0) {
        s_name = sstv_modes[mode].name;
        s_receiving = true;
        s_rows = 0;
        memset(s_pix, 0, sizeof s_pix);
        s_gen++;
        s_log_stack = (uint32_t)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t));
        s_log_manual = s_s.manual;
        s_log_head = true;
    } else {
        s_receiving = false;
        // A manual picture ends some 25 lines after the sender does, and a cut
        // one a few lines after the signal went: drop them.
        const int keep = s_s.keep & ~1;              // Robot 36 works in pairs
        if ((s_s.manual || s_s.cut) && keep < s_rows) {
            s_rows = keep;
            memset(s_pix[keep], 0, (size_t)(SSTV_H - keep) * sizeof s_pix[0]);
            s_gen++;                                 // the screen redraws
        }
        s_save = s_rows > 0;
        s_log_done = true;
    }
}

void sstv_rx_service(void)
{
    if (s_log_head) {
        s_log_head = false;
        const char *name = s_name;
        ESP_LOGI(TAG, "%s: %s, %+d Hz, audio stack left %u B",
                 s_log_manual ? "manual start" : "header", name ? name : "?",
                 (int)s_s.off_hz, (unsigned)s_log_stack);
    }
    if (s_log_done) {
        s_log_done = false;
        ESP_LOGI(TAG, "%s, %d lines", s_s.cut ? "signal lost, picture ended" : "picture complete", s_rows);
    }
}

void sstv_rx_feed(const float *re, const float *im, int n, float fs_hz, int nco_hz)
{
    static float have_fs;
    static EXT_RAM_BSS_ATTR float mirror[512];
    if (fs_hz != have_fs) {
        have_fs = fs_hz;
        if (!sstv_init(&s_s, (int)fs_hz, 0.0f)) { have_fs = 0; return; }
    }
    if (s_new) {
        s_new = false;
        sstv_abort(&s_s);
        s_receiving = false;
        s_name = NULL;
        s_rows = 0;
        memset(s_pix, 0, sizeof s_pix);
        s_gen++;
    }
    const int want = s_want;
    if (want >= 0) {
        s_want = -1;
        s_receiving = false;
        s_name = NULL;
        sstv_manual(&s_s, want);
    }

    float p = 0;
    for (int i = 0; i < n; i += 512) {
        int k = n - i < 512 ? n - i : 512;
        const float *q = im + i;
        if (nco_hz < 0) {                       // LSB: mirror the spectrum
            for (int j = 0; j < k; j++) mirror[j] = -im[i + j];
            q = mirror;
        }
        sstv_feed(&s_s, re + i, q, k, on_line, on_event, NULL);
    }
    for (int i = 0; i < n; i++) p += re[i] * re[i] + im[i] * im[i];

    // How much of the input is inside the decoder's filter: near 1 on a
    // picture, low on noise.
    float in = s_s.prev_re * s_s.prev_re + s_s.prev_im * s_s.prev_im;
    float q = p > 1e-12f ? in / (p / n) : 0;
    s_level = 0.9f * s_level + 0.1f * (q > 1 ? 1 : q);
}

void sstv_rx_new(void) { s_want = -1; s_new = true; s_save = false; }
void sstv_rx_manual(int mode) { s_want = mode; }

const char *sstv_rx_hunting(void)
{
    // Before the first audio the decoder is not set up: all zero, and 0 is a mode.
    const int h = s_want >= 0 ? s_want : s_s.fs > 0 ? s_s.hunt : -1;
    return h >= 0 && h < SSTV_NMODES && !s_receiving ? sstv_modes[h].name : NULL;
}
int  sstv_rx_rows(void) { return s_rows; }
uint32_t sstv_rx_gen(void) { return s_gen; }
const uint16_t *sstv_rx_row(int y) { return y >= 0 && y < s_rows ? s_pix[y] : NULL; }
float sstv_rx_level(void) { return s_level; }
const char *sstv_rx_mode(void) { return s_name; }
bool sstv_rx_receiving(void) { return s_receiving; }

bool sstv_rx_take_save(void)
{
    if (!s_save) return false;
    s_save = false;
    return true;
}

static void le32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// 24-bit BMP, rows top down (negative height).
bool sstv_rx_save(char *name, size_t len)
{
    int rows = s_rows;
    if (rows <= 0 || !sd_archive_is_mounted()) return false;
    mkdir("/sdcard/qmx-panadapter", 0775);
    mkdir(DIR_PATH, 0775);
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    char base[40], path[80];
    strftime(base, sizeof base, "SSTV_%Y%m%d_%H%M%S.bmp", &tm);
    snprintf(path, sizeof path, "%s/%s", DIR_PATH, base);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    uint8_t h[54] = { 'B', 'M' };
    le32(h + 2, 54 + ROW_B * rows);
    le32(h + 10, 54);
    le32(h + 14, 40);
    le32(h + 18, SSTV_W);
    le32(h + 22, (uint32_t)-rows);
    h[26] = 1;
    h[28] = 24;
    le32(h + 34, ROW_B * rows);
    bool ok = fwrite(h, 1, sizeof h, f) == sizeof h;
    static EXT_RAM_BSS_ATTR uint8_t row[ROW_B];
    for (int y = 0; ok && y < rows; y++) {
        for (int x = 0; x < SSTV_W; x++) {
            unsigned v = s_pix[y][x];
            row[3 * x] = (uint8_t)((v & 31) * 255 / 31);              // B, G, R
            row[3 * x + 1] = (uint8_t)(((v >> 5) & 63) * 255 / 63);
            row[3 * x + 2] = (uint8_t)((v >> 11) * 255 / 31);
        }
        ok = fwrite(row, 1, ROW_B, f) == ROW_B;
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) { remove(path); return false; }
    if (name) snprintf(name, len, "%s", base);
    ESP_LOGI(TAG, "saved %s, %d lines", path, rows);
    return true;
}

static int newest_first(const void *a, const void *b) { return strcmp((const char *)b, (const char *)a); }

static int list_dir(const char *dir, const char *prefix, char names[][40], int max)
{
    DIR *d = sd_archive_is_mounted() && max > 0 ? opendir(dir) : NULL;
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        char full[40];
        if (!strstr(e->d_name, ".bmp") ||
            snprintf(full, sizeof full, "%s%.32s", prefix, e->d_name) >= (int)sizeof full ||
            strlen(e->d_name) > 32) continue;
        if (n < max) {
            strcpy(names[n++], full);
        } else {                                   // keep the newest max
            qsort(names, n, 40, newest_first);
            if (strcmp(full, names[n - 1]) > 0) strcpy(names[n - 1], full);
        }
    }
    closedir(d);
    qsort(names, n, 40, newest_first);
    return n;
}

int sstv_rx_list(char names[][40], int max) { return list_dir(DIR_PATH, "", names, max); }

int sstv_rx_list_tx(char names[][40], int max)
{
    if (max < 1) return 0;
    strcpy(names[0], "card");
    int n = 1;
    n += list_dir(DIR_PATH "/tx", "tx/", names + n, max - n);
    n += list_dir(DIR_PATH, "", names + n, max - n);
    return n;
}

bool sstv_rx_name_ok(const char *name)
{
    if (!name) return false;
    if (!strcmp(name, "card")) return true;
    if (!strncmp(name, "tx/", 3)) name += 3;
    const size_t n = strlen(name);
    if (n < 5 || n > 32 || strcmp(name + n - 4, ".bmp")) return false;
    return strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == n - 4;
}

void sstv_rx_path(const char *name, char *path, size_t len)
{
    snprintf(path, len, "%s/%s", DIR_PATH, name);
}

bool sstv_rx_store_tx(const uint8_t *b, size_t len, char *name, size_t name_len)
{
    if (!sd_archive_is_mounted() || len < 54 || b[0] != 'B' || b[1] != 'M' || b[28] != 24) return false;
    const int32_t w = b[18] | b[19] << 8 | b[20] << 16 | (uint32_t)b[21] << 24;
    const int32_t r = -(int32_t)(b[22] | b[23] << 8 | b[24] << 16 | (uint32_t)b[25] << 24);
    if (w != SSTV_W || r < 1 || r > SSTV_H || len != 54 + (size_t)ROW_B * r) return false;
    mkdir("/sdcard/qmx-panadapter", 0775);
    mkdir(DIR_PATH, 0775);
    mkdir(DIR_PATH "/tx", 0775);
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    char base[40], path[96];
    strftime(base, sizeof base, "tx/TX_%Y%m%d_%H%M%S.bmp", &tm);
    sstv_rx_path(base, path, sizeof path);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(b, 1, len, f) == len;
    ok = fclose(f) == 0 && ok;
    if (!ok) { remove(path); return false; }
    snprintf(name, name_len, "%s", base);
    return true;
}

bool sstv_rx_load(const char *name, uint16_t *pix, int *rows)
{
    char path[96];
    sstv_rx_path(name, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t h[54], row[ROW_B];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h && h[0] == 'B' && h[28] == 24;
    int32_t w = h[18] | h[19] << 8 | h[20] << 16 | (uint32_t)h[21] << 24;
    int32_t r = -(int32_t)(h[22] | h[23] << 8 | h[24] << 16 | (uint32_t)h[25] << 24);
    ok = ok && w == SSTV_W && r > 0 && r <= SSTV_H;
    for (int y = 0; ok && y < r; y++) {
        ok = fread(row, 1, ROW_B, f) == ROW_B;
        for (int x = 0; ok && x < SSTV_W; x++)
            pix[y * SSTV_W + x] = (uint16_t)(((row[3 * x + 2] >> 3) << 11) |
                                  ((row[3 * x + 1] >> 2) << 5) | (row[3 * x] >> 3));
    }
    fclose(f);
    if (ok) *rows = r;
    return ok;
}
