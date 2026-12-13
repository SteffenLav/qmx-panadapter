// F10: HF weather fax receiver (IOC 576). Pure C, no ESP-IDF. Host test:
// test/wefax_harness.c.
//
// Input is complex baseband at fs_hz; the subcarrier (1900 Hz audio) sits at
// centre_hz. Black is centre - 400 Hz, white is centre + 400 Hz.
//
// Chain: mix to DC -> low-pass -> FM discriminator -> pixel average by position
// in the line. A line is delivered when the position wraps. Start tone (black
// and white at 300 Hz) and stop tone (450 Hz) are found in the video. In the
// 40 s after a start tone, phasing lines (one short pulse per line) set the
// left edge; how fast the pulse drifts gives the clock error (slant_ppm,
// WEFAX_EV_SLANT). Without a start tone the picture runs free; wefax_shift() moves it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define WEFAX_W        905      // half of 1810 = pi * 576
#define WEFAX_DEV_HZ   400.0f
#define WEFAX_TAPS     31
#define WEFAX_PH_MAX   80       // phasing pulses kept for the slant fit

typedef enum { WEFAX_EV_START, WEFAX_EV_PHASED, WEFAX_EV_STOP, WEFAX_EV_SLANT } wefax_event_t;

typedef void (*wefax_line_cb_t)(const uint8_t line[WEFAX_W], void *user);
typedef void (*wefax_event_cb_t)(wefax_event_t ev, void *user);

typedef struct {
    float  fs, centre_hz;
    int    lpm;
    float  osc_re, osc_im, step_re, step_im;
    int    renorm;
    float  taps[WEFAX_TAPS];
    float  hist_re[2 * WEFAX_TAPS], hist_im[2 * WEFAX_TAPS];
    int    hist_pos;
    float  prev_re, prev_im;
    // line position, 0..1
    double pos, step;
    float  sum;
    int    cnt, px;
    uint8_t line[WEFAX_W];
    // tone detector, blocks of 0.25 s on the video
    int    blk_n, blk_len;
    float  k300, k450;
    float  g3_1, g3_2, g4_1, g4_2, v_sum, v_sq;
    int    run_start, run_stop;
    bool   started, stopped;
    int    phasing_lines;          // lines left in which phasing may align
    // slant fit: pulse position (shifts added back) against line number
    float  ph_u[WEFAX_PH_MAX], ph_x[WEFAX_PH_MAX];
    int    ph_n, ph_line, ph_miss, ph_acc;
    bool   ph_skip;                // the line after a shift is partly old
    float  slant_ppm;              // add this to the clock correction
} wefax_t;

bool wefax_init(wefax_t *w, int fs_hz, float centre_hz, int lpm);
void wefax_feed(wefax_t *w, const float *re, const float *im, int n,
                wefax_line_cb_t line_cb, wefax_event_cb_t ev_cb, void *user);

// Move the left edge: the picture moves px pixels to the left.
void wefax_shift(wefax_t *w, int px);
