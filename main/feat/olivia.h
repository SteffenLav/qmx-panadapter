// F07/F08: Olivia MFSK, receive and transmit. Pure C, no ESP-IDF. Host test:
// test/olivia_harness.c.
//
// The mode is Pawel Jalocha's (SP9VRC). The block code, scrambler, interleave
// and tone mapping follow fldigi's jalocha/pj_mfsk.h (GPL-3.0-or-later); the
// code here is written for this firmware.
//
// A block is 64 symbols and carries log2(tones) characters of 7 bits. Each
// character is one of 128 Walsh functions, scrambled and spread over the bits
// of the 64 tones. Tone spacing = baud = bandwidth / tones.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OLIVIA_SYMS      64           // symbols per block
#define OLIVIA_MAX_BITS  6            // 64 tones
#define OLIVIA_RX_RATE   2000         // rate the receiver works at
#define OLIVIA_TSTEPS    4            // timing hypotheses per symbol
#define OLIVIA_FOFF      8            // frequency search, +/- half tones
#define OLIVIA_NOFF      (2 * OLIVIA_FOFF + 1)
#define OLIVIA_MAX_FFT   256
#define OLIVIA_MAX_TAPS  384

typedef struct { uint16_t tones, bw; } olivia_mode_t;

// The modes offered: bandwidth 125..1000 Hz.
extern const olivia_mode_t olivia_modes[];
extern const int olivia_nmodes;
bool olivia_mode_ok(int tones, int bw);

typedef void (*olivia_char_cb_t)(char c, void *user);

// About 130 KB: put it in PSRAM.
typedef struct {
    int   tones, bits, sym_len;       // sym_len: samples per symbol at RX_RATE
    int   decim, ntaps, renorm;
    float fs, centre_hz;
    float osc_re, osc_im, step_re, step_im;
    float taps[OLIVIA_MAX_TAPS];
    float dl_re[OLIVIA_MAX_TAPS], dl_im[OLIVIA_MAX_TAPS];
    int   dl_pos, dec_n;
    float win_re[OLIVIA_MAX_FFT], win_im[OLIVIA_MAX_FFT];  // last 2 symbols, ring
    int   win_pos, fill, tstep;
    float window[OLIVIA_MAX_FFT];
    float fft_re[OLIVIA_MAX_FFT], fft_im[OLIVIA_MAX_FFT];  // not on the task stack
    uint32_t nsym, last_block;
    float soft[OLIVIA_TSTEPS][OLIVIA_NOFF][OLIVIA_SYMS][OLIVIA_MAX_BITS];
    float score[OLIVIA_SYMS][OLIVIA_TSTEPS][OLIVIA_NOFF];
    float best;                       // score of the sync in use
    int   best_off;                   // its frequency offset, half tones
    bool  open;                       // a block passed the squelch
    bool  no_squelch;                 // set after init
} olivia_rx_t;

// Input is complex baseband at fs_hz (a multiple of 2000: 6000, 8000, 12000,
// 48000), signal centred on centre_hz. Real audio can be fed as (x, 0).
bool  olivia_rx_init(olivia_rx_t *r, int fs_hz, float centre_hz, int tones, int bw);
void  olivia_rx_feed(olivia_rx_t *r, const float *re, const float *im, int n,
                     olivia_char_cb_t cb, void *user);
float olivia_rx_offset_hz(const olivia_rx_t *r);

#define OLIVIA_TX_CAP 512

typedef struct {
    char  q[OLIVIA_TX_CAP];
    int   head, len;
    bool  end;                        // end once the queue is empty
    int   tones, bits, bw, rate;
    float centre_hz;
    int   sym_len;                    // output samples per symbol
    int   tone_len;                   // output samples per start/stop tone
    int   state, step, n, idle;
    uint8_t block[OLIVIA_SYMS];       // tone numbers
    int   sym;                        // next symbol of the block
    bool  have_block;
    // the two overlapping symbols: [0] ending, [1] beginning
    float amp[2], ph_re[2], ph_im[2], st_re[2], st_im[2];
    float tph;                        // start/stop tone phase
    uint32_t rnd;
} olivia_tx_t;

void olivia_tx_init(olivia_tx_t *t, int rate_hz, float centre_hz, int tones, int bw);
// Rate and tone once the device is open; keeps the queue. Before any fill.
void olivia_tx_set_audio(olivia_tx_t *t, int rate_hz, float centre_hz);
bool olivia_tx_push(olivia_tx_t *t, const char *text);   // all or nothing
void olivia_tx_end(olivia_tx_t *t);
int  olivia_tx_queued(const olivia_tx_t *t);
int  olivia_tx_cancel(olivia_tx_t *t);
// Writes up to n samples (peak 1.0). Fewer than n = the over is complete.
// idle_max: empty blocks sent before the over ends by itself. cb gets each
// character when its block starts.
int  olivia_tx_fill(olivia_tx_t *t, float *out, int n, int idle_max,
                    olivia_char_cb_t cb, void *user);
