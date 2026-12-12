// gcc -O2 -Wall -Imain/feat test/psk31_harness.c main/feat/psk31.c -lm
// Generated BPSK31 with white noise. SNR is in a 2500 Hz bandwidth (the
// WSJT-X convention). Ideal differential BPSK: bit error 0.5*exp(-Eb/N0),
// Eb/N0 = SNR + 19.0 dB.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "psk31.h"
#include "psk31_varicode.h"

#define FS 8000
#define PI 3.14159265358979

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static char got[20000];
static int ngot;
static void on_char(char c, void *u) { (void)u; if (ngot < (int)sizeof got - 1) got[ngot++] = c; }

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * PI * v);
}

// Feeds one transmission: 64 reversals, the text, 32 steady symbols.
// amp 0 = noise only. baud_err is a fraction.
static void run(const char *text, double snr_db, double amp, double f_tx, double baud_err)
{
    static unsigned char bits[200000];
    int nb = 0;
    for (int i = 0; i < 64; i++) bits[nb++] = 0;
    for (const char *c = text; *c; c++) {
        for (const char *b = psk31_varicode[(int)*c]; *b; b++) bits[nb++] = *b - '0';
        bits[nb++] = 0;
        bits[nb++] = 0;
    }
    for (int i = 0; i < 32; i++) bits[nb++] = 1;

    double sps = FS / (PSK31_BAUD * (1 + baud_err));
    double psig = 0.25 * 0.9;   // unit carrier, shaped: about 0.22..0.5
    // noise variance per sample: N0 * FS/2, N0 = Psig / (2500 * SNR)
    double sigma = sqrt(psig / (2500 * pow(10, snr_db / 10)) * FS / 2);

    static psk31_t p;
    psk31_init(&p, FS, 1000.0f);
    ngot = 0;
    float re[256], im[256] = {0};
    int n = 0, prev = 1, cur = 1, sym = -1;
    double total = sps * nb;
    for (long t = 0; t < (long)total; t++) {
        int k = (int)(t / sps);
        if (k != sym) {
            sym = k;
            prev = cur;
            if (!bits[k]) cur = -cur;
        }
        double x = t / sps - k;
        double a = prev * (1 + cos(PI * x)) / 2 + cur * (1 - cos(PI * x)) / 2;
        re[n++] = (float)(amp * a * cos(2 * PI * f_tx * t / FS + 0.7) + sigma * gauss());
        if (n == 256) { psk31_feed(&p, re, im, n, on_char, NULL); n = 0; }
    }
    psk31_feed(&p, re, im, n, on_char, NULL);
    got[ngot] = 0;
}

static int edit_distance(const char *a, const char *b)
{
    int m = (int)strlen(a), n = (int)strlen(b);
    int *row = malloc((n + 1) * sizeof *row);
    for (int j = 0; j <= n; j++) row[j] = j;
    for (int i = 1; i <= m; i++) {
        int diag = row[0];
        row[0] = i;
        for (int j = 1; j <= n; j++) {
            int up = row[j], best = diag + (a[i - 1] != b[j - 1]);
            if (up + 1 < best) best = up + 1;
            if (row[j - 1] + 1 < best) best = row[j - 1] + 1;
            diag = up;
            row[j] = best;
        }
    }
    int d = row[n];
    free(row);
    return d;
}

static char text[4001];

static double cer(double snr, double f_tx, double baud_err)
{
    run(text, snr, 1.0, f_tx, baud_err);
    return 100.0 * edit_distance(text, got) / strlen(text);
}

int main(void)
{
    for (int i = 0; i < 128; i++) {
        const char *c = psk31_varicode[i];
        size_t l = strlen(c);
        CHECK(l && c[0] == '1' && c[l - 1] == '1' && !strstr(c, "00"));
        for (int j = 0; j < i; j++) CHECK(strcmp(c, psk31_varicode[j]) != 0);
    }

    const char *unit = "CQ CQ de OZ1LAV OZ1LAV pse k. The quick brown fox 0123456789 ";
    for (size_t i = 0; i < sizeof text - 1; i++) text[i] = unit[i % strlen(unit)];
    srand(1);

    printf("clean: CER %.2f %%\n", cer(30, 1000, 0));
    printf("SNR dB (2500 Hz)  CER %%   ideal bit error\n");
    for (int snr = -7; snr >= -15; snr--) {
        double ebn0 = pow(10, (snr + 19.03) / 10);
        printf("  %4d            %6.2f   %.1e\n", snr, cer(snr, 1000, 0), 0.5 * exp(-ebn0));
    }
    printf("tuning error at -9 dB:\n");
    const double off[] = { 4, -4, 7, -7, 10 };
    for (int i = 0; i < 5; i++) printf("  %+4.0f Hz  CER %6.2f %%\n", off[i], cer(-9, 1000 + off[i], 0));
    printf("symbol rate error at -9 dB:\n");
    printf("  +0.1 %%  CER %6.2f %%\n", cer(-9, 1000, 0.001));
    printf("  -0.1 %%  CER %6.2f %%\n", cer(-9, 1000, -0.001));

    static char noise[4001];
    for (int i = 0; i < 4000; i++) noise[i] = ' ';
    run(noise, 0, 0.0, 1000, 0);     // about 6 min of noise only
    CHECK(ngot < 5);
    CHECK(cer(30, 1000, 0) == 0.0);
    CHECK(cer(-10, 1000, 0) < 1.0);
    CHECK(cer(-9, 1007, 0) < 2.0);
    run(noise, 0, 0.0, 1000, 0);
    printf("noise only: %d characters in %.0f s\n", ngot, (64 + 4000 * 3 + 32) / 31.25);
    printf(fails ? "%d FAILED\n" : "table OK\n", fails);
    return fails != 0;
}
