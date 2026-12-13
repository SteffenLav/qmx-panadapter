// F11: SSTV transmit, the pure part: the audio of one picture, and the card
// that is sent. Host test: test/sstv_harness.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sstv.h"

#define SSTV_ENC_LEAD_MS 1500     // plain 1900 Hz before the header

typedef struct {
    const uint8_t *rgb;           // SSTV_W * lines pixels, 3 bytes each
    int    mode, lines;
    float  rate;
    int    head, line, part, x;   // where the next tone comes from
    double t, end;                // ms: time of the next sample, end of the tone
    float  hz, phase;
    bool   done;
} sstv_enc_t;

void sstv_enc_init(sstv_enc_t *e, int mode, const uint8_t *rgb, float rate);
void sstv_enc_set_rate(sstv_enc_t *e, float rate);   // before the first fill
// Up to n samples in -1..1; fewer than n: the picture is complete.
int  sstv_enc_fill(sstv_enc_t *e, float *out, int n);

// "CQ SSTV", the callsign and the locator on colour bars and a grey ramp.
// A black strip along the bottom with the callsign, on a picture to be sent.
void sstv_card_stamp(uint8_t *rgb, int lines, const char *call);
void sstv_card_draw(uint8_t *rgb, int lines, const char *call, const char *grid);
