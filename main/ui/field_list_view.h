// F32 activators on the air and F33 places nearby: one full-screen list.
#pragma once
#include "feat/places.h"

void field_list_show_on_air(void);   // tap a row: tune to that station
// Tap a row: fill the Activation window. The list opens filtered on sig, the
// programme of the selected activation button.
void field_list_show_places(const char *sig);
// Redraw the open list (the operator's grid or the stored lists changed under it). LVGL lock held.
void field_list_refresh(void);

// Shared with the web lists (net/web_activation.c).
// Rows for filter 0 = all, 1..CAT_COUNT, CAT_COUNT + 1 = cluster; newest first.
int field_list_air_rows(air_t *out, int filter);      // out: AIR_MAX + SPOTS_MAX
void field_list_tune(const air_t *a);                 // LVGL lock held
