// F11: the picture SSTV receive builds, between the audio task (which decodes)
// and the screen.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sstv.h"

// Audio task only. nco_hz is sstv_mode_nco_hz(): negative mirrors the input.
void sstv_rx_feed(const float *re, const float *im, int n, float fs_hz, int nco_hz);

// Any task.
void sstv_rx_service(void);              // logs; never from the audio task
void sstv_rx_new(void);                  // clear the picture, wait for a header
// Start without a header (mode: sstv_mode_id_t). Clear stops the search.
void sstv_rx_manual(int mode);
// The mode being searched for, or NULL.
const char *sstv_rx_hunting(void);
int  sstv_rx_rows(void);                 // picture lines ready
uint32_t sstv_rx_gen(void);              // changes when the picture was cleared
const uint16_t *sstv_rx_row(int y);      // SSTV_W pixels, RGB565, or NULL
float sstv_rx_level(void);               // 0..1, for the signal bar
const char *sstv_rx_mode(void);          // the mode of the picture, or NULL
bool sstv_rx_receiving(void);
bool sstv_rx_take_save(void);            // true once: a picture ended, save it

// BMP on the card. Call from a task with an internal stack.
bool sstv_rx_save(char *name, size_t len);
int  sstv_rx_list(char names[][40], int max);                  // newest first
bool sstv_rx_load(const char *name, uint16_t *pix, int *rows); // SSTV_W * SSTV_H
// Pictures that can be sent: "card", the uploads ("tx/..."), then the received.
int  sstv_rx_list_tx(char names[][40], int max);
// A name from a list above and nothing else (no other path gets through).
bool sstv_rx_name_ok(const char *name);
// Store an uploaded picture: a 320 x <=256 24-bit top-down BMP.
bool sstv_rx_store_tx(const uint8_t *bmp, size_t len, char *name, size_t name_len);
void sstv_rx_path(const char *name, char *path, size_t len);
