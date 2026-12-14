// A finger that the web API can put on the glass, so every control on the
// screen can be reached and tested without someone standing at the Tab5.
//
// It sits where the real touch data is read, so both readers see it: LVGL's
// input device (buttons, lists, scrolling) and the raw two-finger poll in
// ui.c / spot_map_view.c (pan, pinch, wake from sleep).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_lcd_touch.h"

typedef struct { int16_t x0, y0, x1, y1; } vt_finger_t;  // screen px, 1280x720

// Call once, on the LVGL task, after the display is up.
void virtual_touch_init(esp_lcd_touch_handle_t tp);

// Fingers go down at (x0,y0), move to (x1,y1) over ms and lift. ms is held to
// 100..5000. false while a gesture is still running.
bool virtual_touch_start(const vt_finger_t *f, int fingers, int ms);

// Where the fingers are now: the count (0 = just lifted), or -1 when no
// gesture is running and the real panel should be read.
int virtual_touch_sample(int32_t x[2], int32_t y[2]);
