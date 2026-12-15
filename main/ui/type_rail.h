// The programme rail shared by the Activation window and the Places / On air
// list: one coloured row with an icon per programme, so the two windows read as
// one. Index 0 = All, 1..CAT_COUNT = programmes, CAT_COUNT+1 = Cluster.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "feat/places.h"

#define TYPE_RAIL_W  310
#define TYPE_RAIL_N  (CAT_COUNT + 2)

LV_FONT_DECLARE(font_ui_icons_28);
LV_FONT_DECLARE(font_ui_icons_48);

/* Glyphs in font_ui_icons_28 that are not programme icons. */
#define TI_CALENDAR "\xEE\xA9\x92"
#define TI_PIN      "\xEE\xAB\xA8"
#define TI_PLAY     "\xEE\xB5\x86"
#define TI_STOP     "\xEE\xB5\x8A"
#define TI_CLOSE    "\xEE\xAD\x95"

uint32_t    type_rail_color(int i);
const char *type_rail_icon(int i);
// Builds the rail at (0,0) of parent; cb gets the index as user data.
lv_obj_t   *type_rail_build(lv_obj_t *parent, lv_event_cb_t cb);
// Highlights sel (-1 = none) and shows or hides the All and Cluster rows.
void        type_rail_select(lv_obj_t *rail, int sel, bool show_all, bool show_cluster);
