#pragma once
/* The band-hop picker: a full-screen window of finger-sized band checkboxes.
 * One implementation for the WSPR page and the FT8/FT4 page (moved out of
 * wspr_screen_view.c on 2026-11-25 when FT8 hopping arrived - a second copy
 * would have been the drift this project keeps recording).
 *
 * The caller passes the bands to OFFER (already filtered to the radio, built
 * when the window opens - CAT answers ~17 s after boot, so a list built at
 * init offered every band on every radio), the bit each band sets, the current
 * mask, and two callbacks. Parents to lv_layer_top(), so it opens from the
 * drawer with the page hidden. */
#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

typedef struct {
    const char *name;   /* "40" */
    uint8_t     bit;    /* bit in the caller's mask */
} band_hop_choice_t;

typedef void (*band_hop_mask_cb_t)(uint16_t mask);

/* `hint` is the explanation under the title. `changed` runs on every tick
 * with the new mask; `closed` (may be NULL) runs when the window closes.
 * `extra` (may be NULL) adds the caller's own controls: the window widens to
 * 1240 px and extra() gets the panel, with x >= BAND_HOP_EXTRA_X and
 * y >= BAND_HOP_EXTRA_Y free (the bands use the left 500 px). FT8 puts the
 * stay time and the TXCQ period there; WSPR passes NULL. */
/* 2026-11-26 (operator, on glass): text one font step up, bands in THREE
 * columns (two were too tight vertically and too wide horizontally), and the
 * window narrowed so Done sits under the extra column. The bands now use the
 * left ~510 px. FT8's extra column was re-laid for this width (afec86b7) and
 * the operator checked it on glass 2026-11-27. */
#define BAND_HOP_EXTRA_X 560
#define BAND_HOP_EXTRA_Y 250
#define BAND_HOP_PANEL_W_EXTRA 1060
void band_hop_picker_open(const char *title, const char *hint,
                          const band_hop_choice_t *choices, int n,
                          uint16_t mask,
                          band_hop_mask_cb_t changed, void (*closed)(void),
                          void (*extra)(lv_obj_t *panel));

/* ---- Hold band / Next band ------------------------------------------------
 * The two buttons the FT8/FT4 and WSPR pages show only while band hopping is
 * on. Same place on both: bottom left of the list, which gives up
 * BAND_HOP_STRIP_H px while they are up. */
#define BAND_HOP_BTN_W   180
#define BAND_HOP_BTN_H    64   /* ~8 mm on the glass */
#define BAND_HOP_STRIP_H  68
typedef struct { lv_obj_t *hold, *next, *hold_lbl; } band_hop_btns_t;
void band_hop_btns_create(lv_obj_t *parent, int x, int y, band_hop_btns_t *b,
                          lv_event_cb_t hold_cb, lv_event_cb_t next_cb);
/* Returns true when show/hide changed, so the page can resize its list. */
bool band_hop_btns_paint(const band_hop_btns_t *b, bool show, bool held, bool next_pending);
