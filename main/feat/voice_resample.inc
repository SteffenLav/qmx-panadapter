/* Windowed-sinc resampler for the voice message (T237). Pure C: the host test
 * test/voice_resample_harness.c includes this file.
 *
 * Why not linear interpolation: from the 12 kHz message to 48 kHz it drops 1.8 dB
 * at 3 kHz and leaves a mirror of the speech above 6 kHz only 21 dB down. */
#define VR_TAPS   24
#define VR_PHASES 64

/* cut = cut-off as a fraction of the INPUT sample rate (0.5 = its Nyquist). */
static void vr_init(float tab[VR_PHASES + 1][VR_TAPS], float cut)
{
    for (int p = 0; p <= VR_PHASES; p++) {
        float sum = 0;
        for (int t = 0; t < VR_TAPS; t++) {
            float d = (float)(t - (VR_TAPS / 2 - 1)) - (float)p / VR_PHASES;
            float a = 6.2831853f * cut * d;
            float s = (a > -1e-4f && a < 1e-4f) ? 1.0f : sinf(a) / a;
            float u = d / (VR_TAPS / 2);                    /* -1..1 */
            float w = (u <= -1 || u >= 1) ? 0.0f
                    : 0.42f + 0.5f * cosf(3.14159265f * u) + 0.08f * cosf(6.2831853f * u);
            tab[p][t] = s * w;
            sum += tab[p][t];
        }
        for (int t = 0; t < VR_TAPS; t++) tab[p][t] /= sum;  /* unity gain at DC */
    }
}

/* Sample of s[0..n-1] at position k + frac (0 <= frac < 1). Zero outside. */
static float vr_at(float tab[VR_PHASES + 1][VR_TAPS], const int16_t *s, int n, int k, float frac)
{
    float ph = frac * VR_PHASES;
    int p = (int)ph;
    float m = ph - p, v = 0;
    for (int t = 0; t < VR_TAPS; t++) {
        int i = k + t - (VR_TAPS / 2 - 1);
        if (i >= 0 && i < n) v += s[i] * (tab[p][t] + m * (tab[p + 1][t] - tab[p][t]));
    }
    return v;
}
