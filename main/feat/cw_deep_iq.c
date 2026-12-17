/* F05: I/Q to audio for the DeepCW model. The model reads audio at 3200 Hz with the CW tone at
 * 800 Hz (+-12 Hz). This takes the raw 48 kHz I/Q, mixes the dial frequency to 0 with its own
 * NCO (same mapping as the spectrum, ui_get_if_offset_hz()), low-pass filters and decimates by
 * 15 to a complex stream at 3200 Hz, then shifts it up by 800 Hz (= fs/4, so the shift is the
 * sequence 1, j, -1, -j) and keeps the real part. A signal on the dial lands at 800 Hz; a signal
 * D Hz above the dial lands at 800 + D Hz.
 * Own front end, like rtty_fe_run(): it does not share the speaker path, so it works with RX audio
 * off. The decimation phase is kept across calls, because DSP_FFT_SIZE is not a multiple of 15. */
#include <math.h>
#include <stdint.h>
#include "esp_heap_caps.h"
#include "cw_deep.h"

#define FS_IN    48000
#define DECIM    15
#define NTAPS    129                 /* complex FIR at 48 kHz, one output per 15 inputs */
#define OUTBLK   128

static float  *s_coef, *s_hre, *s_him;
static int     s_state;              /* 0 not tried, 1 ready, -1 no memory */
static int     s_h, s_phase, s_n4;
static float   s_re = 1.0f, s_im = 0.0f, s_sr = 1.0f, s_si = 0.0f;
static int     s_hz = 0x7fffffff;
static uint32_t s_cnt;
/* Recorder: the same 3200 Hz audio into PSRAM, so a signal can be read back and run through the model
 * on the PC. Works with the model stopped. */
static int16_t *s_rec;
static volatile uint32_t s_rec_n, s_rec_cap;
static volatile bool s_rec_on;

static bool init(void)
{
    if (s_state) return s_state > 0;
    s_coef = heap_caps_malloc(NTAPS * sizeof(float), MALLOC_CAP_SPIRAM);
    s_hre  = heap_caps_calloc(NTAPS, sizeof(float), MALLOC_CAP_SPIRAM);
    s_him  = heap_caps_calloc(NTAPS, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!s_coef || !s_hre || !s_him) { s_state = -1; return false; }
    /* Windowed sinc, cutoff 700 Hz. After the shift to 800 Hz the audio spans 100..1500 Hz, so the
     * negative half of the baseband does not fold across 0 Hz. At 48 kHz and 129 taps (Hamming) the
     * transition is about 1.3 kHz: stop band from 2.0 kHz, below the alias edge 3200 - 700 = 2500 Hz. */
    const float fc = 700.0f / FS_IN;
    const int   M  = NTAPS - 1;
    float sum = 0.0f;
    for (int n = 0; n < NTAPS; n++) {
        float m = (float)n - M / 2.0f, x = 2.0f * fc * m;
        float sinc = (m == 0.0f) ? 1.0f : sinf((float)M_PI * x) / ((float)M_PI * x);
        s_coef[n] = 2.0f * fc * sinc * (0.54f - 0.46f * cosf(2.0f * (float)M_PI * n / M));
        sum += s_coef[n];
    }
    for (int n = 0; n < NTAPS; n++) s_coef[n] /= sum;
    s_state = 1;
    return true;
}

void cw_deep_iq_feed(const int16_t *iq, int pairs, int iq_hz)
{
    if (!init()) return;
    if (iq_hz != s_hz) {
        float w = 2.0f * (float)M_PI * (float)iq_hz / (float)FS_IN;
        s_sr = cosf(w); s_si = sinf(w); s_hz = iq_hz;
    }
    float out[OUTBLK];
    int   no = 0;
    for (int i = 0; i < pairs; i++) {
        float c = s_re, s = s_im;
        float nre = c * s_sr - s * s_si, nim = c * s_si + s * s_sr;
        s_re = nre; s_im = nim;
        if ((++s_cnt & 255u) == 0) { float k = 1.5f - 0.5f * (s_re * s_re + s_im * s_im); s_re *= k; s_im *= k; }
        float I = (float)iq[2 * i], Q = (float)iq[2 * i + 1];
        s_hre[s_h] = I * c + Q * s;               /* (I + jQ) * (c - js) */
        s_him[s_h] = Q * c - I * s;
        if (++s_h == NTAPS) s_h = 0;
        if (++s_phase < DECIM) continue;
        s_phase = 0;
        float ar = 0.0f, ai = 0.0f;
        int   p = s_h;                             /* oldest sample */
        for (int k = 0; k < NTAPS; k++) {          /* symmetric filter: order does not matter */
            ar += s_coef[k] * s_hre[p];
            ai += s_coef[k] * s_him[p];
            if (++p == NTAPS) p = 0;
        }
        float y;
        switch (s_n4) { case 0: y = ar; break; case 1: y = -ai; break; case 2: y = -ar; break; default: y = ai; break; }
        s_n4 = (s_n4 + 1) & 3;
        if (s_rec_on) {
            if (s_rec_n < s_rec_cap) { float v = y * 32.0f; /* x32: weak signals round to 0 otherwise; divide by 32 on the host */ if (v < -32768.0f) v = -32768.0f; else if (v > 32767.0f) v = 32767.0f; s_rec[s_rec_n++] = (int16_t)v; }
            else s_rec_on = false;
        }
        out[no++] = y * (1.0f / 32768.0f);
        if (no == OUTBLK) { if (cw_deep_running()) cw_deep_feed(out, no); no = 0; }
    }
    if (no && cw_deep_running()) cw_deep_feed(out, no);
}

bool cw_deep_iq_rec_start(int seconds)
{
    if (seconds < 1 || seconds > 120) return false;
    s_rec_on = false;
    if (!s_rec) s_rec = heap_caps_malloc(120 * 3200 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_rec) return false;
    s_rec_n = 0; s_rec_cap = (uint32_t)seconds * 3200;
    s_rec_on = true;
    return true;
}
bool cw_deep_iq_rec_active(void) { return s_rec_on; }
const int16_t *cw_deep_iq_rec_get(uint32_t *n) { *n = s_rec_n; return s_rec; }
