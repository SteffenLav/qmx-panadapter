// F12: store a places list for another grid on the SD card, in advance, or delete one.
// Structure copied from js8_text_modal.c (modal, one textarea, on-screen keyboard).
#include "places_area_modal.h"
#include "feat/places.h"
#include "ui_theme.h"
#include "ui.h"
#include "lvgl.h"
#include "field_list_view.h"
#include "storage/settings.h"
#include <string.h>
#include <stdio.h>

static lv_obj_t *s_modal = NULL, *s_panel = NULL, *s_ta = NULL, *s_keyboard = NULL;
static lv_obj_t *s_list = NULL;             /* one button per grid stored on the SD card */
static bool      s_open = false;

static void modal_close(void)
{
    if (!s_modal || !s_open) return;
    if (s_keyboard) lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    s_open = false;
}

static void ta_focused_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    if (!s_keyboard) return;
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(s_keyboard, ta);
    ui_osk_show(s_keyboard);
}

static void list_row_cb(lv_event_t *e)
{
    lv_obj_t *row = lv_event_get_target(e);
    lv_obj_t *lbl = lv_obj_get_child(row, 0);
    if (!lbl || !s_ta) return;
    lv_textarea_set_text(s_ta, lv_label_get_text(lbl));
    for (uint32_t i = 0; i < lv_obj_get_child_count(s_list); i++)
        lv_obj_set_style_bg_color(lv_obj_get_child(s_list, i),
            lv_color_hex(lv_obj_get_child(s_list, i) == row ? UI_COLOR_PRIMARY : UI_COLOR_SURFACE_RAISED), 0);
}

/* Rebuild the rows from the grids stored on the SD card. */
static void list_fill(void)
{
    lv_obj_clean(s_list);
    char st[96];
    places_areas(st, sizeof st);
    if (!st[0]) {
        lv_obj_t *l = lv_label_create(s_list);
        lv_label_set_text(l, "Nothing stored on the SD card yet.\nStore needs internet and an SD card.");
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
        return;
    }
    for (char *tok = strtok(st, ","); tok; tok = strtok(NULL, ",")) {
        lv_obj_t *b = lv_button_create(s_list);
        lv_obj_set_size(b, LV_PCT(100), 50);
        lv_obj_set_style_bg_color(b, lv_color_hex(UI_COLOR_SURFACE_RAISED), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_add_event_cb(b, list_row_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, tok);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT), 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
    }
}

static void store_cb(lv_event_t *e)
{
    (void)e;
    const char *txt = s_ta ? lv_textarea_get_text(s_ta) : NULL;
    if (!txt || !txt[0]) return;
    const char *why = places_preload(txt);
    if (why) { ui_toast(why); return; }
    ui_toast("Storing area, takes about 30 s");
    modal_close();
}

/* Delete the grid typed in the box. The name must be typed, not picked, so a
 * stray tap cannot remove a list; the stored names are shown above the box. */
static void delete_cb(lv_event_t *e)
{
    (void)e;
    const char *txt = s_ta ? lv_textarea_get_text(s_ta) : NULL;
    if (!txt || !txt[0]) { ui_toast("Type the grid to delete"); return; }
    char g[8];
    snprintf(g, sizeof g, "%s", txt);
    const char *why = places_remove(g);
    if (why) { ui_toast(why); return; }
    list_fill();
    lv_textarea_set_text(s_ta, "");
    ui_toast("Deleted from the SD card");
}

/* Make the grid in the box (picked from the list) the operator's own grid. */
static void mine_cb(lv_event_t *e)
{
    (void)e;
    const char *txt = s_ta ? lv_textarea_get_text(s_ta) : NULL;
    if (!txt || !txt[0]) { ui_toast("Pick a grid in the list"); return; }
    char g[8];
    snprintf(g, sizeof g, "%s", txt);
    const char *why = places_use(g);
    if (why) { ui_toast(why); return; }
    ui_toast("This grid is now your grid");
    modal_close();
    field_list_refresh();      /* the list under this dialog shows the new grid at once */
}

