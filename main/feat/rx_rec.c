#include <errno.h>
#include "rx_rec.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage/sd_archive.h"
#include "audio/rx_audio.h"

static const char *TAG = "rx_rec";
#define REC_DIR      "/sdcard/qmx-panadapter/rec"
#define RING_N       (RX_REC_RATE_HZ * 10)     // 10 s: longer than the measured 4.1 s card holds
#define CHUNK_N      4096                       // samples per fwrite (8 KB, whole sectors)
#define MAX_BYTES    (1900u * 1024u * 1024u)    // FAT32 file limit with margin

static int16_t *s_ring;
static volatile uint32_t s_w, s_r;              // one writer each
static volatile bool s_on, s_stop;
static volatile uint32_t s_dropped, s_max_fill, s_max_wr_ms, s_bytes;
static char s_name[48];
static TaskHandle_t s_task;

#include "rx_rec_wav.inc"

void rx_rec_put(const int16_t *mono, int n)
{
    if (!s_on || !s_ring) return;
    uint32_t w = s_w;
    for (int i = 0; i < n; i++) {
        uint32_t nw = (w + 1) % RING_N;
        if (nw == s_r) { s_dropped++; continue; }
        s_ring[w] = mono[i];
        w = nw;
    }
    s_w = w;
    uint32_t r = s_r, fill = (w >= r) ? (w - r) : (RING_N - r + w);
    if (fill > s_max_fill) s_max_fill = fill;
}

static void rec_task(void *arg)
{
    (void)arg;
    FILE *f = NULL;
    char path[96];
    mkdir("/sdcard/qmx-panadapter", 0775);
    mkdir(REC_DIR, 0775);
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(s_name, sizeof s_name, "REC_%Y%m%d_%H%M%S.wav", &tm);
    snprintf(path, sizeof path, "%s/%s", REC_DIR, s_name);
    f = fopen(path, "wb");
    uint8_t h[44];
    rx_rec_wav_header(h, RX_REC_RATE_HZ, 0);
    if (!f || fwrite(h, 1, 44, f) != 44) {
        ESP_LOGE(TAG, "cannot create %s", path);
        if (f) fclose(f);
        s_on = false; s_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "recording to %s", path);
    int16_t *chunk = heap_caps_malloc(CHUNK_N * sizeof(int16_t), MALLOC_CAP_SPIRAM);   // not internal .bss
    if (!chunk) { fclose(f); s_on = false; s_task = NULL; vTaskDelete(NULL); return; }
    bool ok = true;
    while (ok) {
        uint32_t w = s_w, r = s_r;
        uint32_t avail = (w >= r) ? (w - r) : (RING_N - r + w);
        bool last = s_stop;
        if (avail < CHUNK_N && !last) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
        if (avail == 0) break;
        uint32_t n = avail < CHUNK_N ? avail : CHUNK_N;
        for (uint32_t i = 0; i < n; i++) chunk[i] = s_ring[(r + i) % RING_N];
        int64_t t0 = esp_timer_get_time();
        size_t wr = fwrite(chunk, 2, n, f);
        uint32_t ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
        if (ms > s_max_wr_ms) s_max_wr_ms = ms;
        s_r = (r + (uint32_t)wr) % RING_N;
        s_bytes += (uint32_t)wr * 2;
        if (wr != n) { int e = errno; ESP_LOGE(TAG, "short write: %u of %u samples, errno %d (%s)", (unsigned)wr, (unsigned)n, e, strerror(e)); ok = false; }
        if (s_bytes >= MAX_BYTES) { ESP_LOGW(TAG, "file size limit"); ok = false; }
        if (ok && !last && (s_bytes % (RX_REC_RATE_HZ * 2 * 30)) < CHUNK_N * 2) fflush(f);   // about every 30 s
    }
    s_on = false;                       // stop the producer before the header is fixed
    rx_rec_wav_header(h, RX_REC_RATE_HZ, s_bytes);
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, 44, f);
    fclose(f);
    heap_caps_free(chunk);
    ESP_LOGI(TAG, "stopped: %lu bytes, %lu dropped, slowest write %lu ms, ring peak %lu",
             (unsigned long)s_bytes, (unsigned long)s_dropped, (unsigned long)s_max_wr_ms, (unsigned long)s_max_fill);
    s_task = NULL;
    vTaskDelete(NULL);
}

bool rx_rec_start(void)
{
    if (s_task || s_on) return false;
    if (!sd_archive_is_mounted()) return false;
    if (!s_ring) s_ring = heap_caps_malloc(RING_N * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_ring) return false;
    s_w = s_r = 0; s_dropped = s_max_fill = s_max_wr_ms = s_bytes = 0;
    s_stop = false;
    s_name[0] = 0;
    s_on = true;
    // Priority 2: below the audio and DSP tasks. Core 0 carries the network, core 1 the DSP.
    if (xTaskCreatePinnedToCore(rec_task, "rx_rec", 4096, NULL, 2, &s_task, 0) != pdPASS) {
        s_on = false; s_task = NULL;
        return false;
    }
    rx_audio_wake();
    return true;
}

void rx_rec_stop(void) { if (s_task) { s_on = false; s_stop = true; } }
bool rx_rec_is_on(void) { return s_on; }

void rx_rec_status(rx_rec_status_t *st)
{
    memset(st, 0, sizeof *st);
    st->on = s_on;
    st->bytes = s_bytes;
    st->seconds = s_bytes / (RX_REC_RATE_HZ * 2);
    st->dropped = s_dropped;
    st->max_write_ms = s_max_wr_ms;
    st->max_fill = s_max_fill;
    snprintf(st->name, sizeof st->name, "%s", s_name);
}
