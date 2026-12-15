// F07: PSK31 (BPSK31) transmit audio. Pure C, no ESP-IDF. Host test:
// test/psk31_tx_harness.c. The caller owns locking.
//
// Text goes in (psk31_txc_push), audio samples come out (psk31_txc_fill):
// reversals as preamble, Varicode with "00" after each character, reversals
// while the queue is empty, then a steady carrier as postamble. A bit 0 is a
// phase reversal. The envelope is a cosine across each reversal (G3PLX), so
// the carrier crosses zero at the point of the phase change.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PSK31_TXC_CAP        512
#define PSK31_TXC_PREAMBLE   64     // reversals, about 2 s
#define PSK31_TXC_POSTAMBLE  32     // steady carrier, about 1 s

typedef struct {
    char     q[PSK31_TXC_CAP];
    int      head, len;             // ring
    bool     end;                   // end once the queue is empty
    // current character
    const char *code;               // rest of its Varicode, or NULL
    int      zeros;                 // separator bits still to send
    int      pre, post, idle;
    int      phase;                 // 0 preamble, 1 data, 2 postamble, 3 ramp, 4 done
    // modulator
    bool     fast;                  // F37: PSK63, twice the symbol rate
    int      sps, n;                // samples per symbol, position in it
    float    prev, cur;             // envelope at both ends of the symbol
    float    osc_re, osc_im, step_re, step_im;
    int      renorm;
} psk31_txc_t;

typedef void (*psk31_txc_char_cb_t)(char c, void *user);

// rate_hz must be a multiple of 125 (8000, 48000...).
void psk31_txc_init(psk31_txc_t *c, int rate_hz, float tone_hz);
// F37: PSK63. Call after init and before the first fill.
void psk31_txc_set_fast(psk31_txc_t *c, bool fast, int rate_hz, float tone_hz);
// Rate and tone once the device is open; keeps the queue. Before any fill.
void psk31_txc_set_audio(psk31_txc_t *c, int rate_hz, float tone_hz);
int  psk31_txc_cancel(psk31_txc_t *c);      // drops the queue, returns how many

// All or nothing: false when it does not fit. A push clears a pending end.
// Characters outside ASCII are dropped.
bool psk31_txc_push(psk31_txc_t *c, const char *text);
void psk31_txc_end(psk31_txc_t *c);
int  psk31_txc_queued(const psk31_txc_t *c);

// Writes up to n samples (peak 1.0). Fewer than n = the over is complete.
// idle_max = reversals to send on an empty queue before ending. cb gets each
// character when its first bit is taken.
int  psk31_txc_fill(psk31_txc_t *c, float *out, int n, int idle_max,
                    psk31_txc_char_cb_t cb, void *user);