static void cancel_cb(lv_event_t *e) { (void)e; modal_close(); }

static void keyboard_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY)       store_cb(NULL);
    else if (code == LV_EVENT_CANCEL) modal_close();
}

static void modal_build(void)
{
    if (s_modal) return;
    s_modal = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_modal, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_modal, 0, 0);
    lv_obj_set_style_bg_color(s_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_modal, UI_OPA_MODAL_SCRIM, 0);
    lv_obj_set_style_border_width(s_modal, 0, 0);
    lv_obj_set_style_radius(s_modal, 0, 0);
    lv_obj_set_style_pad_all(s_modal, 0, 0);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);

    s_panel = lv_obj_create(s_modal);
    lv_obj_set_size(s_panel, 640, 420);
    lv_obj_align(s_panel, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_panel, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(s_panel, 2, 0);
    lv_obj_set_style_radius(s_panel, 10, 0);
    lv_obj_set_style_pad_all(s_panel, 20, 0);
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(s_panel);
    lv_label_set_text(title, "Places stored on the SD card");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_ta = lv_textarea_create(s_panel);
    lv_obj_set_size(s_ta, 300, 72);
    lv_obj_align(s_ta, LV_ALIGN_TOP_LEFT, 0, 44);
    lv_textarea_set_placeholder_text(s_ta, "JO65");
    lv_textarea_set_one_line(s_ta, true);
    lv_textarea_set_max_length(s_ta, 6);
    lv_textarea_set_accepted_chars(s_ta, "ABCDEFGHIJKLMNOPQRSTUVWXabcdefghijklmnopqrstuvwx0123456789");
    lv_obj_set_style_text_font(s_ta, &lv_font_montserrat_32, 0);
    ui_theme_style_textarea(s_ta);
    lv_obj_set_style_text_color(s_ta, lv_color_hex(UI_COLOR_TEXT_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(s_ta, ta_focused_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(s_ta, ta_focused_cb, LV_EVENT_CLICKED, NULL);

    s_list = lv_obj_create(s_panel);
    lv_obj_set_size(s_list, LV_PCT(100), 150);
    lv_obj_align(s_list, LV_ALIGN_TOP_LEFT, 0, 126);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_pad_all(s_list, 0, 0);
    lv_obj_set_style_pad_row(s_list, 6, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);

    struct { const char *lbl; uint32_t col; lv_event_cb_t cb; int dx; } btns[4] = {
        { "Store",     UI_COLOR_SUCCESS,        store_cb,  0    },
        { "Cancel",    UI_COLOR_SURFACE_RAISED, cancel_cb, -148 },
        { "Delete",    UI_COLOR_DANGER,         delete_cb, -296 },
        { "Make mine", UI_COLOR_PRIMARY,        mine_cb,   -444 },
    };
    lv_obj_t *b_store = NULL, *b_cancel = NULL;
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_button_create(s_panel);
        lv_obj_set_size(b, 136, 64);
        lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, btns[i].dx, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(btns[i].col), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_add_event_cb(b, btns[i].cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, btns[i].lbl);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT), 0);
        lv_obj_center(l);
        if (i == 0) b_store = b; else if (i == 1) b_cancel = b;
    }
    ui_kbd_set_buttons(b_store, b_cancel);

    s_keyboard = lv_keyboard_create(s_modal);
    ui_theme_style_keyboard(s_keyboard);
    lv_obj_set_size(s_keyboard, LV_PCT(100), 280);
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    ui_theme_keyboard_attach_caps_cycle_upper(s_keyboard);
    lv_obj_set_style_text_font(s_keyboard, &lv_font_montserrat_28, 0);
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_keyboard, keyboard_event_cb, LV_EVENT_READY,  NULL);
    lv_obj_add_event_cb(s_keyboard, keyboard_event_cb, LV_EVENT_CANCEL, NULL);
}

void places_area_modal_show(void)
{
    modal_build();
    if (s_open) return;
    list_fill();
    lv_textarea_set_text(s_ta, "");
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
    s_open = true;
}
