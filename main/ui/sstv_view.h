// F11: the SSTV panel, drawn over the RTTY page.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// Show or hide it. Under the display lock.
void sstv_view_set(lv_obj_t *parent, int w, int h, bool on);
