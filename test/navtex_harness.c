// gcc -O2 -Wall -Imain/feat test/navtex_harness.c main/feat/navtex.c -lm
// Generated SITOR-B with noise, frequency error, inversion and a late start.
// With a WAV argument (16 bit, mono audio or stereo I/Q) it decodes that file:
//   a.out file.wav centre_hz
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "navtex.h"

#define FS 6000
#define PI 3.14159265358979

static const char *TEXT =
    "ZCZC MA42\nISTANBUL RADIO 131400 UTC DEC 26\nGALE WARNING NO 7/26.\n"
    "AEGEAN SEA (NORTH): NE 7, TEMPO 8?\nNNNN\n";

static char got[4000];
static int ngot;
static void on_char(char c, void *u) { (void)u; if (ngot < 3999) got[ngot++] = c; got[ngot] = 0; }

static const char LET[] = "JFCKWYPQGMXVASIUDRENZLHOBT";
static const int  LETC[] = {0x17,0x1B,0x1D,0x1E,0x27,0x2B,0x2D,0x2E,0x35,0x39,0x3A,0x3C,0x47,
                            0x4B,0x4D,0x4E,0x53,0x55,0x56,0x59,0x63,0x65,0x69,0x71,0x72,0x74};
static const char FIG[] = "!:(260&1./=-'8743,+)9?5";
static const int  FIGC[] = {0x1B,0x1D,0x1E,0x27,0x2B,0x2D,0x35,0x2E,0x39,0x3A,0x3C,0x47,0x4B,
                            0x4D,0x4E,0x55,0x56,0x59,0x63,0x65,0x71,0x72,0x74};

static int encode(const char *t, int *out)
{
    int n = 0, figs = 0;
    for (; *t; t++) {
        const char *p;
        if (*t == ' ') out[n++] = 0x5C;
        else if (*t == '\n') { out[n++] = 0x78; out[n++] = 0x6C; }
        else if ((p = strchr(LET, *t))) {
            if (figs) { out[n++] = 0x5A; figs = 0; }
            out[n++] = LETC[p - LET];
        } else if ((p = strchr(FIG, *t))) {
            if (!figs) { out[n++] = 0x36; figs = 1; }
            out[n++] = FIGC[p - FIG];
        }
    }
    return n;
}

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * PI * v);
}

static navtex_t nx;

// SNR is set by noise per sample against a unit carrier.
static int run(const char *name, double noise, double off_hz, int inv, int skip_places)
{
    int msg[600], stream[1400], n = encode(TEXT, msg), places = 0, lead = 40;
    for (int q = 0; q < 2 * (n + lead) + 8; q++) {
        int c;
        if (!(q & 1)) { int k = q / 2 - lead; c = k < 0 ? 0x66 : k < n ? msg[k] : 0x0F; }
        else { int k = (q - 5) / 2 - lead; c = q < 5 || k < 0 ? 0x0F : k < n ? msg[k] : 0x0F; }
        stream[places++] = c;
    }
    navtex_init(&nx, FS, 500.0f);
    ngot = 0; got[0] = 0;
    double ph = 0, t = 0;
    for (int b = skip_places * 7 + 3; b < places * 7; b++) {
        int one = (stream[b / 7] >> (b % 7)) & 1;
        double f = 500.0 + off_hz + ((one != inv) ? 85 : -85);
        for (; t < (b + 1) * (FS / 100); t++) {
            ph += 2 * PI * f / FS;
            float re = (float)(cos(ph) + noise * gauss()), im = (float)(sin(ph) + noise * gauss());
            navtex_feed(&nx, &re, &im, 1, on_char, 0);
        }
    }
    const char *tail = strstr(TEXT, "GALE");
    int lost = 0;
    for (int i = 0; i < ngot; i++) lost += got[i] == '*';
    int ok = strstr(got, tail) != NULL && (skip_places > 60 || strstr(got, "ZCZC MA42"));
    printf("%-22s %s  %d chars, %d lost\n", name, ok ? "ok  " : "FAIL", ngot, lost);
    if (!ok) printf("---\n%s\n---\n", got);
    return !ok;
}

static int decode_wav(const char *path, float centre)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    uint8_t h[12], c[8], fmt[16] = { 0 };
    if (fread(h, 1, 12, f) != 12) return 1;
    while (fread(c, 1, 8, f) == 8) {
        uint32_t len = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "data", 4)) break;
        if (!memcmp(c, "fmt ", 4)) { if (fread(fmt, 1, 16, f) != 16) return 1; len -= 16; }
        fseek(f, len, SEEK_CUR);
    }
    int ch = fmt[2], rate = fmt[4] | fmt[5] << 8 | fmt[6] << 16;
    if (fmt[14] != 16 || ch < 1 || ch > 2 || !navtex_init(&nx, rate, centre)) { printf("need 16 bit, up to 48 kHz\n"); return 1; }
    int16_t s[2] = { 0, 0 };
    while (fread(s, 2, ch, f) == (size_t)ch) {
        float re = s[0] / 32768.0f, im = ch == 2 ? s[1] / 32768.0f : 0;
        navtex_feed(&nx, &re, &im, 1, on_char, 0);
    }
    fclose(f);
    printf("%s\n", got);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 2) return decode_wav(argv[1], (float)atof(argv[2]));
    int bad = run("clean", 0, 0, 0, 0);
    bad += run("noise", 1.5, 0, 0, 0);
    bad += run("off +20 Hz", 1.0, 20, 0, 0);
    bad += run("off -20 Hz", 1.0, -20, 0, 0);
    bad += run("inverted", 1.0, 0, 1, 0);
    bad += run("joined mid message", 0.5, 0, 0, 100);
    navtex_init(&nx, FS, 500.0f);
    ngot = 0;
    for (int i = 0; i < FS * 600; i++) {      // ten minutes of noise alone
        float re = (float)gauss(), im = (float)gauss();
        navtex_feed(&nx, &re, &im, 1, on_char, 0);
    }
    printf("%-22s %s  %d chars\n", "noise only", ngot ? "FAIL" : "ok  ", ngot);
    bad += ngot != 0;
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
