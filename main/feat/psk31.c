#include "psk31.h"
#include "psk31_varicode.h"
#include <math.h>
#include <string.h>

#define PI_F       3.14159265f
#define SQL_OPEN   0.45f
#define SQL_CLOSE  0.30f
#define QUAL_ALPHA (1.0f / 24)       // about 0.8 s
#define AFC_GAIN   0.02f
#define AFC_MAX_HZ 15.0f

static void set_step(psk31_t *p)
{
    float w = -2.0f * PI_F * (p->centre_hz + p->afc_hz) / p->fs;
    p->step_re = cosf(w);
    p->step_im = sinf(w);
}

bool psk31_init(psk31_t *p, int fs_hz, float centre_hz)
{
    return psk31_init_baud(p, fs_hz, centre_hz, PSK31_BAUD);
}

bool psk31_init_baud(psk31_t *p, int fs_hz, float centre_hz, float baud)
{
    // The rate after decimation is 16 samples per symbol: 500 Hz or 1000 Hz.
    const int low = baud > 40.0f ? 1000 : 500;
    if (fs_hz < low || fs_hz % low) return false;
    memset(p, 0, sizeof *p);
    p->baud = low == 1000 ? PSK63_BAUD : PSK31_BAUD;
    p->fs = (float)fs_hz;
    p->decim = fs_hz / low;
    p->centre_hz = centre_hz;
    p->osc_re = 1.0f;
    float sum = 0;
    for (int i = 0; i < PSK31_TAPS; i++) {
        p->taps[i] = 0.5f - 0.5f * cosf(2.0f * PI_F * (i + 0.5f) / PSK31_TAPS);
        sum += p->taps[i];
    }
    for (int i = 0; i < PSK31_TAPS; i++) p->taps[i] /= sum;
    set_step(p);
    return true;
}

static void varicode_bit(psk31_t *p, int bit, psk31_char_cb_t cb, void *user)
{
    p->bits = (p->bits << 1) | (uint32_t)bit;
    if (p->bits & 3) return;                        // no "00" yet
    uint32_t code = p->bits >> 2;
    p->bits = 0;
    if (!code || (!p->open && !p->no_squelch)) return;
    char s[13];
    int len = 0;
    while (len < 12 && (code >> len)) len++;
    if (code >> len) return;                        // longer than any code
    for (int i = 0; i < len; i++) s[i] = (code >> (len - 1 - i)) & 1 ? '1' : '0';
    s[len] = '\0';
    for (int c = 0; c < 128; c++) {
        if (strcmp(s, psk31_varicode[c]) == 0) {
            if (c >= 32 || c == '\n' || c == '\r' || c == '\b') cb((char)c, user);
            return;
        }
    }
}

static void symbol(psk31_t *p, float re, float im, psk31_char_cb_t cb, void *user)
{
    // d = now * conj(previous). Re > 0: no reversal = 1. Reversal = 0.
    float dr = re * p->prev_re + im * p->prev_im;
    float di = im * p->prev_re - re * p->prev_im;
    p->prev_re = re;
    p->prev_im = im;
    float mag2 = dr * dr + di * di;
    if (mag2 <= 1e-30f) return;

    float sr = (dr * dr - di * di) / mag2;          // cos of twice the error
    float si = (2.0f * dr * di) / mag2;
    // The LENGTH of the average, not its real part: a tuning error turns the
    // vector but does not shorten it, so the squelch opens and the AFC can
    // pull in. With the real part, 4 Hz off never opened (harness).
    p->q_re += QUAL_ALPHA * (sr - p->q_re);
    p->q_im += QUAL_ALPHA * (si - p->q_im);
    p->quality = sqrtf(p->q_re * p->q_re + p->q_im * p->q_im);
    if (!p->open && p->quality > SQL_OPEN) p->open = true;
    else if (p->open && p->quality < SQL_CLOSE) p->open = false;

    if (p->open && !p->no_afc) {
        float err_hz = 0.5f * atan2f(si, sr) / (2.0f * PI_F) * p->baud;
        p->afc_hz += AFC_GAIN * err_hz;
        if (p->afc_hz > AFC_MAX_HZ) p->afc_hz = AFC_MAX_HZ;
        if (p->afc_hz < -AFC_MAX_HZ) p->afc_hz = -AFC_MAX_HZ;
        set_step(p);
    }
    varicode_bit(p, dr > 0, cb, user);
}

