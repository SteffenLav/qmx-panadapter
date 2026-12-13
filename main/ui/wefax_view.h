// F10: the WeFax panel. It covers the RTTY page's container while the page runs
// as WeFax. LVGL task only.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// Show or hide. Showing tunes the chosen station; hiding puts the dial back.
void wefax_view_set(lv_obj_t *parent, int w, int h, bool on);
