#include "type_rail.h"
#include "ui_theme.h"

#define FILTERS TYPE_RAIL_N
#define RAIL_W TYPE_RAIL_W

static const uint32_t k_cat_color[CAT_COUNT] = {
    0x3fb56a, 0x2fb5ab, 0xe8924a, 0xa88cf0, 0x5aaeff, 0x4cc3ee, 0xec6a60, 0xdcb43a,
    0x9aaa68, 0xe8cc88, 0xd08ad8, 0xb8c0c8, 0xd09868, 0xd8aa6a, 0x6cc87c, 0xec88ac,
    0x5aa8d8, 0xa0a6ae, 0x8a95a0, 0x8e969e };
static const char *const k_icon[CAT_COUNT + 2] = {
    "\xEE\xAD\xAB",
    "\xEE\xBC\x81",
    "\xEE\xB5\x8F",
    "\xEE\xBE\x97",
    "\xEE\xAB\xA7",
    "\xEE\xBC\xBD",
    "\xEE\xB6\x82",
    "\xEE\xB6\x8A",
    "\xEE\xB6\x88",
    "\xEF\x8D\x98",
    "\xEE\xAD\xB6",
    "\xEE\xB6\x85",
    "\xEE\xB3\x8B",
    "\xEE\xAF\xAA",
    "\xEE\xAF\xA3",
    "\xEE\xAA\xA6",
    "\xEE\xAF\xB6",
    "\xEE\xB2\x83",
    "\xEE\xB6\x96",
    "\xEE\xBF\x93",
    "\xEE\xAA\x95",
    "\xEF\x87\xA9" };

uint32_t type_rail_color(int i)
{
    if (i <= 0) return 0xc0c8d0;
    if (i > CAT_COUNT) return 0xffb020;             /* cluster */
    return k_cat_color[i - 1];
}

const char *type_rail_icon(int i) { return k_icon[i]; }

lv_obj_t *type_rail_build(lv_obj_t *parent, lv_event_cb_t cb)
{
    lv_obj_t *rail = lv_obj_create(parent);
    lv_obj_set_size(rail, RAIL_W, 688);
    lv_obj_set_pos(rail, 0, 0);
    lv_obj_set_style_bg_color(rail, lv_color_hex(0x12161c), 0);
    lv_obj_set_style_border_width(rail, 0, 0);
    lv_obj_set_style_radius(rail, 8, 0);
    lv_obj_set_style_pad_all(rail, 6, 0);
    lv_obj_set_style_pad_row(rail, 4, 0);
    lv_obj_set_flex_flow(rail, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(rail, LV_DIR_VER);
    for (int i = 0; i < FILTERS; i++) {
        lv_obj_t *b = lv_btn_create(rail);
        lv_obj_set_size(b, LV_PCT(100), 54);
        lv_obj_set_style_radius(b, 6, 0);
        lv_obj_set_style_border_width(b, 6, 0);
        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(type_rail_color(i)), 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        const char *nm = i == FILTERS - 1 ? "Cluster" : i ? places_cat_name[i - 1] : "All";
        const char *wd = i && i < FILTERS - 1 ? places_cat_word[i - 1] : "";
        lv_obj_t *ic = lv_label_create(b);
        lv_label_set_text(ic, k_icon[i]);
        lv_obj_set_style_text_font(ic, &font_ui_icons_28, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(type_rail_color(i)), 0);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 8, 0);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, nm);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(type_rail_color(i)), 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 46, 0);
        lv_obj_t *w = lv_label_create(b);
        lv_label_set_text(w, wd);
        lv_obj_set_style_text_font(w, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(w, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
        lv_obj_align(w, LV_ALIGN_RIGHT_MID, -6, 0);
    }

    return rail;
}

void type_rail_select(lv_obj_t *rail, int sel, bool show_all, bool show_cluster)
{
    for (int i = 0; i < FILTERS; i++) {
        lv_obj_t *b = lv_obj_get_child(rail, i);
        uint32_t fc = type_rail_color(i);
        lv_obj_set_style_bg_color(b, i == sel ? lv_color_mix(lv_color_hex(fc), lv_color_hex(0x12161c), 70)
                                              : lv_color_hex(0x1a222b), 0);
        bool vis = i == 0 ? show_all : i == FILTERS - 1 ? show_cluster : true;
        if (vis) lv_obj_clear_flag(b, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    }
}
