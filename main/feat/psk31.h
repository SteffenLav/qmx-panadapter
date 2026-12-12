// F06: PSK31 (BPSK31) receiver. Pure C, no ESP-IDF. Host test:
// test/psk31_harness.c.
//
// Input is complex baseband at fs_hz; the signal sits at centre_hz. Real audio
// can be fed as (x, 0). fs_hz must be a multiple of 500 (6000, 8000, 12000,
// 48000).
//
// Chain: mix to DC -> average down to 16 samples per symbol -> Hann matched
// filter over two symbols -> symbol clock from the envelope peak ->
// differential phase -> Varicode. AFC and squelch work from the phase of the
// squared symbol difference, which is 0 for both bit values.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PSK31_BAUD 31.25f
#define PSK31_SPS  16                 // samples per symbol after decimation
#define PSK31_TAPS (2 * PSK31_SPS)

typedef struct {
    // set by psk31_init
    int   decim;
    float fs, centre_hz;
    float taps[PSK31_TAPS];
    // mixer
    float osc_re, osc_im, step_re, step_im;
    int   renorm;
    // decimator
    float acc_re, acc_im;
    int   acc_n;
    // matched filter
    float hist_re[PSK31_TAPS], hist_im[PSK31_TAPS];
    int   hist_pos;
    // symbol clock
    float env[PSK31_SPS];
    int   phase;
    bool  walked;
    // detector
    float prev_re, prev_im;
    float q_re, q_im;
    float quality;                    // 0..1, smoothed; noise is near 0
    float afc_hz;                     // correction applied to centre_hz
    bool  open;
    bool  no_afc, no_squelch;         // set after init
    float sig_pow, noise_pow;         // smoothed, for psk31_level_db
    // varicode
    uint32_t bits;
} psk31_t;

typedef void (*psk31_char_cb_t)(char c, void *user);

// Signal power over the noise 94 Hz to the sides, dB. For a level bar.
float psk31_level_db(const psk31_t *p);

bool psk31_init(psk31_t *p, int fs_hz, float centre_hz);
void psk31_feed(psk31_t *p, const float *re, const float *im, int n,
                psk31_char_cb_t cb, void *user);
