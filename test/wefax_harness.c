// gcc -O2 -Wall -Imain/feat test/wefax_harness.c main/feat/wefax.c -lm
// Generated fax: start tone, 20 s phasing, a picture of 8 vertical bars, stop
// tone, with white noise. With a WAV argument (stereo float or 16 bit, I and Q)
// it decodes that file instead and writes wefax.pgm.
//   a.out file.wav centre_hz
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wefax.h"

#define FS 6000
#define CENTRE 400.0
#define PI 3.14159265358979

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static uint8_t pic[4000][WEFAX_W];
static int nlines, ev_count[4];
static void on_line(const uint8_t l[WEFAX_W], void *u) { (void)u; if (nlines < 4000) memcpy(pic[nlines++], l, WEFAX_W); }
static void on_ev(wefax_event_t e, void *u) { (void)u; ev_count[e]++; }

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * PI * v);
}

static wefax_t w;
static double phase, tnow, noise_sd, clk;   // clk: sender's clock error

// video 0..1 for dur seconds
static void send(double (*video)(double), double dur)
{
    long n = (long)(dur * FS + 0.5);
    for (long i = 0; i < n; i++, tnow += 1.0 / FS) {
        double f = CENTRE + WEFAX_DEV_HZ * (2 * video(tnow) - 1);
        phase += 2 * PI * f / FS;
        float re = (float)(cos(phase) + noise_sd * gauss());
        float im = (float)(sin(phase) + noise_sd * gauss());
        wefax_feed(&w, &re, &im, 1, on_line, on_ev, 0);
    }
}

// The sender's lines start 0.137 s after the receiver's: phasing must move them.
static double linepos(double t) { double p = (t - 0.137) * 2.0 * (1.0 + clk); return p - floor(p); }
static double v_start(double t) { return fmod(t * 300.0, 1.0) < 0.5; }
static double v_stop(double t) { return fmod(t * 450.0, 1.0) < 0.5; }
static double v_phasing(double t) { double p = linepos(t); return p < 0.025 || p > 0.975; }
static double v_bars(double t) { return ((int)(linepos(t) * 8)) & 1; }

static void synth(double snr_noise, double ppm, const char *name)
{
    clk = ppm * 1e-6;
    CHECK(wefax_init(&w, FS, CENTRE, 120));
    nlines = 0;
    memset(ev_count, 0, sizeof ev_count);
    phase = tnow = 0;
    noise_sd = snr_noise;
    send(v_start, 5);
    send(v_phasing, 20);
    int first = nlines;
    send(v_bars, 30);
    int last = nlines;
    send(v_stop, 5);

    double err = 0;
    long cnt = 0;
    for (int y = first + 2; y < last - 2; y++)
        for (int x = 0; x < WEFAX_W; x++) {
            int bar = x * 8 / WEFAX_W, edge = x * 8 % WEFAX_W;
            if (edge < 80 || edge > WEFAX_W - 80) continue;     // bar edges
            err += abs(pic[y][x] - ((bar & 1) ? 255 : 0));
            cnt++;
        }
    printf("%s: %d lines, mean pixel error %.1f, start %d phased %d stop %d, clock %+.0f measured %+.0f ppm\n",
           name, nlines, cnt ? err / cnt : 999.0, ev_count[0], ev_count[1], ev_count[2],
           ppm, ev_count[WEFAX_EV_SLANT] ? w.slant_ppm : NAN);
    // the picture is only straight if the clock is right
    if (ppm == 0) CHECK(cnt && err / cnt < (snr_noise > 0 ? 40 : 8));
    CHECK(ev_count[WEFAX_EV_SLANT] == 1);
    CHECK(fabs(w.slant_ppm - ppm) < 30);
    CHECK(ev_count[WEFAX_EV_START] == 1);
    CHECK(ev_count[WEFAX_EV_PHASED] >= 1);
    CHECK(ev_count[WEFAX_EV_STOP] == 1);
}

static int decode_wav(const char *path, float centre)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    uint8_t h[12], c[8], fmt[16] = { 0 };
    if (fread(h, 1, 12, f) != 12) return 1;
    uint32_t len = 0;
    while (fread(c, 1, 8, f) == 8) {
        len = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "data", 4)) break;
        if (!memcmp(c, "fmt ", 4)) { if (fread(fmt, 1, 16, f) != 16) return 1; len -= 16; }
        fseek(f, len, SEEK_CUR);
    }
    int ch = fmt[2], rate = fmt[4] | fmt[5] << 8 | fmt[6] << 16, bits = fmt[14];
    if (ch != 2 || !wefax_init(&w, rate, centre, 120)) { printf("need a stereo I/Q WAV\n"); return 1; }
    for (;;) {
        float iq[2];
        if (bits == 16) {
            int16_t s[2];
            if (fread(s, 2, 2, f) != 2) break;
            iq[0] = s[0] / 32768.0f; iq[1] = s[1] / 32768.0f;
        } else if (fread(iq, 4, 2, f) != 2) break;
        wefax_feed(&w, &iq[0], &iq[1], 1, on_line, on_ev, 0);
    }
    fclose(f);
    FILE *o = fopen("wefax.pgm", "wb");
    fprintf(o, "P5\n%d %d\n255\n", WEFAX_W, nlines);
    fwrite(pic, WEFAX_W, nlines, o);
    fclose(o);
    printf("%d lines at %d Hz, start %d phased %d stop %d -> wefax.pgm\n",
           nlines, rate, ev_count[0], ev_count[1], ev_count[2]);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 2) return decode_wav(argv[1], (float)atof(argv[2]));
    for (int i = -2; i <= 2; i++) {
        synth(0.0, i * 150, "clean");
        synth(0.3, i * 150, "noisy");
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
