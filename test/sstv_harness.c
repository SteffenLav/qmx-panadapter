// gcc -O2 -Wall -Imain/feat test/sstv_harness.c main/feat/sstv.c main/feat/sstv_enc.c -lm
// Sends a generated picture in each mode (VIS header, lines, sync) with noise,
// a tuning error and a clock error, and compares the decoded picture.
// The encoder is written here from the published timings; it is not a second
// program.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sstv.h"
#include "sstv_enc.h"

#define FS 6000.0
#define CENTRE 400.0
#define PI 3.14159265358979

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

static sstv_t s;
static uint8_t got[SSTV_H][SSTV_W * 3];
static int got_lines, started, done;
static void on_line(int y, const uint8_t *rgb, void *u) { (void)u; if (y < SSTV_H) { memcpy(got[y], rgb, SSTV_W * 3); got_lines++; } }
static void on_ev(int m, void *u) { (void)u; if (m >= 0) started = m + 1; else done = 1; }

static double phase, noise_sd, tune_err, tx_t, clk;
static long tx_n;

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * PI * v);
}

// Send audio frequency hz for ms milliseconds of the sender's clock.
static long skip;
static double amp = 1.0;
// Faults in the picture: audio lost, the signal stops, or fades down.
static int gap_line = -1, cut_line = -1, fade_line = -1;
static double fade_step = 0;

static void tone(double hz, double ms)
{
    tx_t += ms / 1000.0 * (1.0 + clk);
    for (; tx_n < (long)(tx_t * FS); tx_n++) {
        phase += 2 * PI * (CENTRE + hz - 1900.0 + tune_err) / FS;
        float re = (float)(amp * cos(phase) + noise_sd * gauss());
        float im = (float)(amp * sin(phase) + noise_sd * gauss());
        if (skip > 0) { skip--; continue; }     // joined late
        sstv_feed(&s, &re, &im, 1, on_line, on_ev, 0);
    }
}

// The picture: colour bars that change every 40 pixels and 64 lines.
static void colour(int x, int y, int rgb[3])
{
    int k = (x / 40 + y / 64) % 8;
    rgb[0] = k & 1 ? 230 : 30;
    rgb[1] = k & 2 ? 230 : 30;
    rgb[2] = k & 4 ? 230 : 30;
}

static void scan_tx(const int *v, double ms)
{
    for (int x = 0; x < SSTV_W; x++) tone(1500 + v[x] * 800.0 / 255.0, ms / SSTV_W);
}

static void vis_tx(int code)
{
    tone(1900, 300); tone(1200, 10); tone(1900, 300); tone(1200, 30);
    int ones = 0;
    for (int i = 0; i < 7; i++) { int b = code >> i & 1; ones += b; tone(b ? 1100 : 1300, 30); }
    tone(ones & 1 ? 1100 : 1300, 30);
    tone(1200, 30);
}

static void picture_tx(int mode)
{
    const sstv_modedef_t *m = &sstv_modes[mode];
    vis_tx(m->vis);
    if (mode == SSTV_S1 || mode == SSTV_S2) tone(1200, 9);
    for (int y = 0; y < m->lines; y++) {
        if (y == cut_line) return;
        if (y == gap_line) skip = (long)(FS * 0.010);
        if (fade_line >= 0 && y >= fade_line) amp = amp - fade_step > 0.25 ? amp - fade_step : 0.25;
        int r[SSTV_W], g[SSTV_W], b[SSTV_W], yy[SSTV_W], c[SSTV_W];
        for (int x = 0; x < SSTV_W; x++) {
            int v[3];
            colour(x, y, v);
            r[x] = v[0]; g[x] = v[1]; b[x] = v[2];
            double Y = 0.299 * v[0] + 0.587 * v[1] + 0.114 * v[2];
            yy[x] = (int)(Y + 0.5);
            double cv = y & 1 ? 128 + (v[2] - Y) / 1.772 : 128 + (v[0] - Y) / 1.402;
            c[x] = (int)(cv + 0.5);
        }
        if (mode == SSTV_M1 || mode == SSTV_M2) {
            tone(1200, 4.862); tone(1500, 0.572);
            scan_tx(g, m->scan_ms); tone(1500, 0.572);
            scan_tx(b, m->scan_ms); tone(1500, 0.572);
            scan_tx(r, m->scan_ms); tone(1500, 0.572);
        } else if (mode == SSTV_S1 || mode == SSTV_S2) {
            tone(1500, 1.5); scan_tx(g, m->scan_ms);
            tone(1500, 1.5); scan_tx(b, m->scan_ms);
            tone(1200, 9); tone(1500, 1.5); scan_tx(r, m->scan_ms);
        } else {
            tone(1200, 9); tone(1500, 3); scan_tx(yy, 88);
            tone(y & 1 ? 2300 : 1500, 4.5); tone(1900, 1.5); scan_tx(c, 44);
        }
    }
    tone(1900, 100);
}

