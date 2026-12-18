// F07: see psk31_tx.h. Sends PSK31, or Olivia when that variant is selected:
// both are audio through the radio's USB mode, so only the modulator differs.
// Every exit after the key-down sends TQ0.
//
// The QMX's DiGi mode turns audio into one carrier of constant level, and
// PSK31 needs the amplitude shaping. So the over is sent in USB mode, and the
// radio goes back to DiGi afterwards.
#include "psk31_tx.h"
#include "psk31_tx_core.h"
#include "psk31_mode.h"
#include "olivia.h"
#include "olivia_mode.h"
#include "rtty_tx.h"
#include "rtty_rx.h"
#include "tx_band_guard.h"
#include "wspr_rx.h"
#include "cat/cat.h"
#include "net/net_quiet.h"
#include "storage/settings.h"
#include "usb/uac_host.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "psk31_tx";

#define CHUNK_MS     10
#define PEAK         0.5f          // -6 dBFS, the level measured in test P2
#define IDLE_SYMS_31 (RTTY_TX_IDLE_S * 3125 / 100)   // 31.25 Bd
#define IDLE_SYMS_63 (RTTY_TX_IDLE_S * 6250 / 100)   // F37: 62.5 Bd (same idle seconds)
#define STOP_RETRIES 5
#define RATE_DEFAULT 48000

static EXT_RAM_BSS_ATTR psk31_txc_t s_core;     // guarded by s_lock
static EXT_RAM_BSS_ATTR olivia_tx_t s_oliv;     // guarded by s_lock
static bool s_is_oliv;                          // fixed for the whole over
static bool s_is_63;                            // F37: likewise
static olivia_mode_t s_om;
static StaticSemaphore_t s_lock_mem;
static SemaphoreHandle_t s_lock;
static uint8_t s_addr, s_iface;
static volatile bool s_have_tx, s_keyed, s_stop;
static uint32_t s_dial;
static int      s_centre;
static volatile int s_seconds;

void psk31_tx_iface(uint8_t addr, uint8_t iface)
{
    s_addr = addr;
    s_iface = iface;
    s_have_tx = true;
}

bool psk31_tx_audio(uint8_t *addr, uint8_t *iface)
{
    *addr = s_addr;
    *iface = s_iface;
    return s_have_tx;
}

static void lock(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutexStatic(&s_lock_mem);
    xSemaphoreTake(s_lock, portMAX_DELAY);
}
static void unlock(void) { xSemaphoreGive(s_lock); }

static const char *mode_name(void) { return s_is_oliv ? "Olivia TX" : "PSK31 TX"; }
// Half the RF width the band guard must allow round the centre.
static int half_width(void) { return (s_is_oliv ? s_om.bw / 2 : 0) + 40; }

// The modulator of this over. All under s_lock.
static void core_init(void)
{
    s_is_oliv = olivia_mode_active();
    if (s_is_oliv) {
        s_om = olivia_mode_get();
        olivia_tx_init(&s_oliv, RATE_DEFAULT, 1500.0f, s_om.tones, s_om.bw);
    } else {
        s_is_63 = psk31_mode_is_63();
        psk31_txc_init(&s_core, RATE_DEFAULT, 1500.0f);
        psk31_txc_set_fast(&s_core, s_is_63, RATE_DEFAULT, 1500.0f);
    }
}
static bool core_push(const char *text)
{
    return s_is_oliv ? olivia_tx_push(&s_oliv, text) : psk31_txc_push(&s_core, text);
}
static void core_end(void)
{
    if (s_is_oliv) olivia_tx_end(&s_oliv);
    else psk31_txc_end(&s_core);
}
static int core_queued(void)
{
    return s_is_oliv ? olivia_tx_queued(&s_oliv) : psk31_txc_queued(&s_core);
}
static int core_cancel(void)
{
    return s_is_oliv ? olivia_tx_cancel(&s_oliv) : psk31_txc_cancel(&s_core);
}
static void core_set_audio(int rate, float centre)
{
    if (s_is_oliv) olivia_tx_set_audio(&s_oliv, rate, centre);
    else psk31_txc_set_audio(&s_core, rate, centre);   /* keeps .fast */
}

