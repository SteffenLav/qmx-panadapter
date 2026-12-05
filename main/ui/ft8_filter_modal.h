#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

// FT8/FT4 Options window. Opened by the "Options" button beside ADIF-log
// (it was called "Filter" until Roy KI0ER pointed out it holds behaviour
// toggles, not only filters). Include/exclude text, the auto-call and robot
// switches, Field Day, Fox/Hound, and a button to the Roster window.
// Persisted to NVS via the settings layer.

// Build the modal (idempotent). Optional - show() builds lazily anyway.
void ft8_filter_modal_init(void);

// Show the modal, pre-filled from NVS.
void ft8_filter_modal_show(void);

// Shared with ft8_roster_modal.c so both windows build their rows the same
// way: a textless 31 px checkbox plus a separate label that also toggles it
// (see the comments at the definitions), and a dropdown whose open list uses
// the window's 24 px font.
lv_obj_t *ft8_modal_labeled_checkbox(lv_obj_t *panel, const char *text, int x, int y, lv_obj_t **lbl_out);
void ft8_modal_dropdown_open_cb(lv_event_t *e);

#ifdef __cplusplus
}
#endif
