#include "cw_deep_fe.h"
#include <math.h>
#include <stdlib.h>

#define PI_F 3.14159265358979f

static int cmpf(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* numpy reflect padding */
static inline float at(const float *a, long n, long i)
{
    if (i < 0) i = -i;
    if (i >= n) i = 2 * (n - 1) - i;
    return a[i];
}

size_t cwd_spectrogram(const float *audio, size_t n, float *out)
{
    if (n < CWD_FFT) return 0;
    static float win[CWD_FFT], cs[CWD_BINS][CWD_FFT], sn[CWD_BINS][CWD_FFT];
    static int ready;
    if (!ready) {
        for (int i = 0; i < CWD_FFT; i++) {
            win[i] = 0.5f - 0.5f * cosf(2 * PI_F * i / CWD_FFT);       /* periodic Hann */
            for (int b = 0; b < CWD_BINS; b++) {
                float ph = 2 * PI_F * (float)(((CWD_BIN0 + b) * i) % CWD_FFT) / CWD_FFT;
                cs[b][i] = cosf(ph) * win[i];
                sn[b][i] = sinf(ph) * win[i];
            }
        }
        ready = 1;
    }
    size_t frames = cwd_frames(n);
    for (size_t f = 0; f < frames; f++) {
        long s = (long)(f * CWD_HOP) - CWD_FFT / 2;
        for (int b = 0; b < CWD_BINS; b++) {
            float re = 0, im = 0;
            for (int i = 0; i < CWD_FFT; i++) {
                float x = at(audio, (long)n, s + i);
                re += x * cs[b][i];
                im -= x * sn[b][i];
            }
            out[f * CWD_BINS + b] = sqrtf(re * re + im * im);
        }
    }
    /* Noise level: the 0.9 quantile / Rayleigh factor, at least peak * 1e-3 and 1e-5. */
    size_t m = frames * CWD_BINS;
    float *tmp = malloc(m * sizeof(float));
    if (!tmp) return 0;
    for (size_t i = 0; i < m; i++) tmp[i] = out[i];
    qsort(tmp, m, sizeof(float), cmpf);
    float q = tmp[(size_t)floorf(0.9f * (float)(m - 1))] / sqrtf(-2.0f * logf(1.0f - 0.9f));
    float lo = tmp[m - 1] * 1e-3f;
    float noise = q > lo ? q : lo;
    if (noise < 1e-5f) noise = 1e-5f;
    free(tmp);
    for (size_t i = 0; i < m; i++) out[i] = log1pf(out[i] / noise);
    return frames;
}
