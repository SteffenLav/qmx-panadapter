// F10/F11: a full-page grid of picture thumbnails, three to a line, with the
// file name under each. LVGL task only.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#define PIC_THUMB_W 320
#define PIC_THUMB_H 256
#define PIC_GALLERY_MAX 36          // each thumbnail holds 160 KB of PSRAM

// Draws one thumbnail into buf (PIC_THUMB_W x PIC_THUMB_H, RGB565, black).
typedef bool (*pic_thumb_fn)(const char *name, uint16_t *buf);

// names must stay valid while the gallery is open. picked(i) is called after
// the gallery has closed itself; closed() when the Close button is used.
void pic_gallery_open(lv_obj_t *parent, int w, int h, const char *title,
                      char (*names)[40], int n, pic_thumb_fn thumb,
                      void (*picked)(int i), void (*closed)(void));
void pic_gallery_close(void);
