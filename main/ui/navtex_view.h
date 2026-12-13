// F09: the NavTex part of the RTTY page: channel buttons, the last message
// and the message list. LVGL task only.
#pragma once
#include <stdbool.h>
#include "lvgl.h"

// pane: the left pane. page: the page container; the list covers
// (x, 0, w, h) of it.
void navtex_view_set(lv_obj_t *pane, lv_obj_t *page, int x, int w, int h, bool on);