// A picture joined mid-way, without its header: colours, and that it ends.
static void run_manual(int mode, double nsd)
{
    const sstv_modedef_t *m = &sstv_modes[mode];
    CHECK(sstv_init(&s, (int)FS, (float)CENTRE));
    memset(got, 0, sizeof got);
    got_lines = started = done = 0;
    phase = tx_t = 0;
    tx_n = 0;
    noise_sd = nsd;
    tune_err = 40;
    clk = 100e-6;
    sstv_manual(&s, mode);
    skip = (long)(FS * (0.9 + 70.37 * m->line_ms / 1000.0));
    picture_tx(mode);
    for (long i = 0; i < (long)(FS * 30); i++) {        // the sender stops
        float re = (float)(nsd * gauss()), im = (float)(nsd * gauss());
        sstv_feed(&s, &re, &im, 1, on_line, on_ev, 0);
    }
    // the rows are the sent ones from some line on: find which
    double best = 1e9;
    int at = 0;
    for (int k = 0; k < m->lines - 100; k++) {
        double sum = 0;
        long n = 0;
        for (int y = 2; y < 100; y++) {
            if ((y + k) % 64 < 2 || (y + k) % 64 > 61) continue;
            for (int x = 0; x < SSTV_W; x++) {
                if (x % 40 < 6 || x % 40 > 33) continue;
                int v[3];
                colour(x, y + k, v);
                for (int c = 0; c < 3; c++, n++) sum += abs(got[y][3 * x + c] - v[c]);
            }
        }
        if (sum / n < best) { best = sum / n; at = k; }
    }
    printf("%-10s manual, noise %.2f: started %d at line %d, lines %d, done %d, off %+.0f, error %.1f\n",
           m->name, nsd, started - 1, at, got_lines, done, s.off_hz, best);
    CHECK(started == mode + 1);
    CHECK(done);
    CHECK(got_lines > 150);
    CHECK(best < (nsd > 0.05 ? 45 : 14));
    // the kept lines end where the sender did
    printf("           kept %d of %d sent\n", s.keep, m->lines - at);
    CHECK(s.keep >= m->lines - at - 6 && s.keep <= m->lines - at + 2);
}

// Mean absolute error over the inside of the colour blocks.
static double error(int lines)
{
    double sum = 0;
    long n = 0;
    for (int y = 4; y < lines; y++) {
        if (y % 64 < 2 || y % 64 > 61) continue;
        for (int x = 0; x < SSTV_W; x++) {
            if (x % 40 < 6 || x % 40 > 33) continue;
            int v[3];
            colour(x, y, v);
            for (int c = 0; c < 3; c++, n++) sum += abs(got[y][3 * x + c] - v[c]);
        }
    }
    return sum / n;
}

static void run(int mode, double nsd, double off, double ppm)
{
    CHECK(sstv_init(&s, (int)FS, (float)CENTRE));
    memset(got, 0, sizeof got);
    got_lines = started = done = 0;
    phase = tx_t = 0;
    tx_n = 0;
    noise_sd = nsd;
    tune_err = off;
    clk = ppm * 1e-6;
    tone(1900, 200);
    picture_tx(mode);
    double e = error(sstv_modes[mode].lines);
    printf("%-10s noise %.2f off %+4.0f Hz clock %+4.0f ppm: started %d, lines %d, done %d, error %.1f\n",
           sstv_modes[mode].name, nsd, off, ppm, started - 1, got_lines, done, e);
    CHECK(started == mode + 1);
    CHECK(done);
    CHECK(got_lines == sstv_modes[mode].lines);
    CHECK(e < (nsd > 0.05 ? 25 : 12));
}

// 10 ms of audio lost in line 70: the lines after it must be right again.
static void run_gap(int mode)
{
    gap_line = 70;
    CHECK(sstv_init(&s, (int)FS, (float)CENTRE));
    memset(got, 0, sizeof got);
    got_lines = started = done = 0;
    phase = tx_t = 0; tx_n = 0; noise_sd = 0.05; tune_err = 0; clk = 0;
    tone(1900, 200);
    picture_tx(mode);
    double sum = 0; long n = 0;
    for (int y = 80; y < sstv_modes[mode].lines; y++) {
        if (y % 64 < 2 || y % 64 > 61) continue;
        for (int x = 0; x < SSTV_W; x++) {
            if (x % 40 < 6 || x % 40 > 33) continue;
            int v[3];
            colour(x, y, v);
            for (int c = 0; c < 3; c++, n++) sum += abs(got[y][3 * x + c] - v[c]);
        }
    }
    printf("%-10s 10 ms lost at line 70: error after %.1f\n", sstv_modes[mode].name, sum / n);
    CHECK(sum / n < 20);
    gap_line = -1;
}

