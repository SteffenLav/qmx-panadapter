#pragma once
/* F05: spectrogram front end of the DeepCW narrow model. Pure C, no ESP-IDF,
 * so test/cw_deep_fe_harness.c checks it against the model authors' Python.
 * Input: audio at 3200 Hz with the CW tone at 800 Hz. Output: frames x 3 floats,
 * the 787.5, 800 and 812.5 Hz bins, log1p(magnitude / noise level). */
#include <stddef.h>

#define CWD_RATE   3200
#define CWD_FFT    256
#define CWD_HOP    48
#define CWD_BINS   3
#define CWD_BIN0   63            /* 787.5 Hz / (3200 / 256) */

/* frames for n samples: 1 + n / hop (the signal is reflect-padded by fft/2 each side) */
static inline size_t cwd_frames(size_t n) { return 1 + n / CWD_HOP; }

/* out needs cwd_frames(n) * CWD_BINS floats; scratch is 2 * (n + CWD_FFT) floats are NOT needed
 * (the padding is read on the fly). Returns frames, or 0 when n < CWD_FFT. */
#ifdef __cplusplus
extern "C" {
#endif
size_t cwd_spectrogram(const float *audio, size_t n, float *out);
#ifdef __cplusplus
}
#endif
