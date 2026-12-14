// F11: the SSTV variant of the RTTY page. Receive only. Its own NVS namespace.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The feature setting. Default on (operator 2026-12-14); a stored "off" stays off.
bool sstv_mode_enabled(void);
void sstv_mode_set_enabled(bool on);

// True while the RTTY page runs as SSTV (enabled AND last picked in the drawer).
bool sstv_mode_active(void);
void sstv_mode_select(bool sstv);

// The usual SSTV frequencies (dial). LSB below 10 MHz.
extern const uint32_t sstv_freqs[];
extern const int sstv_nfreqs;

bool     sstv_mode_freq_ok(int i);          // the radio has that band
int      sstv_mode_freq(void);              // the one last picked
void     sstv_mode_set_freq(int i);
uint32_t sstv_mode_dial_hz(void);
int      sstv_mode_tx(void);                // transmit mode: 0..2
void     sstv_mode_set_tx(int i);
uint32_t sstv_mode_band_dial_hz(uint32_t band_hz);   // 0 if the band has none

/* The mix of the decoder's front end: the middle of the video, audio 1900 Hz,
 * lands at 0. Negative on LSB, where sstv_rx mirrors the input. */
#define SSTV_AUDIO_HZ 1900
static inline int sstv_mode_nco_hz(uint32_t dial_hz)
{
    return dial_hz && dial_hz < 10000000 ? -SSTV_AUDIO_HZ : SSTV_AUDIO_HZ;
}
