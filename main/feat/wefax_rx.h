// F10: the picture WeFax receive builds, between the audio task (which decodes)
// and the screen. One row is the average of two decoded lines.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "wefax.h"

#define WEFAX_ROWS 616            // about 10 minutes at 120 lines per minute

// Audio task only. centre_hz is the subcarrier in the I/Q given.
void wefax_rx_feed(const float *re, const float *im, int n, float fs_hz, float centre_hz);

// Any task.
void wefax_rx_service(void);             // logs; never from the audio task
void wefax_rx_new(void);                 // clear the picture
void wefax_rx_shift(int px);             // move the left edge, rows already there too
void wefax_rx_slant(int ppm_step);       // change the line clock; rows there are re-sheared
// Once per chart: the clock error measured from its phasing lines, ppm to hand
// to wefax_rx_slant(); 0 if there is none.
int  wefax_rx_take_auto_slant(void);
int  wefax_rx_rows(void);                // rows ready
uint32_t wefax_rx_gen(void);             // changes when rows already drawn changed
const uint8_t *wefax_rx_row(int y);      // WEFAX_W grey values, or NULL
float wefax_rx_level(void);              // 0..1, for the signal bar
bool wefax_rx_receiving(void);           // between a start and a stop tone
bool wefax_rx_take_save(void);           // true once: a picture ended, save it

// BMP on the card. Call from a task with an internal stack.
bool wefax_rx_save(char *name, size_t len);
int  wefax_rx_list(char names[][40], int max);                     // newest first
bool wefax_rx_load(const char *name, uint8_t *pix, int *rows);    // WEFAX_W * WEFAX_ROWS
