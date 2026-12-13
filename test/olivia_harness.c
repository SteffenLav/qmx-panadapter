// Olivia host test.
//   gcc -O2 -Wall -Imain/feat test/olivia_harness.c main/feat/olivia.c -lm
// No argument: loopback of every mode, noise and noise alone.
// wav tones bw [centre]: decode a 16-bit mono/stereo WAV (e.g. from fldigi).
// -tx out.wav tones bw text: write our transmit audio for fldigi to decode.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "olivia.h"

static char got[2048];
static int  ngot;
static void rx_cb(char c, void *u) { (void)u; if (ngot < (int)sizeof got - 1) got[ngot++] = c; got[ngot] = 0; }

static float gauss(void)
{
    float u = (rand() + 1.0f) / (RAND_MAX + 2.0f), v = (rand() + 1.0f) / (RAND_MAX + 2.0f);
    return sqrtf(-2 * logf(u)) * cosf(6.2831853f * v);
}

static olivia_rx_t rx;
static olivia_tx_t tx;

// snr_db is signal to noise in 2500 Hz, the figure WSJT and fldigi users quote.
static bool loop(int tones, int bw, float snr_db, float off_hz)
{
    enum { FS = 6000 };
    static const char *msg = "CQ CQ de OZ1LAV OZ1LAV pse k 0123456789 /?.,-";
    static float a[FS * 200], z[FS * 200];
    olivia_tx_init(&tx, FS, 1500.0f + off_hz, tones, bw);
    olivia_tx_push(&tx, msg);
    olivia_tx_end(&tx);
    int lead = FS * 13 / 10;
    memset(a, 0, sizeof a);
    int n = lead + olivia_tx_fill(&tx, a + lead, FS * 180, 2, NULL, NULL);
    n += FS * 6;
    if (snr_db < 90) {
        float ps = 0.5f;   // tone of peak 1
        float sigma = sqrtf(ps / powf(10, snr_db / 10) * (FS / 2.0f) / 2500.0f);
        for (int i = 0; i < n; i++) a[i] += sigma * gauss();
    }
    ngot = 0; got[0] = 0;
    if (!olivia_rx_init(&rx, FS, 1500.0f, tones, bw)) return false;
    olivia_rx_feed(&rx, a, z, n, rx_cb, NULL);
    bool ok = strstr(got, msg) != NULL;
    printf("%2d/%-4d snr %5.1f off %+5.1f: %s  %.0f s  '%s'\n", tones, bw, snr_db, off_hz,
           ok ? "ok  " : "FAIL", (double)n / FS, ok ? "" : got);
    return ok;
}

static int wav(const char *path, int tones, int bw, float centre)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    unsigned char h[12], c[8];
    int ch = 1, rate = 0;
    if (fread(h, 1, 12, f) != 12) return 1;
    while (fread(c, 1, 8, f) == 8) {
        unsigned len = c[4] | c[5] << 8 | c[6] << 16 | (unsigned)c[7] << 24;
        if (!memcmp(c, "fmt ", 4)) {
            unsigned char m[16];
            if (fread(m, 1, 16, f) != 16) return 1;
            ch = m[2]; rate = m[4] | m[5] << 8 | m[6] << 16;
            printf("format %d, %d ch, %d Hz, %d bit\n", m[0], ch, rate, m[14]);
            fseek(f, len - 16, SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) break;
        else fseek(f, len, SEEK_CUR);
    }
    if (!olivia_rx_init(&rx, rate, centre, tones, bw)) { printf("rate not usable\n"); return 1; }
    short s[8]; float re, im = 0; ngot = 0; got[0] = 0;
    float best = 0, off = 0;
    while (fread(s, 2, ch, f) == (size_t)ch) {
        re = s[0] / 32768.0f;
        olivia_rx_feed(&rx, &re, &im, 1, rx_cb, NULL);
        if (rx.best > best) { best = rx.best; off = olivia_rx_offset_hz(&rx); }
    }
    for (int i = 0; i < rate * 6; i++) { re = 1e-4f * gauss(); olivia_rx_feed(&rx, &re, &im, 1, rx_cb, NULL); }
    printf("score %.1f offset %+.1f Hz\ndecoded: '%s'\n", best, off, got);
    fclose(f);
    return 0;
}

static void le(FILE *f, unsigned v, int n) { while (n--) { fputc(v & 255, f); v >>= 8; } }

static int write_tx(const char *path, int tones, int bw, const char *text)
{
    enum { FS = 8000 };
    static float a[FS * 200];
    olivia_tx_init(&tx, FS, 1500.0f, tones, bw);
    olivia_tx_push(&tx, text);
    olivia_tx_end(&tx);
    int n = FS + olivia_tx_fill(&tx, a + FS, FS * 190, 2, NULL, NULL);
    n += FS * 3;
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 1; }
    fputs("RIFF", f); le(f, 36 + n * 2, 4); fputs("WAVEfmt ", f);
    le(f, 16, 4); le(f, 1, 2); le(f, 1, 2); le(f, FS, 4); le(f, FS * 2, 4); le(f, 2, 2); le(f, 16, 2);
    fputs("data", f); le(f, n * 2, 4);
    for (int i = 0; i < n; i++) le(f, (unsigned)(int)(a[i] * 16000), 2);
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 5 && !strcmp(argv[1], "-tx")) return write_tx(argv[2], atoi(argv[3]), atoi(argv[4]), argv[5]);
    if (argc > 3) return wav(argv[1], atoi(argv[2]), atoi(argv[3]), argc > 4 ? (float)atof(argv[4]) : 1500.0f);
    int fails = 0;
    for (int i = 0; i < olivia_nmodes; i++)
        fails += !loop(olivia_modes[i].tones, olivia_modes[i].bw, 99, 0);
    fails += !loop(8, 250, -10, 0);
    fails += !loop(8, 250, -10, 47);
    fails += !loop(16, 500, -10, -62);
    fails += !loop(32, 1000, -9, 31);
    // Noise alone must print nothing.
    static float a[6000], z[6000];
    olivia_rx_init(&rx, 6000, 1500.0f, 8, 250);
    ngot = 0; got[0] = 0;
    float top = 0;
    for (int s = 0; s < 600; s++) {
        for (int i = 0; i < 6000; i++) a[i] = 0.3f * gauss();
        olivia_rx_feed(&rx, a, z, 6000, rx_cb, NULL);
        if (rx.best > top) top = rx.best;
    }
    printf("noise, 600 s: %d chars, highest score %.2f\n", ngot, top);
    fails += ngot > 0;
    printf("%s\n", fails ? "FAILED" : "OK");
    return fails != 0;
}
