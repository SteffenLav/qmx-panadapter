#pragma once
/* F05: DeepCW narrow model (int8, esp-dl) reading CW from audio. NOT WIRED INTO THE UI YET.
 * The model (tools/models/cw_int8.espdl, 393 KB) is linked into the firmware image
 * (EMBED_FILES). It was first read from the SD card; that was dropped 2026-12-17
 * because many units have no card, and T241/T242/T244 made room for it.
 * Input: audio at 3200 Hz with the CW tone at 800 Hz (+-12 Hz). */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
bool   cw_deep_start(void);                  /* load the embedded model, allocate buffers (PSRAM) */
void   cw_deep_stop(void);
bool   cw_deep_running(void);
/* Push audio. Returns at once. A low-priority task runs the model once per second of new audio
 * once 2 s are in (a run takes about 0.7 s); a window that arrives while one runs is skipped. */
void   cw_deep_feed(const float *audio, size_t n);
/* From the radio: raw 48 kHz I/Q pairs; iq_hz = ui_get_if_offset_hz() (the dial). See cw_deep_iq.c. */
void   cw_deep_iq_feed(const int16_t *iq, int pairs, int iq_hz);
/* Record the 3200 Hz audio the model would see (works with the model stopped): start, poll active,
 * read back int16 samples. Max 120 s. */
bool   cw_deep_iq_rec_start(int seconds);
bool   cw_deep_iq_rec_active(void);
const int16_t *cw_deep_iq_rec_get(uint32_t *n);
/* End of stream: run one last window and release the text it holds. Blocks up to 20 s. */
void   cw_deep_flush(void);
/* Newly decoded text since the last call. Returns chars written. */
size_t cw_deep_take(char *out, size_t cap);
int    cw_deep_last_run_ms(void);
/* Test: last model input (800*3 int8) and output (400*42 int8) as the model saw them. */
bool   cw_deep_dump(signed char *in, signed char *out);
#ifdef __cplusplus
}
#endif
