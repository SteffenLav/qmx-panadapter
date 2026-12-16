/* F17b: SSB voice messages. See voice_tx.h. The over follows sstv_tx.c: audio
 * into the radio's USB sound card, TQ1 to key, TQ0 to stop. */
#include "voice_tx.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audio/rx_audio.h"
#include "cat/cat.h"
#include "psk31_tx.h"
#include "rtty_tx.h"
#include "sstv_tx.h"
#include "storage/settings.h"
#include "tx_band_guard.h"
#include "usb/uac_host.h"
#include "wspr_rx.h"

static const char *TAG = "voice_tx";

#define CHUNK_MS     10
#define PEAK         0.5f          // -6 dBFS, the level used for PSK31 and SSTV
#define RATE_MAX     48000
#define STOP_RETRIES 5
#define AF_LO        200           // audio range the band guard must allow
#define AF_HI        3000

typedef struct { int16_t *s; int n, rate, peak; } clip_t;   // mono, PSRAM

/* The radio passes USB audio to the transmitter without a voice filter. Measured
 * 2026-12-16 off air: the unfiltered clip, with the images of the linear
 * resampling, put -21 dB at 3-6 kHz and -17 dB at 6-11 kHz. So the band limit
 * is made here: 8th order Butterworth, four biquads at the USB audio rate. */
#define LP_HZ 2800.0f
typedef struct { float b0, a1, a2, z1, z2; } biquad_t;

static void lowpass_init(biquad_t f[4], int rate)
{
    static const float q[4] = { 0.5098f, 0.6013f, 0.9000f, 2.5629f };
    const float w = 2.0f * 3.14159265f * LP_HZ / (float)rate, c = cosf(w);
    for (int i = 0; i < 4; i++) {
        const float alpha = sinf(w) / (2.0f * q[i]), a0 = 1.0f + alpha;
        f[i] = (biquad_t){ .b0 = (1.0f - c) / 2.0f / a0, .a1 = -2.0f * c / a0,
                           .a2 = (1.0f - alpha) / a0 };
    }
}

static float lowpass(biquad_t f[4], float x)
{
    for (int i = 0; i < 4; i++) {          // b1 = 2*b0, b2 = b0
        const float y = f[i].b0 * x + f[i].z1;
        f[i].z1 = 2.0f * f[i].b0 * x - f[i].a1 * y + f[i].z2;
        f[i].z2 = f[i].b0 * x - f[i].a2 * y;
        x = y;
    }
    return x;
}

static volatile int  s_slot = -1;
static volatile bool s_stop, s_listening;
static clip_t        s_clip;
static char          s_err[96];

const char *voice_tx_name(int slot)
{
    static const char *const n[VOICE_SLOTS] = { "CQ", "Report", "QRZ", "73" };
    return (slot >= 0 && slot < VOICE_SLOTS) ? n[slot] : "?";
}

