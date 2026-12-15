// gcc -O2 -Wall -Imain/feat test/psk31_tx_harness.c main/feat/psk31_tx_core.c main/feat/psk31.c -lm
// The transmit audio, decoded by our own receiver, plus level and spectrum.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "psk31.h"
#include "psk31_tx_core.h"

#define FS 48000
#define TONE 1500.0f
#define PI 3.14159265358979

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static char got[4000], sent[4000];
static int ngot, nsent;
static void on_rx(char c, void *u) { (void)u; if (ngot < (int)sizeof got - 1) got[ngot++] = c; }
static void on_tx(char c, void *u) { (void)u; if (nsent < (int)sizeof sent - 1) sent[nsent++] = c; }

static float audio[FS * 120];

// Power at f, dB, Hann window over the whole buffer.
static double level(const float *x, int n, double f)
{
    double re = 0, im = 0;
    for (int i = 0; i < n; i++) {
        double w = 0.5 - 0.5 * cos(2 * PI * i / (n - 1));
        re += w * x[i] * cos(2 * PI * f * i / FS);
        im += w * x[i] * sin(2 * PI * f * i / FS);
    }
    return 10 * log10(re * re + im * im + 1e-30);
}

int main(void)
{
    const char *text = "CQ CQ CQ de OZ1LAV OZ1LAV pse k\n0123456789 /?.,-:;()\n";
    static psk31_txc_t tx;
    psk31_txc_init(&tx, FS, TONE);
    CHECK(psk31_txc_push(&tx, text));
    psk31_txc_end(&tx);
    int n = 0, got_n;
    do {
        got_n = psk31_txc_fill(&tx, audio + n, 480, 94, on_tx, NULL);
        n += got_n;
    } while (got_n == 480);
    CHECK(strcmp(sent, text) == 0);

    float peak = 0, maxstep = 0;
    for (int i = 0; i < n; i++) {
        if (fabsf(audio[i]) > peak) peak = fabsf(audio[i]);
        if (i && fabsf(audio[i] - audio[i - 1]) > maxstep) maxstep = fabsf(audio[i] - audio[i - 1]);
    }
    printf("samples %d (%.1f s), peak %.3f, largest step %.3f\n", n, (double)n / FS, peak, maxstep);
    CHECK(peak <= 1.001f && peak > 0.99f);
    CHECK(maxstep < 0.21f);                 // a 1500 Hz sine at 48 kHz steps 0.196
    CHECK(fabsf(audio[0]) < 0.01f && fabsf(audio[n - 1]) < 0.01f);

    static psk31_t rx;
    CHECK(psk31_init(&rx, FS, TONE));
    static float zero[480];
    for (int i = 0; i < n; i += 480)
        psk31_feed(&rx, audio + i, zero, n - i < 480 ? n - i : 480, on_rx, NULL);
    got[ngot] = 0;
    CHECK(strstr(got, text) != NULL);
    printf("decoded: %s", got);

    // Spectrum of a long idle (all reversals: the widest signal PSK31 makes).
    psk31_txc_init(&tx, FS, TONE);
    psk31_txc_push(&tx, "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");
    psk31_txc_end(&tx);
    n = psk31_txc_fill(&tx, audio, FS * 4, 94, NULL, NULL);
    double ref = -1e9, far = -1e9;
    for (double f = TONE - 25; f <= TONE + 25; f += 0.25)
        if (level(audio, n, f) > ref) ref = level(audio, n, f);
    for (double off = 100; off <= 600; off += 2.5) {
        double a = level(audio, n, TONE + off), b = level(audio, n, TONE - off);
        if (a > far) far = a;
        if (b > far) far = b;
    }
    printf("strongest beyond +/-100 Hz: %.1f dB under the peak\n", ref - far);
    CHECK(ref - far > 35);

    // End by idle, and a full queue is refused whole.
    psk31_txc_init(&tx, FS, TONE);
    n = psk31_txc_fill(&tx, audio, FS * 20, 94, NULL, NULL);
    printf("empty over: %.2f s\n", (double)n / FS);
    CHECK(n == (PSK31_TXC_PREAMBLE + 94 + PSK31_TXC_POSTAMBLE + 1) * 1536);
    static char big[600];
    memset(big, 'a', sizeof big - 1);
    CHECK(!psk31_txc_push(&tx, big) && psk31_txc_queued(&tx) == 0);

    // F37: PSK63. TX at twice the symbol rate, decoded by the 62.5 Bd receiver.
    // Also at 6 dB-ish noise and a 3 Hz tuning error, and the PSK31 receiver
    // must NOT decode it.
    {
        const char *t63 = "CQ CQ de OZ1LAV pse k\n";
        psk31_txc_init(&tx, FS, TONE);
        psk31_txc_set_fast(&tx, true, FS, TONE);
        CHECK(psk31_txc_push(&tx, t63));
        psk31_txc_end(&tx);
        n = 0;
        do { got_n = psk31_txc_fill(&tx, audio + n, 480, 94, NULL, NULL); n += got_n; } while (got_n == 480);
        CHECK(n % 768 == 0);                  // whole symbols, 768 samples each
        printf("PSK63 over: %.2f s\n", (double)n / FS);
        static psk31_t r63;
        for (int pass = 0; pass < 3; pass++) {
            ngot = 0; memset(got, 0, sizeof got);
            float off = pass == 1 ? 3.0f : 0.0f;
            CHECK(psk31_init_baud(&r63, FS, TONE + off, PSK63_BAUD));
            srand(7);
            for (int i = 0; i < n; i += 480) {
                float x[480];
                int m = n - i < 480 ? n - i : 480;
                for (int k = 0; k < m; k++) {
                    float nz = pass == 2 ? ((rand() / (float)RAND_MAX) - 0.5f) * 2.0f * 0.9f : 0.0f;
                    x[k] = audio[i + k] + nz;
                }
                psk31_feed(&r63, x, zero, m, on_rx, NULL);
            }
            printf("PSK63 pass %d: %s", pass, got);
            if (pass < 2) CHECK(strstr(got, t63) != NULL);
            else CHECK(strstr(got, "OZ1LAV") != NULL);
        }
        CHECK(!psk31_init_baud(&r63, 6001, TONE, PSK63_BAUD));
        // A 31.25 Bd receiver on the 62.5 Bd signal must not print the text.
        ngot = 0; memset(got, 0, sizeof got);
        CHECK(psk31_init(&rx, FS, TONE));
        for (int i = 0; i < n; i += 480)
            psk31_feed(&rx, audio + i, zero, n - i < 480 ? n - i : 480, on_rx, NULL);
        CHECK(strstr(got, "OZ1LAV") == NULL);
    }

    printf("%s\n", fails ? "FAILED" : "OK");
    return fails != 0;
}
