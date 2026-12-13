// F09: SITOR-B / NAVTEX receiver. Pure C, no ESP-IDF. Host test:
// test/navtex_harness.c.
//
// 100 baud FSK, 170 Hz shift, CCIR 476 (7 bits, always four ones). Each
// character is sent twice, the repeat five character places later (ITU-R
// M.476 mode B). Input is complex baseband at fs_hz with the middle of the two
// tones at centre_hz; the higher tone is a one. Tone polarity and character
// framing are found from the signal, so an inverted signal also decodes.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define NAVTEX_MAX_FS   48000
#define NAVTEX_WIN      (NAVTEX_MAX_FS / 100)   // one bit of samples
#define NAVTEX_HIST     256                     // soft bits kept

// '\n', a printable character, or '*' for one that was lost in both copies.
typedef void (*navtex_char_cb_t)(char c, void *user);

typedef struct {
    float  fs, step_re, step_im, osc_re, osc_im;   // mix centre to 0
    float  d_re, d_im, t_re, t_im;                 // the 85 Hz rotator
    int    len, pos, renorm;
    float  mre[NAVTEX_WIN], mim[NAVTEX_WIN], sre[NAVTEX_WIN], sim[NAVTEX_WIN];
    float  sum_mre, sum_mim, sum_sre, sum_sim;
    float  phase, last_soft;
    float  hist[NAVTEX_HIST];
    uint32_t nbits;
    bool   synced, inverted, figures;
    int    offset;                 // nbits % 7 at which a character ends
    int    parity;                 // which of the two character places is DX
    int    bad;                    // score of recent characters
} navtex_t;

bool navtex_init(navtex_t *n, int fs_hz, float centre_hz);
void navtex_feed(navtex_t *n, const float *re, const float *im, int len,
                 navtex_char_cb_t cb, void *user);