// Power in the matched filter moved by `bins` of 500/32 Hz. 6 bins is far
// enough that the signal itself leaks little into it.
static float side_power(const psk31_t *p, int bins)
{
    float w = 2.0f * PI_F * bins / PSK31_TAPS;
    float cr = cosf(w), ci = sinf(w), or_ = 1, oi = 0, yr = 0, yi = 0;
    for (int i = 0, j = p->hist_pos; i < PSK31_TAPS; i++, j = (j + 1) % PSK31_TAPS) {
        float xr = p->taps[i] * p->hist_re[j], xi = p->taps[i] * p->hist_im[j];
        yr += xr * or_ - xi * oi;
        yi += xr * oi + xi * or_;
        float t = or_ * cr - oi * ci;
        oi = or_ * ci + oi * cr;
        or_ = t;
    }
    return yr * yr + yi * yi;
}

float psk31_level_db(const psk31_t *p)
{
    if (p->noise_pow <= 0 || p->sig_pow <= 0) return 0;
    return 10.0f * log10f(p->sig_pow / p->noise_pow);
}

// One sample at 500 Hz.
static void low_rate(psk31_t *p, float re, float im, psk31_char_cb_t cb, void *user)
{
    p->hist_re[p->hist_pos] = re;
    p->hist_im[p->hist_pos] = im;
    p->hist_pos = (p->hist_pos + 1) % PSK31_TAPS;
    float yr = 0, yi = 0;
    for (int i = 0, j = p->hist_pos; i < PSK31_TAPS; i++, j = (j + 1) % PSK31_TAPS) {
        yr += p->taps[i] * p->hist_re[j];
        yi += p->taps[i] * p->hist_im[j];
    }

    // The envelope peaks at symbol centres. Average it per clock phase.
    p->env[p->phase] += 0.05f * (yr * yr + yi * yi - p->env[p->phase]);

    if (p->phase == 0) {
        // The quieter side: a neighbour on one side is not noise.
        float a = side_power(p, 6), b = side_power(p, -6);
        p->noise_pow += QUAL_ALPHA * ((a < b ? a : b) - p->noise_pow);
        p->sig_pow += QUAL_ALPHA * (yr * yr + yi * yi - p->sig_pow);
        symbol(p, yr, yi, cb, user);
        p->walked = false;
    }

    // Walk the sample point one step per symbol towards the peak. Done in the
    // middle of a symbol, so no sample point is lost or taken twice.
    if (p->phase == PSK31_SPS / 2 && !p->walked) {
        int best = 0;
        for (int i = 1; i < PSK31_SPS; i++) if (p->env[i] > p->env[best]) best = i;
        if (best) {
            int shift = best <= PSK31_SPS / 2 ? 1 : PSK31_SPS - 1;   // 1: later
            float tmp[PSK31_SPS];
            for (int i = 0; i < PSK31_SPS; i++) tmp[i] = p->env[(i + shift) % PSK31_SPS];
            memcpy(p->env, tmp, sizeof tmp);
            p->phase += shift == 1 ? -1 : 1;
            p->walked = true;
        }
    }
    p->phase = (p->phase + 1) % PSK31_SPS;
}

void psk31_feed(psk31_t *p, const float *re, const float *im, int n,
                psk31_char_cb_t cb, void *user)
{
    for (int i = 0; i < n; i++) {
        p->acc_re += re[i] * p->osc_re - im[i] * p->osc_im;
        p->acc_im += re[i] * p->osc_im + im[i] * p->osc_re;
        float nr = p->osc_re * p->step_re - p->osc_im * p->step_im;
        p->osc_im = p->osc_re * p->step_im + p->osc_im * p->step_re;
        p->osc_re = nr;
        if (++p->renorm == 1024) {
            p->renorm = 0;
            float m = sqrtf(p->osc_re * p->osc_re + p->osc_im * p->osc_im);
            p->osc_re /= m;
            p->osc_im /= m;
        }
        if (++p->acc_n == p->decim) {
            low_rate(p, p->acc_re / p->decim, p->acc_im / p->decim, cb, user);
            p->acc_re = p->acc_im = 0;
            p->acc_n = 0;
        }
    }
}
