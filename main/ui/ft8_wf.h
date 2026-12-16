#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

/* F34: two-cycle FT8 waterfall, 200-2800 Hz (FT8_TX_TONE_MIN/MAX_HZ). */
#define FT8_WF_ROWS     72
#define FT8_WF_COLS    283
#define FT8_WF_LEVEL_TX 255     // level of a row taken while we transmit
#define FT8_WF_ODD     0x01     // row flags
#define FT8_WF_EDGE    0x02     // first row of a new slot

/* The 288 x FT8_WF_ROWS canvas on the FT8 left pane. LVGL task only. */
void ft8_wf_create(lv_obj_t *parent, int x, int y);

/* The rows. Row numbers run for ever; valid ones are oldest..seq-1. Readable
 * from any task - a row overwritten during a read shows as one wrong line. */
uint32_t ft8_wf_seq(void);
uint32_t ft8_wf_oldest(void);
bool     ft8_wf_row(uint32_t seq, uint8_t *flags, uint8_t *levels);
uint16_t ft8_wf_colour(uint8_t level);     // RGB565

/* Occupied bandwidth of one signal, upward from its tone: the marker width. */
int  ft8_wf_signal_hz(void);
/* A translucent band with solid edges, so the signal under it stays visible. */
void ft8_wf_style_marker(lv_obj_t *m, uint32_t colour);