void voice_tx_path(int slot, char *out, size_t len)
{
    snprintf(out, len, VOICE_DIR "/%d.wav", slot + 1);
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* Finds the fmt and data chunks. Reads from the open file, leaves it at data. */
static bool wav_info(FILE *f, int *rate, int *ch, uint32_t *bytes)
{
    uint8_t h[12], c[8], fmt[16];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return false;
    bool have_fmt = false;
    while (fread(c, 1, 8, f) == 8) {
        uint32_t n = le32(c + 4);
        if (!memcmp(c, "data", 4)) { *bytes = n; return have_fmt; }
        if (!memcmp(c, "fmt ", 4) && n >= 16) {
            if (fread(fmt, 1, 16, f) != 16) return false;
            *ch   = le16(fmt + 2);
            *rate = (int)le32(fmt + 4);
            have_fmt = le16(fmt) == 1 && le16(fmt + 14) == 16 && (*ch == 1 || *ch == 2) &&
                       *rate >= 8000 && *rate <= RATE_MAX;
            n -= 16;
        }
        if (fseek(f, n + (n & 1), SEEK_CUR)) return false;
    }
    return false;
}

int voice_tx_seconds(int slot)
{
    char path[64];
    voice_tx_path(slot, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int rate = 0, ch = 0, secs = 0;
    uint32_t bytes = 0;
    if (wav_info(f, &rate, &ch, &bytes) && bytes)
        secs = (int)((bytes + (uint32_t)rate * ch * 2 - 1) / ((uint32_t)rate * ch * 2));
    fclose(f);
    return secs;
}

/* The whole message goes to PSRAM before anything is keyed, so a slow card
 * cannot make a gap on the air. */
static bool load(int slot, clip_t *out)
{
    char path[64];
    voice_tx_path(slot, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    int rate = 0, ch = 0;
    uint32_t bytes = 0;
    bool ok = wav_info(f, &rate, &ch, &bytes);
    int frames = ok ? (int)(bytes / (ch * 2)) : 0;
    if (frames > rate * VOICE_MAX_S) frames = rate * VOICE_MAX_S;
    int16_t *s = frames > 0 ? heap_caps_malloc((size_t)frames * ch * 2, MALLOC_CAP_SPIRAM) : NULL;
    ok = s && fread(s, ch * 2, frames, f) == (size_t)frames;
    fclose(f);
    if (!ok) { heap_caps_free(s); return false; }
    int peak = 1;
    for (int i = 0; i < frames; i++) {
        if (ch == 2) s[i] = (int16_t)((s[2 * i] + s[2 * i + 1]) / 2);
        int a = s[i] < 0 ? -s[i] : s[i];
        if (a > peak) peak = a;
    }
    *out = (clip_t){ .s = s, .n = frames, .rate = rate, .peak = peak };
    return true;
}

bool voice_tx_store(int slot, const uint8_t *wav, size_t len)
{
    if (slot < 0 || slot >= VOICE_SLOTS || len < 44 || len > VOICE_MAX_BYTES) return false;
    if (slot == s_slot || memcmp(wav, "RIFF", 4)) return false;
    char path[64], tmp[72];
    voice_tx_path(slot, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    mkdir("/sdcard/qmx-panadapter", 0777);
    mkdir(VOICE_DIR, 0777);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(wav, 1, len, f) == len;
    ok = fclose(f) == 0 && ok;
    /* Check it before it replaces a good message. */
    if (ok) {
        FILE *r = fopen(tmp, "rb");
        int rate, ch;
        uint32_t bytes = 0;
        ok = r && wav_info(r, &rate, &ch, &bytes) && bytes > 0;
        if (r) fclose(r);
    }
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    if (!ok) remove(tmp);
    return ok;
}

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

/* USB or LSB only: the message is speech, and no other mode may carry it. */
static bool sideband(uint32_t *lo, uint32_t *hi, char *err, size_t err_len)
{
    const char *m = cat_get_mode_str();
    uint32_t dial = cat_get_frequency();
    if (!strcmp(m, "USB"))      { *lo = dial + AF_LO; *hi = dial + AF_HI; return true; }
    if (!strcmp(m, "LSB"))      { *lo = dial - AF_HI; *hi = dial - AF_LO; return true; }
    snprintf(err, err_len, "set the radio to USB or LSB first");
    return false;
}

static void dev_cb(uac_host_device_handle_t h, const uac_host_device_event_t ev, void *arg)
{
    if (ev == UAC_HOST_DEVICE_EVENT_TRANSFER_ERROR) ESP_LOGW(TAG, "TX transfer error");
}

static void over_task(void *arg)
{
    static EXT_RAM_BSS_ATTR uint8_t pcm[RATE_MAX / 1000 * CHUNK_MS * 2 * 4];
    char err[96] = "";
    uac_host_device_handle_t dev = NULL;
    bool keyed = false;
    int errors = 0;

    uint8_t addr = 0, iface = 0;
    psk31_tx_audio(&addr, &iface);
    const uac_host_device_config_t cfg = {
        .addr = addr, .iface_num = iface,
        .buffer_size = 17280, .buffer_threshold = 4096,   // > 16384 keeps the ring in PSRAM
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
    const float scale = PEAK * 2147483000.0f / (float)s_clip.peak;
    const float step  = (float)s_clip.rate / (float)rate;
    const long  total = (long)((float)s_clip.n / step);

    if (cat_poll_held_by_other(CAT_HOLD_TX_BURST)) {
        snprintf(err, sizeof err, "another transmission holds the radio");
        goto out;
    }
    uint32_t lo, hi;
    if (!sideband(&lo, &hi, err, sizeof err) ||
        !tx_band_guard_allows(lo, hi, "Voice TX", err, sizeof err)) goto out;
    if (s_stop) goto out;
    cat_poll_hold(CAT_HOLD_TX_BURST);
    keyed = true;
    ESP_LOGI(TAG, "KEYING: %s, dial %lu, %ld ms", voice_tx_name(s_slot),
             (unsigned long)cat_get_frequency(), total * 1000 / rate);
    if (cat_send_raw_cmd("TQ1;") != ESP_OK) {
        snprintf(err, sizeof err, "key-down command failed");
        goto out;
    }
    float pwr = -1, swr = -1;
    bool rekeyed = false;
    long pos = 0;
    biquad_t lp[4];
    lowpass_init(lp, rate);
    for (long n = 0; pos < total && !s_stop; n++) {
        for (int i = 0; i < frames; i++, pos++) {
            float v = 0;
            if (pos < total) {
                float x = pos * step;
                int k = (int)x;
                if (k + 1 < s_clip.n) v = s_clip.s[k] + (x - k) * (s_clip.s[k + 1] - s_clip.s[k]);
            }
            v = lowpass(lp, v) * scale;
            /* The filter can overshoot; PEAK leaves 6 dB, so this never acts
             * on speech. It keeps the cast defined. */
            int32_t q = (int32_t)fmaxf(-2147483000.0f, fminf(2147483000.0f, v));
            for (int c = 0; c < ch; c++)
                memcpy(&pcm[(i * ch + c) * bytes], (const uint8_t *)&q + (4 - bytes), bytes);
        }
        if (uac_host_device_write(dev, pcm, len, pdMS_TO_TICKS(100)) != ESP_OK && ++errors >= 5) {
            snprintf(err, sizeof err, "USB audio write failed");
            break;
        }
        if (n == 50) {
            float p = -1, s = -1;
            if (cat_query_power_swr(&p, &s) == ESP_OK && p >= 0) {
                if (s < 0 && !rekeyed && !s_stop) {
                    rekeyed = true;     // QMX+ fell back to receive: start again
                    cat_send_raw_cmd("TQ0;");
                    vTaskDelay(pdMS_TO_TICKS(300));
                    if (s_stop) break;
                    if (cat_send_raw_cmd("TQ1;") != ESP_OK) {
                        snprintf(err, sizeof err, "key-down command failed");
                        break;
                    }
                    pos = 0;
                    n = -1;
                    lowpass_init(lp, rate);
                    continue;
                }
                pwr = p; swr = s;
                /* Speech has pauses, so one reading proves nothing: only a
                 * negative SWR (radio in receive) is taken as a fault. */
                if (s < 0) {
                    snprintf(err, sizeof err, "no RF: set the radio's SSB Input to USB");
                    break;
                }
            }
        }
    }
    if (!s_stop && !err[0]) vTaskDelay(pdMS_TO_TICKS(100));
    ESP_LOGI(TAG, "power %.1f W, SWR %.2f, write errors %d", pwr, swr, errors);
out:
    if (keyed) {
        key_up();
        cat_poll_release(CAT_HOLD_TX_BURST);
    }
    if (dev) {
        uac_host_device_stop(dev);
        uac_host_device_close(dev);
    }
    heap_caps_free(s_clip.s);
    s_clip.s = NULL;
    snprintf(s_err, sizeof s_err, "%s", err);
    ESP_LOGI(TAG, "over ended (%s)", err[0] ? err : s_stop ? "stopped" : "message sent");
    s_slot = -1;
    vTaskDelete(NULL);
}

esp_err_t voice_tx_send(int slot, char *err, size_t err_len)
{
    if (slot < 0 || slot >= VOICE_SLOTS) return ESP_ERR_INVALID_ARG;
    if (s_slot >= 0)                  { snprintf(err, err_len, "already sending"); return ESP_ERR_INVALID_STATE; }
    char call[16]; settings_get_my_callsign(call, sizeof call);
    if (!call[0])                     { snprintf(err, err_len, "no callsign set"); return ESP_ERR_INVALID_STATE; }
    if (settings_get_sim_mode_en())   { snprintf(err, err_len, "simulation mode is on"); return ESP_ERR_INVALID_STATE; }
    if (!cat_is_ready())              { snprintf(err, err_len, "no radio connected"); return ESP_ERR_INVALID_STATE; }
    uint8_t addr, iface;
    if (!psk31_tx_audio(&addr, &iface)) { snprintf(err, err_len, "no USB audio out on the radio"); return ESP_ERR_INVALID_STATE; }
    if (rtty_tx_keyed() || sstv_tx_keyed() || cat_poll_held_by_other(CAT_HOLD_TX_BURST)) {
        snprintf(err, err_len, "another transmission holds the radio"); return ESP_ERR_INVALID_STATE;
    }
    if (wspr_rx_running())            { snprintf(err, err_len, "WSPR is running"); return ESP_ERR_INVALID_STATE; }
    uint32_t lo, hi;
    if (!sideband(&lo, &hi, err, err_len)) return ESP_ERR_INVALID_STATE;
    if (!tx_band_guard_allows(lo, hi, "Voice TX", err, err_len)) return ESP_ERR_INVALID_STATE;
    if (!load(slot, &s_clip))         { snprintf(err, err_len, "no message in this slot"); return ESP_ERR_NOT_FOUND; }
    s_stop = false;
    s_err[0] = 0;
    s_slot = slot;
    if (xTaskCreatePinnedToCore(over_task, "voice_tx", 4096, NULL, 7, NULL, 1) != pdPASS) {
        s_slot = -1;
        heap_caps_free(s_clip.s);
        s_clip.s = NULL;
        snprintf(err, err_len, "could not start the task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void voice_tx_stop(void)
{
    if (s_slot >= 0) { s_stop = true; ESP_LOGI(TAG, "stop requested"); }
}

int voice_tx_sending(void) { return s_slot; }
const char *voice_tx_error(void) { return s_err; }

static void listen_task(void *arg)
{
    clip_t *c = arg;
    /* The speaker runs at 48 kHz stereo (the DSP rate). */
    int16_t out[480 * 2];
    const float step = (float)c->rate / 48000.0f;
    const long total = (long)((float)c->n / step);
    for (long pos = 0; pos < total && rx_audio_aux_active(); ) {
        int i = 0;
        for (; i < 480 && pos < total; i++, pos++) {
            int k = (int)(pos * step);
            out[2 * i] = out[2 * i + 1] = c->s[k < c->n ? k : c->n - 1];
        }
        if (rx_audio_aux_write(out, i) != i) break;
    }
    rx_audio_aux_claim(false);
    heap_caps_free(c->s);
    heap_caps_free(c);
    s_listening = false;
    vTaskDelete(NULL);
}

bool voice_tx_listen(int slot)
{
    if (s_listening || rx_audio_aux_active()) return false;
    clip_t *c = heap_caps_malloc(sizeof *c, MALLOC_CAP_SPIRAM);
    if (!c || !load(slot, c)) { heap_caps_free(c); return false; }
    s_listening = true;
    if (!rx_audio_aux_claim(true) ||
        xTaskCreatePinnedToCore(listen_task, "voice_play", 6144, c, 5, NULL, 1) != pdPASS) {
        rx_audio_aux_claim(false);
        heap_caps_free(c->s);
        heap_caps_free(c);
        s_listening = false;
        return false;
    }
    return true;
}
