/* gcc -O2 -o vr test/voice_resample_harness.c -lm && ./vr
 * Tone at 12 kHz, resampled to 48 kHz: level of the tone and of its mirror image. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "../main/feat/voice_resample.inc"

static double level(const float *x, int n, double hz)
{
    double re = 0, im = 0, ws = 0;
    for (int i = 0; i < n; i++) {
        double w = 0.5 - 0.5 * cos(2 * M_PI * i / n);
        re += w * x[i] * cos(2 * M_PI * hz * i / 48000);
        im += w * x[i] * sin(2 * M_PI * hz * i / 48000);
        ws += w;
    }
    return 20 * log10(2 * sqrt(re * re + im * im) / ws / 10000 + 1e-12);
}

int main(void)
{
    static float tab[VR_PHASES + 1][VR_TAPS], lin[48000], sinc[48000];
    static int16_t in[13000];
    int fail = 0;
    vr_init(tab, 0.47f);
    printf("tone Hz | linear tone/image dB | sinc tone/image dB\n");
    for (int f = 300; f <= 3600; f += 300) {
        for (int i = 0; i < 13000; i++) in[i] = (int16_t)lround(10000 * sin(2 * M_PI * f * i / 12000.0));
        for (int i = 0; i < 48000; i++) {
            int k = i / 4 + 100; float fr = (i % 4) * 0.25f;
            lin[i] = in[k] + fr * (in[k + 1] - in[k]);
            sinc[i] = vr_at(tab, in, 13000, k, fr);
        }
        double a = level(lin, 48000, f), b = level(lin, 48000, 12000 - f);
        double c = level(sinc, 48000, f), d = level(sinc, 48000, 12000 - f);
        printf("%7d | %8.2f %8.1f    | %8.2f %8.1f\n", f, a, b, c, d);
        if (fabs(c) > 0.2 || d > -55) fail = 1;
    }
    puts(fail ? "FAIL" : "PASS");
    return fail;
}
