#include "wsjtx_udp_modal.h"
#include "wsjtx_udp.h"
#include "ui_theme.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>

static lv_obj_t *s_back, *s_host, *s_port, *s_kb, *s_target;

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
    if (s_back) lv_obj_delete_async(s_back);
    s_back = NULL;
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    if (!wsjtx_udp_set(lv_textarea_get_text(s_host), atoi(lv_textarea_get_text(s_port)))) {
        ui_toast("Not an IPv4 address and port");
        return;
    }
    if (s_target) wsjtx_udp_modal_label(s_target);
    close_modal();
}

static void off_cb(lv_event_t *e)
{
    (void)e;
    wsjtx_udp_set("", 0);
    if (s_target) wsjtx_udp_modal_label(s_target);
    close_modal();
}

static void cancel_cb(lv_event_t *e) { (void)e; close_modal(); }

static void focus_cb(lv_event_t *e)
{
    lv_keyboard_set_textarea(s_kb, lv_event_get_target(e));
    ui_osk_show(s_kb);
}

static void kb_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY) save_cb(e);
    else if (lv_event_get_code(e) == LV_EVENT_CANCEL) close_modal();
}

static lv_obj_t *label(lv_obj_t *p, const char *t, int x, int y)
{
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

static lv_obj_t *field(lv_obj_t *p, int x, int y, int w, int len, const char *ok, const char *text)
{
    lv_obj_t *t = lv_textarea_create(p);
    lv_textarea_set_one_line(t, true);
    lv_textarea_set_max_length(t, len);
    lv_textarea_set_accepted_chars(t, ok);
    lv_textarea_set_text(t, text);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_pos(t, x, y);
    lv_obj_set_width(t, w);
    lv_obj_add_event_cb(t, focus_cb, LV_EVENT_CLICKED, NULL);
    return t;
}

static void button(lv_obj_t *p, const char *t, int x, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_btn_create(p);
    lv_obj_set_size(b, 180, 70);
    lv_obj_set_pos(b, x, 200);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_center(l);
}

void wsjtx_udp_modal_show(lv_obj_t *target_label)
{
    if (s_back) return;
    s_target = target_label;
    char host[16], port[8];
    int p;
    wsjtx_udp_get(host, sizeof host, &p);
    snprintf(port, sizeof port, "%d", p);

    s_back = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_back, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_back, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_back, LV_OPA_70, 0);
    lv_obj_set_style_border_width(s_back, 0, 0);
    lv_obj_set_style_radius(s_back, 0, 0);
    lv_obj_set_style_pad_all(s_back, 0, 0);
    lv_obj_clear_flag(s_back, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *box = lv_obj_create(s_back);
    lv_obj_set_size(box, 700, 300);
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, 20);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    label(box, "WSJT-X UDP: send decodes and logged QSOs", 30, 20);
    label(box, "Address", 30, 90);
    label(box, "Port", 480, 90);
    s_host = field(box, 150, 75, 300, 15, "0123456789.", host);
    s_port = field(box, 550, 75, 120, 5, "0123456789", port);
    button(box, "Cancel", 30, cancel_cb);
    button(box, "Turn off", 260, off_cb);
    button(box, "Save", 490, save_cb);

    s_kb = lv_keyboard_create(s_back);
    lv_keyboard_set_mode(s_kb, LV_KEYBOARD_MODE_NUMBER);
    lv_obj_set_size(s_kb, 700, 340);
    lv_obj_align(s_kb, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_add_event_cb(s_kb, kb_cb, LV_EVENT_ALL, NULL);
    lv_keyboard_set_textarea(s_kb, s_host);
    ui_osk_show(s_kb);
}