// The sender stops in line 130 and noise follows: the picture ends there.
static void run_cut(int mode, double nsd)
{
    cut_line = 130;
    CHECK(sstv_init(&s, (int)FS, (float)CENTRE));
    memset(got, 0, sizeof got);
    got_lines = started = done = 0;
    phase = tx_t = 0; tx_n = 0; noise_sd = nsd; tune_err = 0; clk = 0;
    tone(1900, 200);
    picture_tx(mode);
    long i = 0;
    for (; i < (long)(FS * 20) && !done; i++) {
        float re = (float)(nsd * gauss()), im = (float)(nsd * gauss());
        sstv_feed(&s, &re, &im, 1, on_line, on_ev, 0);
    }
    printf("%-10s cut at line 130, noise %.2f: ended after %.1f s, kept %d\n",
           sstv_modes[mode].name, nsd, i / FS, s.keep);
    CHECK(done && s.cut);
    CHECK(i < (long)(FS * 5));
    CHECK(s.keep >= 126 && s.keep <= 134);
    cut_line = -1;
}

// A fade to -12 dB, slow or at once, is not the end of a picture.
static void run_fade(int mode, double step)
{
    fade_line = 70; fade_step = step;
    CHECK(sstv_init(&s, (int)FS, (float)CENTRE));
    memset(got, 0, sizeof got);
    got_lines = started = done = 0;
    phase = tx_t = 0; tx_n = 0; noise_sd = 0.05; tune_err = 0; clk = 0;
    tone(1900, 200);
    picture_tx(mode);
    printf("%-10s fade, step %.3f: lines %d, done %d, cut %d\n",
           sstv_modes[mode].name, step, got_lines, done, s.cut);
    CHECK(done && !s.cut);
    CHECK(got_lines == sstv_modes[mode].lines);
    fade_line = -1; amp = 1.0;
}

// The transmit encoder and card, into the same decoder, as real audio. With a
// file name the card is written there (PPM).
static uint8_t card[SSTV_W * SSTV_H * 3];

static void run_enc(int mode, const char *ppm)
{
    static sstv_enc_t e;
    const int lines = sstv_modes[mode].lines;
    sstv_card_draw(card, lines, "OZ1LAV", "JO65CJ");
    if (ppm) {
        FILE *f = fopen(ppm, "wb");
        fprintf(f, "P6 %d %d 255\n", SSTV_W, lines);
        fwrite(card, 3, (size_t)SSTV_W * lines, f);
        fclose(f);
    }
    CHECK(sstv_init(&s, (int)FS, 1900.0f));
    memset(got, 0, sizeof got);
    got_lines = started = done = 0;
    sstv_enc_init(&e, mode, card, (float)FS);
    float buf[60];
    long total = 0;
    int k;
    do {
        k = sstv_enc_fill(&e, buf, 60);
        sstv_feed(&s, buf, NULL, k, on_line, on_ev, 0);
        total += k;
    } while (k == 60);
    double sum = 0;
    for (int i = 0; i < SSTV_W * lines * 3; i++) sum += abs(((uint8_t *)got)[i] - card[i]);
    sum /= SSTV_W * lines * 3;
    printf("card %-10s %.1f s: lines %d, done %d, mean error %.1f\n",
           sstv_modes[mode].name, total / FS, got_lines, done, sum);
    CHECK(started == mode + 1);
    CHECK(done);
    CHECK(sum < 15);
}

int main(int argc, char **argv)
{
    for (int m = 0; m < SSTV_NMODES; m++) {
        run(m, 0.0, 0, 0);
        run(m, 0.2, 80, 200);
        run(m, 0.2, -80, -200);
    }
    for (int m = 0; m < SSTV_NMODES; m++) run_enc(m, m == SSTV_M1 && argc > 1 ? argv[1] : NULL);
    run_manual(SSTV_M1, 0.05);
    run_manual(SSTV_S1, 0.05);
    run_manual(SSTV_R36, 0.05);
    run_manual(SSTV_M2, 0.05);
    run_manual(SSTV_S2, 0.05);
    run_manual(SSTV_M1, 0.4);
    run_manual(SSTV_S1, 0.4);
    run_manual(SSTV_R36, 0.4);
    // noise alone starts nothing, and a manual search in it finds nothing
    for (int m = 0; m < SSTV_NMODES; m++) {
        CHECK(sstv_init(&s, (int)FS, (float)CENTRE));
        sstv_manual(&s, m);
        started = 0;
        for (long i = 0; i < (long)FS * 600; i++) {
            float re = (float)gauss(), im = (float)gauss();
            sstv_feed(&s, &re, &im, 1, on_line, on_ev, 0);
        }
        if (started) printf("false start in noise: %s\n", sstv_modes[m].name);
        CHECK(!started);
    }
    CHECK(sstv_init(&s, (int)FS, (float)CENTRE));
    started = 0;
    for (long i = 0; i < (long)FS * 60; i++) {
        float re = (float)gauss(), im = (float)gauss();
        sstv_feed(&s, &re, &im, 1, on_line, on_ev, 0);
    }
    CHECK(!started);
    for (int m = 0; m < SSTV_NMODES; m++) {
        run_gap(m);
        run_cut(m, 0.05);
        run_cut(m, 0.3);
        run_fade(m, 0.005);
        run_fade(m, 1.0);
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
