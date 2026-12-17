#pragma once
/* F05: posterior stitcher and CTC decoder of the DeepCW narrow model - a port of
 * PosteriorStitcher / decode_ctc_greedy in e04/deepcw-engine (MIT),
 * examples/python/decode_morse.py. Pure C, host-tested by test/cw_deep_ctc_harness.c.
 *
 * Model output: 2 x hop = 96 samples per frame at 3200 Hz = 33.33 frames/s, 42 classes.
 * Use: every step, run the model on the audio from cwds_window_start() to the end, then
 * cwds_add_window() and cwds_take(). Text arrives about 2 s after the signal. */
#include <stdbool.h>
#include <stddef.h>

#define CWDS_CLASSES   42
#define CWDS_BLANK     41
#define CWDS_HOP       96          /* samples per output frame */
#define CWDS_ROWS      1024        /* frames kept: 30 s */

typedef struct {
    float *sums;                   /* CWDS_ROWS * CWDS_CLASSES */
    float *weights;                /* CWDS_ROWS */
    long  row_base, covered_end, frozen_end, committed_end;
    int   prev;                    /* 0 none, 1 char, 2 space */
    int   blank_frames;
    bool  has_text;
    bool  transcript;              /* any text returned so far */
} cwds_t;

#ifdef __cplusplus
extern "C" {
#endif
/* chars: the 42 symbols of the model, index = class. */
bool   cwds_init(cwds_t *s, float *sums, float *weights);
void   cwds_reset(cwds_t *s);
/* First sample of the next window, for an audio stream that has end_sample samples. */
long   cwds_window_start(const cwds_t *s, long end_sample);
/* logits: n_frames x CWDS_CLASSES, the model output for the window starting at start_frame. */
void   cwds_add_window(cwds_t *s, long start_frame, const float *logits, int n_frames, bool final);
/* Appends newly committed text to out (NUL terminated); returns the number of chars added. */
size_t cwds_take(cwds_t *s, bool final, char *out, size_t cap);
#ifdef __cplusplus
}
#endif
