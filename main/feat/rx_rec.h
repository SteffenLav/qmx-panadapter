/* F17: RX recorder to the SD card.
 *
 * Records the same demodulated audio the speaker and the browser get (12 kHz
 * mono 16 bit, taken after mode filter, AGC and limiter) into a WAV file in
 * /sdcard/qmx-panadapter/rec/. It does not need the speaker and does not mute
 * it. rx_audio.c feeds samples through rx_rec_put(); a low-priority task owns
 * all card access, so a slow card write can never block the audio task.
 *
 * What a slow card does: the ring (10 s) fills, samples are dropped and
 * counted. status.dropped and status.max_write_ms are the P3 measurement. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define RX_REC_RATE_HZ 12000

typedef struct {
    bool     on;
    uint32_t seconds;        // recorded so far
    uint32_t bytes;          // audio bytes written
    uint32_t dropped;        // samples lost because the ring was full
    uint32_t max_write_ms;   // slowest single fwrite+fflush
    uint32_t max_fill;       // ring high-water mark, samples
    char     name[48];       // file name, no directory
} rx_rec_status_t;

bool rx_rec_start(void);               // false: no card, no memory, or already on
void rx_rec_stop(void);                // closes the file, fixes the WAV header
bool rx_rec_is_on(void);
void rx_rec_status(rx_rec_status_t *s);

// Called by the audio task with mono 12 kHz samples. Cheap when off.
void rx_rec_put(const int16_t *mono, int n);

// The 44-byte header of a 16-bit mono WAV; data_len 0 for a placeholder.
void rx_rec_wav_header(uint8_t h[44], uint32_t rate_hz, uint32_t data_len);
