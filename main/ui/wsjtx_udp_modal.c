#include "wsjtx_udp_modal.h"
#include "wsjtx_udp.h"
#include "ui_theme.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>

// The house number pad: the direct frequency keypad (freq_popup_build, ui.c) at
// its large size - same panel, keys, gaps, fonts and Cancel/Save row. An address
// and a port are numbers, so this is a number pad, not the text keyboard.
#define PAD_W   660
#define PAD_GAP 14
#define KEY_H   76
#define CONTENT (PAD_W - 2 * 12)

static lv_obj_t *s_modal, *s_host, *s_port, *s_active, *s_target;

void wsjtx_udp_modal_label(lv_obj_t *l)
{
    char host[16];
    int port;
    wsjtx_udp_get(host, sizeof host, &port);
    if (host[0]) lv_label_set_text_fmt(l, "%s:%d", host, port);
    else         lv_label_set_text(l, "Off");
}

static void close_modal(void)
{
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    if (s_target) wsjtx_udp_modal_label(s_target);
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    if (!wsjtx_udp_set(lv_textarea_get_text(s_host), atoi(lv_textarea_get_text(s_port)))) {
        ui_toast("Not an IPv4 address and port");
        return;
    }
    close_modal();
}

static void off_cb(lv_event_t *e)    { (void)e; wsjtx_udp_set("", 0); close_modal(); }
static void cancel_cb(lv_event_t *e) { (void)e; close_modal(); }

static void select_field(lv_obj_t *ta)
{
    lv_obj_remove_state(ta == s_host ? s_port : s_host, LV_STATE_FOCUSED);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    s_active = ta;
}

static void field_cb(lv_event_t *e) { select_field(lv_event_get_target(e)); }

static void key_cb(lv_event_t *e)
{
    char c = (char)(intptr_t)lv_event_get_user_data(e);
    if (c == '<')      lv_textarea_delete_char(s_active);
    else if (c == 'C') lv_textarea_set_text(s_active, "");
    else               lv_textarea_add_char(s_active, (uint32_t)c);
}

static lv_obj_t *field(lv_obj_t *p, int x, int w, int len, const char *ok, const char *hint)
{
    lv_obj_t *t = lv_textarea_create(p);
    lv_textarea_set_one_line(t, true);
    lv_textarea_set_max_length(t, len);
    lv_textarea_set_accepted_chars(t, ok);
    lv_textarea_set_placeholder_text(t, hint);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_32, 0);
    ui_theme_style_textarea(t);
    lv_obj_set_style_border_color(t, lv_color_hex(UI_COLOR_ACCENT_GOLD), LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(t, 3, LV_STATE_FOCUSED);
    lv_obj_set_size(t, w, 64);
    lv_obj_set_pos(t, x, 48);
    lv_obj_add_event_cb(t, field_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(t, field_cb, LV_EVENT_CLICKED, NULL);
    return t;
}

static lv_obj_t *key(lv_obj_t *p, const char *t, int x, int y, int w,
                     uint32_t fill, uint32_t border, lv_event_cb_t cb, char code)
{
    lv_obj_t *b = lv_btn_create(p);
    lv_obj_set_size(b, w, KEY_H);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(fill), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)code);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l);
    return b;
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

    const int grid_top = 126;
    const int unit_y = grid_top + 4 * (KEY_H + PAD_GAP);
    const int btn_y  = unit_y + KEY_H + PAD_GAP;

    lv_obj_t *panel = lv_obj_create(s_modal);
    lv_obj_set_size(panel, PAD_W, btn_y + KEY_H + 2 * 12);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x3c444e), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_radius(panel, 10, 0);
    lv_obj_set_style_pad_all(panel, 12, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "WSJT-X UDP: PC address and port");
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_ACCENT_GOLD), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_32, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 0);

    s_host = field(panel, 0, 420, 15, "0123456789.", "PC address");
    s_port = field(panel, 420 + PAD_GAP, CONTENT - 420 - PAD_GAP, 5, "0123456789", "Port");

    static const char *const keys[12] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", LV_SYMBOL_LEFT,
    };
    static const char codes[12] = { '1','2','3','4','5','6','7','8','9','.','0','<' };
    const int cell_w = (CONTENT - 2 * PAD_GAP) / 3;
    for (int i = 0; i < 12; i++)
        key(panel, keys[i], (i % 3) * (cell_w + PAD_GAP), grid_top + (i / 3) * (KEY_H + PAD_GAP),
            cell_w, UI_COLOR_KEY_BG, 0x6a737f, key_cb, codes[i]);

    const int half = (CONTENT - PAD_GAP) / 2;
    key(panel, "Turn off", 0, unit_y, half, UI_COLOR_KEY_BG, 0x6a737f, off_cb, 0);
    key(panel, "Clear", half + PAD_GAP, unit_y, half, UI_COLOR_KEY_BG, 0x6a737f, key_cb, 'C');
    lv_obj_t *cancel = key(panel, "Cancel", 0, btn_y, half,
                           UI_COLOR_DANGER, UI_COLOR_DANGER_BORDER, cancel_cb, 0);
    lv_obj_t *save = key(panel, "Save", half + PAD_GAP, btn_y, half,
                         UI_COLOR_SUCCESS, UI_COLOR_SUCCESS_BORDER, save_cb, 0);
    ui_kbd_set_buttons(save, cancel);   // physical keyboard: Enter, Esc
}

void wsjtx_udp_modal_show(lv_obj_t *target_label)
{
    modal_build();
    s_target = target_label;
    char host[16], port[8];
    int p;
    wsjtx_udp_get(host, sizeof host, &p);
    snprintf(port, sizeof port, "%d", p);
    lv_textarea_set_text(s_host, host);
    lv_textarea_set_text(s_port, port);
    select_field(s_host);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
}