bool psk31_tx_keyed(void) { return s_keyed; }

void psk31_tx_status(int *queued, int *centre_hz, int *seconds)
{
    lock();
    *queued = core_queued();
    unlock();
    *centre_hz = s_centre;
    *seconds = s_seconds;
}

void psk31_tx_stop(void)
{
    if (!s_keyed) return;
    s_stop = true;
    ESP_LOGI(TAG, "stop requested");
}

static void dev_cb(uac_host_device_handle_t h, const uac_host_device_event_t ev, void *arg)
{
    if (ev == UAC_HOST_DEVICE_EVENT_TRANSFER_ERROR) ESP_LOGW(TAG, "TX transfer error");
}

static void on_char(char ch, void *user) { rtty_tx_echo_put(ch); }

static int core_fill(float *out, int n)
{
    if (!s_is_oliv) return psk31_txc_fill(&s_core, out, n, s_is_63 ? IDLE_SYMS_63 : IDLE_SYMS_31, on_char, NULL);
    // Idle time in whole blocks: a block is 64 symbols of tones / bw seconds.
    const int blk_ms = 64 * 1000 * s_om.tones / s_om.bw;
    return olivia_tx_fill(&s_oliv, out, n, (RTTY_TX_IDLE_S * 1000 + blk_ms - 1) / blk_ms,
                          on_char, NULL);
}

