// F01: the Tab5 control for the WSJT-X UDP target (same value as the web UI).
#pragma once
#include "lvgl.h"

void wsjtx_udp_modal_show(lv_obj_t *target_label);   // label repainted on save
void wsjtx_udp_modal_label(lv_obj_t *target_label);  // "Off" or "a.b.c.d:port"
