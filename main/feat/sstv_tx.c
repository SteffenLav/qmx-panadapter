// F11: see sstv_tx.h. The over runs as psk31_tx.c does; every exit after the
// key-down sends TQ0.
#include "voice_tx.h"
#include "sstv_tx.h"
#include "sstv_enc.h"
#include "sstv_rx.h"
#include "psk31_tx.h"
#include "rtty_tx.h"
#include "rtty_rx.h"
#include "tx_band_guard.h"
#include "wspr_rx.h"
#include "cat/cat.h"
#include "net/net_quiet.h"
#include "storage/settings.h"
#include "usb/uac_host.h"

#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "sstv_tx";

#define CHUNK_MS     10
#define PEAK         0.5f           // -6 dBFS, the level used for PSK31
#define RATE_MAX     48000
#define STOP_RETRIES 5
#define RF_LO        1100           // audio range the band guard must allow
#define RF_HI        2400
#define MIN_DIAL     10000000       // below this SSTV is LSB

static EXT_RAM_BSS_ATTR uint8_t s_card[SSTV_W * SSTV_H * 3];
static EXT_RAM_BSS_ATTR sstv_enc_t s_enc;
static volatile bool s_keyed, s_stop;
static volatile int s_seconds;
static int s_mode;
static char s_err[96];

bool sstv_tx_keyed(void) { return s_keyed; }
int  sstv_tx_seconds(void) { return s_seconds; }
const char *sstv_tx_error(void) { return s_err; }

void sstv_tx_stop(void)
{
    if (!s_keyed) return;
    s_stop = true;
    ESP_LOGI(TAG, "stop requested");
}

static void dev_cb(uac_host_device_handle_t h, const uac_host_device_event_t ev, void *arg)
{
    if (ev == UAC_HOST_DEVICE_EVENT_TRANSFER_ERROR) ESP_LOGW(TAG, "TX transfer error");
}