// RX; must get through - ft8_tx's rule: retry, then let the poll task force it.
static void key_up(void)
{
    for (int i = 0; i < STOP_RETRIES; i++) {
        if (cat_send_raw_cmd("TQ0;") == ESP_OK) return;
        ESP_LOGW(TAG, "TQ0 failed, attempt %d/%d", i + 1, STOP_RETRIES);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_LOGE(TAG, "TQ0 NEVER GOT THROUGH - handing to CAT to force RX");
    cat_request_force_rx();
}

static bool set_mode(const char *request, const char *readback)
{
    cat_request_mode(request);
    for (int i = 0; i < 15 && strcmp(cat_get_mode_str(), readback) != 0; i++)
        vTaskDelay(pdMS_TO_TICKS(100));
    return strcmp(cat_get_mode_str(), readback) == 0;
}

static void over_task(void *arg)
{
    static EXT_RAM_BSS_ATTR float mono[RATE_DEFAULT / 1000 * CHUNK_MS];
    static EXT_RAM_BSS_ATTR uint8_t pcm[RATE_DEFAULT / 1000 * CHUNK_MS * 2 * 4];
    char err[96] = "";
    uac_host_device_handle_t dev = NULL;
    const bool was_digi = strcmp(cat_get_mode_str(), "DiGi") == 0;
    bool switched = false, keyed = false;
    const char *why = "queue empty";
    int errors = 0;
    size_t dma_before = heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);

    // ⛔ The mode switch goes before cat_poll_hold(): with the poll held the
    // write is parked and its readback never comes.
    if (strcmp(cat_get_mode_str(), "USB") != 0) {
        switched = true;
        if (!set_mode("USB", "USB")) {
            snprintf(err, sizeof err, "radio did not switch to USB");
            goto out;
        }
    }

    const uac_host_device_config_t cfg = {
        .addr = s_addr, .iface_num = s_iface,
        // Above CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL (16384) on purpose: the
        // ring then lands in PSRAM. At 16384 it was internal RAM, and SSTV
        // transmit ran the internal heap down to 11 KB (2026-12-16).
        .buffer_size = 17280, .buffer_threshold = 4096,
        .callback = dev_cb,
    };
    uac_host_dev_alt_param_t alt = {0};
    esp_err_t e = uac_host_device_open(&cfg, &dev);
    if (e == ESP_OK) e = uac_host_get_device_alt_param(dev, 1, &alt);
    if (e == ESP_OK) {
        const uac_host_stream_config_t st = { .channels = alt.channels,
            .bit_resolution = alt.bit_resolution, .sample_freq = alt.sample_freq[0] };
        e = uac_host_device_start(dev, &st);
    }
    if (e != ESP_OK) {
        snprintf(err, sizeof err, "USB audio out not opened (%s)", esp_err_to_name(e));
        goto out;
    }
    const int bytes = alt.bit_resolution / 8, ch = alt.channels;
    const int rate = (int)alt.sample_freq[0];
    const int frames = rate / 1000 * CHUNK_MS;
    const size_t len = (size_t)frames * ch * bytes;
    if (bytes < 2 || bytes > 4 || rate % 125 || rate > RATE_DEFAULT || len > sizeof pcm) {
        snprintf(err, sizeof err, "unexpected USB audio format");
        goto out;
    }
    // Text pushed while the radio switched is in s_core; init only the audio.
    lock();
    core_set_audio(rate, (float)s_centre);
    unlock();

    if (cat_poll_held_by_other(CAT_HOLD_TX_BURST)) {
        snprintf(err, sizeof err, "another transmission holds the radio");
        goto out;
    }
    // ⛔ BAND GUARD, right above key-down, on the dial actually in force.
    s_dial = cat_get_frequency();
    if (!s_dial || !tx_band_guard_allows(s_dial + (uint32_t)(s_centre - half_width()),
                                         s_dial + (uint32_t)(s_centre + half_width()),
                                         mode_name(), err, sizeof err)) {
        if (!s_dial) snprintf(err, sizeof err, "no dial reading from the radio");
        goto out;
    }
    if (s_stop) { why = "stopped"; goto out; }

    /* T233 TEST (hypothesis, not proven): no new network work while keyed - see
     * sstv_tx.c. */
    net_quiet_hold();
    cat_poll_hold(CAT_HOLD_TX_BURST);
    keyed = true;
    ESP_LOGI(TAG, "KEYING: %d Hz, dial %lu, %d Hz %d-bit %d ch",
             s_centre, (unsigned long)s_dial, rate, alt.bit_resolution, ch);
    if (cat_send_raw_cmd("TQ1;") != ESP_OK) {
        snprintf(err, sizeof err, "key-down command failed");
        goto out;
    }

    float pwr = -1, swr = -1;
    int dead = 0;
    bool rekeyed = false;
    for (long n = 0; ; n++) {
        if (s_stop) { why = "stopped"; break; }
        if (n * CHUNK_MS >= (long)RTTY_TX_MAX_S * 1000) { why = "180 s limit"; break; }
        lock();
        int got = core_fill(mono, frames);
        unlock();
        for (int i = 0; i < frames; i++) {
            int32_t v = i < got ? (int32_t)(mono[i] * PEAK * 2147483000.0f) : 0;
            for (int c = 0; c < ch; c++)
                memcpy(&pcm[(i * ch + c) * bytes], (const uint8_t *)&v + (4 - bytes), bytes);
        }
        if (uac_host_device_write(dev, pcm, len, pdMS_TO_TICKS(100)) != ESP_OK && ++errors >= 5) {
            why = "USB audio write failed";
            break;
        }
        s_seconds = (int)(n * CHUNK_MS / 1000);
        if (got < frames) break;

        // Power check inside the preamble, where a short audio gap costs
        // nothing. No RF twice = the radio is not taking USB audio.
        // Olivia: past the first start tone, away from its 0.25 s ramps.
        if (s_is_oliv ? (n == 60 || n == 160) : (n == 50 || n == 100)) {
            float p = -1, s = -1;
            if (cat_query_power_swr(&p, &s) == ESP_OK && p >= 0) {
                // A QMX+ (1_04_010) drops back to receive about 0.5 s into
                // every SECOND over of USB audio: power reads for a moment,
                // SWR reads empty. Measured 2026-12-14 with plain CAT and a
                // tone, so it is not ours to fix; keying again recovers it.
                if (s < 0 && !rekeyed && !s_stop) {
                    rekeyed = true;
                    ESP_LOGW(TAG, "radio fell back to receive - keying again");
                    cat_send_raw_cmd("TQ0;");
                    vTaskDelay(pdMS_TO_TICKS(300));
                    if (s_stop) { why = "stopped"; break; }
                    if (cat_send_raw_cmd("TQ1;") != ESP_OK) {
                        snprintf(err, sizeof err, "key-down command failed");
                        break;
                    }
                    n = -1;
                    continue;
                }
                pwr = p; swr = s; if (p < 0.05f) dead++;
            }
            if (dead >= 2) {
                snprintf(err, sizeof err, "no RF: set the radio's SSB Input to USB");
                why = "no RF";
                break;
            }
        }
    }
    // Let the audio already queued in USB reach the radio, unless stopped.
    if (!s_stop && !err[0]) vTaskDelay(pdMS_TO_TICKS(100));
    ESP_LOGI(TAG, "power %.1f W, SWR %.2f, write errors %d, DMA free %u -> %u",
             pwr, swr, errors, (unsigned)dma_before,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
out:
    if (keyed) {
        key_up();
        cat_poll_release(CAT_HOLD_TX_BURST);
        net_quiet_release();
    }
    if (dev) {
        uac_host_device_stop(dev);
        uac_host_device_close(dev);
    }
    if (switched && was_digi && !set_mode("DIGI", "DiGi"))
        ESP_LOGW(TAG, "radio left in %s", cat_get_mode_str());
    lock();
    int dropped = core_cancel();
    unlock();
    if (err[0]) {
        ESP_LOGW(TAG, "%s", err);
        rtty_tx_set_error(err);
    }
    ESP_LOGI(TAG, "over ended (%s): %d s, %d chars dropped",
             err[0] ? err : why, (int)s_seconds, dropped);
    s_keyed = false;
    vTaskDelete(NULL);
}

// The quick refusals, decided on the caller so it gets the reason at once.
static esp_err_t start_over(char *err, size_t err_len)
{
    char call[16]; settings_get_my_callsign(call, sizeof call);
    if (!call[0])                   { snprintf(err, err_len, "no callsign set"); return ESP_ERR_INVALID_STATE; }
    if (settings_get_sim_mode_en()) { snprintf(err, err_len, "simulation mode is on"); return ESP_ERR_INVALID_STATE; }
    if (!cat_is_ready())            { snprintf(err, err_len, "no radio connected"); return ESP_ERR_INVALID_STATE; }
    if (!s_have_tx)                 { snprintf(err, err_len, "no USB audio out on the radio"); return ESP_ERR_INVALID_STATE; }
    if (cat_poll_held_by_other(CAT_HOLD_TX_BURST)) {
        snprintf(err, err_len, "another transmission holds the radio"); return ESP_ERR_INVALID_STATE;
    }
    if (wspr_rx_running())          { snprintf(err, err_len, "WSPR is running"); return ESP_ERR_INVALID_STATE; }
    rtty_rx_status_t rs; rtty_rx_status(&rs);
    if (!rs.cfg.on)                 { snprintf(err, err_len, "the digital-text page is not open"); return ESP_ERR_INVALID_STATE; }
    // The AFC offset counts only while it sits on a signal.
    s_centre = rs.cfg.offset_hz + (rs.afc_held ? (int)lroundf(rs.afc_hz) : 0);
    uint32_t dial = cat_get_frequency();
    if (!dial)                      { snprintf(err, err_len, "no dial reading from the radio"); return ESP_ERR_INVALID_STATE; }
    if (!tx_band_guard_allows(dial + (uint32_t)(s_centre - half_width()),
                              dial + (uint32_t)(s_centre + half_width()),
                              mode_name(), err, err_len)) return ESP_ERR_INVALID_STATE;

    s_stop = false;
    s_seconds = 0;
    s_keyed = true;
    rtty_tx_echo_reset();
    if (xTaskCreatePinnedToCore(over_task, "psk31_tx", 4096, NULL, 7, NULL, 1) != pdPASS) {
        s_keyed = false;
        snprintf(err, err_len, "could not start the task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t psk31_tx_send(const char *text, bool end, char *err, size_t err_len)
{
    if (!text) text = "";
    lock();
    bool was_keyed = s_keyed;
    if (!was_keyed) core_init();
    bool ok = core_push(text);
    if (ok && end) core_end();
    unlock();
    if (!ok) { snprintf(err, err_len, "TX buffer full"); return ESP_ERR_NO_MEM; }
    if (was_keyed) return ESP_OK;
    esp_err_t e = start_over(err, err_len);
    if (e != ESP_OK) {
        lock();
        core_cancel();
        unlock();
    }
    return e;
}
