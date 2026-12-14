#include "wsjtx_udp_modal.h"
#include "wsjtx_udp.h"
#include "ui_theme.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>

// Same form as identity_config.c: full-screen scrim, panel on top, the house
// keyboard at the bottom and hidden until a field is tapped. Built once.
static lv_obj_t *s_modal, *s_host, *s_port, *s_kb, *s_target;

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
    lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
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

static void focus_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    lv_obj_remove_state(ta == s_host ? s_port : s_host, LV_STATE_FOCUSED);
    lv_keyboard_set_textarea(s_kb, ta);
    ui_osk_show(s_kb);
}

static void kb_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
}

static void label(lv_obj_t *p, const char *t, int x, int y)
{
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, x, y);
}

static lv_obj_t *field(lv_obj_t *p, int x, int y, int w, int len, const char *ok, const char *hint)
{
    lv_obj_t *t = lv_textarea_create(p);
    lv_obj_set_size(t, w, 60);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, x, y);
    lv_textarea_set_one_line(t, true);
    lv_textarea_set_max_length(t, len);
    lv_textarea_set_accepted_chars(t, ok);
    lv_textarea_set_placeholder_text(t, hint);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_24, 0);
    ui_theme_style_textarea(t);
    lv_obj_add_event_cb(t, focus_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(t, focus_cb, LV_EVENT_CLICKED, NULL);  /* see ui_osk_show() */
    return t;
}

static lv_obj_t *button(lv_obj_t *p, const char *t, lv_align_t align, int x,
                        uint32_t fill, uint32_t border, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_btn_create(p);
    lv_obj_set_size(b, 240, 72);
    lv_obj_align(b, align, x, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(fill), 0);
    lv_obj_set_style_border_color(b, lv_color_hex(border), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_center(l);
    return b;
}

// An address and a port need digits and a dot, so the letter keys are left out.
static const char *const k_map[] = {
    "1", "2", "3", LV_SYMBOL_BACKSPACE, "\n",
    "4", "5", "6", LV_SYMBOL_LEFT, "\n",
    "7", "8", "9", LV_SYMBOL_RIGHT, "\n",
    ".", "0", LV_SYMBOL_KEYBOARD, LV_SYMBOL_OK, "",
};
static const lv_buttonmatrix_ctrl_t k_ctrl[16] = { [0 ... 15] = (lv_buttonmatrix_ctrl_t)1 };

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

    lv_obj_t *panel = lv_obj_create(s_modal);
    lv_obj_set_size(panel, 880, 396);
    lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 10, 0);
    lv_obj_set_style_pad_all(panel, 24, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "WSJT-X UDP");
    lv_obj_set_style_text_color(title, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_32, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 0);

    label(panel, "Address of the PC (decodes and logged QSOs go there)", 0, 56);
    s_host = field(panel, 0, 86, 820, 15, "0123456789.", "e.g. 192.168.1.20");
    label(panel, "Port", 0, 160);
    s_port = field(panel, 0, 190, 240, 5, "0123456789", "2237");

    lv_obj_t *cancel = button(panel, "Cancel", LV_ALIGN_BOTTOM_LEFT, 0, 0x962020, 0xc04040, cancel_cb);
    button(panel, "Turn off", LV_ALIGN_BOTTOM_MID, 0, 0x2a2f36, 0x555555, off_cb);
    lv_obj_t *save = button(panel, "Save", LV_ALIGN_BOTTOM_RIGHT, 0, 0x2e8b3a, 0x4caf50, save_cb);
    ui_kbd_set_buttons(save, cancel);   // physical keyboard: Enter, Esc

    s_kb = lv_keyboard_create(s_modal);
    ui_theme_style_keyboard(s_kb);
    lv_keyboard_set_map(s_kb, LV_KEYBOARD_MODE_USER_1, k_map, k_ctrl);
    lv_keyboard_set_mode(s_kb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(s_kb, LV_PCT(100), 280);
    lv_obj_align(s_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(s_kb, &lv_font_montserrat_28, 0);
    lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_kb, kb_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_kb, kb_cb, LV_EVENT_CANCEL, NULL);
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
    lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
}
