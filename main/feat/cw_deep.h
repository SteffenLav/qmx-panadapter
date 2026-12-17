#pragma once
/* F05: DeepCW narrow model (int8, esp-dl) reading CW from audio. NOT WIRED INTO THE UI YET.
 * The model file is read from the SD card: /sdcard/qmx-panadapter/cw_int8.espdl
 * (copy of tools/models/cw_int8.espdl). It is not in the firmware image: esp-dl plus
 * the model do not fit the app slot, esp-dl alone does (docs/f05-cw-compare/README.md).
 * Input: audio at 3200 Hz with the CW tone at 800 Hz (+-12 Hz). */
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
bool   cw_deep_start(const char *path);      /* load model, allocate buffers (PSRAM) */
void   cw_deep_stop(void);
bool   cw_deep_running(void);
/* Push audio. Runs the model once per second of new audio once 2 s are in (blocks about
 * the model run time: call from a worker task). */
void   cw_deep_feed(const float *audio, size_t n);
/* Newly decoded text since the last call. Returns chars written. */
size_t cw_deep_take(char *out, size_t cap);
int    cw_deep_last_run_ms(void);
#ifdef __cplusplus
}
#endif