// RX; must get through: retry, then let the poll task force it.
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
    static EXT_RAM_BSS_ATTR float mono[RATE_MAX / 1000 * CHUNK_MS];
    static EXT_RAM_BSS_ATTR uint8_t pcm[RATE_MAX / 1000 * CHUNK_MS * 2 * 4];
    char err[96] = "";
    uac_host_device_handle_t dev = NULL;
    const bool was_digi = strcmp(cat_get_mode_str(), "DiGi") == 0;
    bool switched = false, keyed = false;
    const char *why = "picture sent";
    int errors = 0;

    // The mode switch goes before cat_poll_hold(): a held poll parks the write.
    if (strcmp(cat_get_mode_str(), "USB") != 0) {
        switched = true;
        if (!set_mode("USB", "USB")) {
            snprintf(err, sizeof err, "radio did not switch to USB");
            goto out;
        }
    }

    uint8_t addr = 0, iface = 0;
    psk31_tx_audio(&addr, &iface);
    const uac_host_device_config_t cfg = {
        .addr = addr, .iface_num = iface,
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
    if (bytes < 2 || bytes > 4 || rate % 1000 || rate > RATE_MAX || len > sizeof pcm) {
        snprintf(err, sizeof err, "unexpected USB audio format");
        goto out;
    }
    sstv_enc_set_rate(&s_enc, (float)rate);

    if (cat_poll_held_by_other(CAT_HOLD_TX_BURST)) {
        snprintf(err, sizeof err, "another transmission holds the radio");
        goto out;
    }
    // ⛔ BAND GUARD, right above key-down, on the dial actually in force.
    const uint32_t dial = cat_get_frequency();
    if (dial < MIN_DIAL || !tx_band_guard_allows(dial + RF_LO, dial + RF_HI,
                                                 "SSTV TX", err, sizeof err)) {
        if (dial < MIN_DIAL) snprintf(err, sizeof err, "SSTV transmit is 14 MHz and up");
        goto out;
    }
    if (s_stop) { why = "stopped"; goto out; }

    /* T233 TEST (hypothesis, not proven): no new network work while keyed. A spot
     * fetch opens a TLS session; the low-water of an SSTV over fell to 13.2 KB
     * (under the 16 KB line) where one ran. net_quiet only stops NEW fetches. */
    net_quiet_hold();
    cat_poll_hold(CAT_HOLD_TX_BURST);
    keyed = true;
    ESP_LOGI(TAG, "KEYING: %s, dial %lu, %d Hz %d-bit %d ch",
             sstv_modes[s_mode].name, (unsigned long)dial, rate, alt.bit_resolution, ch);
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
        int got = sstv_enc_fill(&s_enc, mono, frames);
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

        // Power check inside the lead tone, before the header: a gap here
        // costs nothing, in a picture line it would shift the picture.
        if (n == 50 || n == 100) {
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
                    // From the start again, so the header goes out whole.
                    sstv_enc_init(&s_enc, s_mode, s_card, RATE_MAX);
                    sstv_enc_set_rate(&s_enc, (float)rate);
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
    ESP_LOGI(TAG, "power %.1f W, SWR %.2f, write errors %d", pwr, swr, errors);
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
    snprintf(s_err, sizeof s_err, "%s", err);
    ESP_LOGI(TAG, "over ended (%s): %d s", err[0] ? err : why, (int)s_seconds);
    s_keyed = false;
    vTaskDelete(NULL);
}

bool sstv_tx_compose(const char *name, int mode, uint8_t *rgb)
{
    if (mode < 0 || mode >= SSTV_NMODES || !sstv_rx_name_ok(name)) return false;
    char call[16]; settings_get_my_callsign(call, sizeof call);
    char grid[12]; settings_get_my_grid(grid, sizeof grid);
    const int lines = sstv_modes[mode].lines;
    if (!strcmp(name, "card")) { sstv_card_draw(rgb, lines, call, grid); return true; }
    uint16_t *pix = heap_caps_calloc(SSTV_W * SSTV_H, 2, MALLOC_CAP_SPIRAM);
    int rows = 0;
    const bool ok = pix && sstv_rx_load(name, pix, &rows);
    // A Robot 36 picture is 240 lines high, the others 256: fit to the mode.
    const int high = rows > 240 ? 256 : 240;
    for (int y = 0; ok && y < lines; y++) {
        const uint16_t *s = pix + (size_t)(y * high / lines) * SSTV_W;
        for (int x = 0; x < SSTV_W; x++, rgb += 3) {
            rgb[0] = (uint8_t)((s[x] >> 11) * 255 / 31);
            rgb[1] = (uint8_t)(((s[x] >> 5) & 63) * 255 / 63);
            rgb[2] = (uint8_t)((s[x] & 31) * 255 / 31);
        }
    }
    if (ok) sstv_card_stamp(rgb - (size_t)lines * SSTV_W * 3, lines, call);   // our call on it
    free(pix);
    return ok;
}

esp_err_t sstv_tx_send(const char *name, int mode, char *err, size_t err_len)
{
    if (mode < 0 || mode >= SSTV_NMODES) return ESP_ERR_INVALID_ARG;
    if (s_keyed)                    { snprintf(err, err_len, "already sending"); return ESP_ERR_INVALID_STATE; }
    char call[16]; settings_get_my_callsign(call, sizeof call);
    if (!call[0])                   { snprintf(err, err_len, "no callsign set"); return ESP_ERR_INVALID_STATE; }
    if (settings_get_sim_mode_en()) { snprintf(err, err_len, "simulation mode is on"); return ESP_ERR_INVALID_STATE; }
    if (!cat_is_ready())            { snprintf(err, err_len, "no radio connected"); return ESP_ERR_INVALID_STATE; }
    uint8_t addr, iface;
    if (!psk31_tx_audio(&addr, &iface)) { snprintf(err, err_len, "no USB audio out on the radio"); return ESP_ERR_INVALID_STATE; }
    if (rtty_tx_keyed() || voice_tx_sending() >= 0 || cat_poll_held_by_other(CAT_HOLD_TX_BURST)) {
        snprintf(err, err_len, "another transmission holds the radio"); return ESP_ERR_INVALID_STATE;
    }
    if (wspr_rx_running())          { snprintf(err, err_len, "WSPR is running"); return ESP_ERR_INVALID_STATE; }
    rtty_rx_status_t rs; rtty_rx_status(&rs);
    if (!rs.cfg.on)                 { snprintf(err, err_len, "the SSTV page is not open"); return ESP_ERR_INVALID_STATE; }
    uint32_t dial = cat_get_frequency();
    if (dial < MIN_DIAL)            { snprintf(err, err_len, "SSTV transmit is 14 MHz and up"); return ESP_ERR_INVALID_STATE; }
    if (!tx_band_guard_allows(dial + RF_LO, dial + RF_HI, "SSTV TX", err, err_len))
        return ESP_ERR_INVALID_STATE;

    s_mode = mode;
    if (!sstv_tx_compose(name, mode, s_card)) {
        snprintf(err, err_len, "could not read the picture");
        return ESP_ERR_NOT_FOUND;
    }
    sstv_enc_init(&s_enc, mode, s_card, RATE_MAX);
    s_stop = false;
    s_seconds = 0;
    s_err[0] = 0;
    s_keyed = true;
    if (xTaskCreatePinnedToCore(over_task, "sstv_tx", 4096, NULL, 7, NULL, 1) != pdPASS) {
        s_keyed = false;
        snprintf(err, err_len, "could not start the task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
