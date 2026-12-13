// F09: see navtex_view.h.
#include "navtex_view.h"

#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "cat/cat.h"
#include "feat/navtex_mode.h"
#include "feat/navtex_msg.h"
#include "rtty_rx.h"
#include "ui.h"

// HF, kHz x 10. 4209.5 is NAVTEX; the others carry sea safety broadcasts in the
// same SITOR-B code (ITU-R M.688). Not 518/490: the QMX+ refuses to tune there
// (measured 2026-12-13, the dial stayed where it was).
static const uint32_t CHAN[] = { 42095, 42100, 63140, 84165, 125790, 168065 };
#define NCHAN ((int)(sizeof CHAN / sizeof CHAN[0]))

static lv_obj_t *s_box, *s_chan[6], *s_last, *s_list, *s_rows, *s_read, *s_read_text, *s_head;
static lv_timer_t *s_timer;

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int w, int h, uint32_t col, bool opaque)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, opaque ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, t);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, const char *t,
                        lv_event_cb_t cb, int ud)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, 56);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x262c34), 0);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_label_set_text(l, t);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)ud);
    return b;
}

static void chan_cb(lv_event_t *e)
{
    uint32_t want = cat_quantise_dial_hz(CHAN[(intptr_t)lv_event_get_user_data(e)] * 100
                                         - NAVTEX_AUDIO_HZ);
    ui_note_frequency_jump();
    if (cat_set_frequency_forced(want) != ESP_OK) { ui_toast("The radio did not take it"); return; }
    ui_update_frequency(want);
    navtex_mode_set_dial_hz(want);
}

static void read_close_cb(lv_event_t *e) { (void)e; lv_obj_add_flag(s_read, LV_OBJ_FLAG_HIDDEN); }
static void list_close_cb(lv_event_t *e) { (void)e; lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN); }

static void row_cb(lv_event_t *e)
{
    const navtex_msg_t *m = navtex_msg_get(rtty_rx_navtex_log(), (int)(intptr_t)lv_event_get_user_data(e));
    if (!m) return;
    static EXT_RAM_BSS_ATTR char b[NAVTEX_MSG_MAX + 80];
    snprintf(b, sizeof b, "%s   %s%s\n\n%s", m->id, navtex_msg_subject(m->id[1]),
             m->complete ? "" : "   (incomplete)", m->text);
    lv_label_set_text(s_read_text, b);
    lv_obj_scroll_to_y(lv_obj_get_parent(s_read_text), 0, LV_ANIM_OFF);
    lv_obj_clear_flag(s_read, LV_OBJ_FLAG_HIDDEN);
}

static void messages_cb(lv_event_t *e)
{
    (void)e;
    if (!lv_obj_has_flag(s_list, LV_OBJ_FLAG_HIDDEN)) { list_close_cb(NULL); return; }
    const navtex_log_t *log = rtty_rx_navtex_log();
    const int n = navtex_msg_count(log);
    lv_label_set_text_fmt(s_head, n ? "Messages: %d" : "No messages yet", n);
    lv_obj_clean(s_rows);
    for (int i = 0; i < n; i++) {                    // newest first
        const navtex_msg_t *m = navtex_msg_get(log, i);
        lv_obj_t *b = button(s_rows, 8, 8 + i * 64, lv_obj_get_width(s_list) - 32, "", row_cb, i);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        lv_label_set_text_fmt(l, "%s   %s%s", m->id, navtex_msg_subject(m->id[1]),
                              m->complete ? "" : "   (incomplete)");
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
    }
    lv_obj_scroll_to_y(s_rows, 0, LV_ANIM_OFF);
    lv_obj_add_flag(s_read, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_list, LV_OBJ_FLAG_HIDDEN);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    const uint32_t f = cat_get_frequency() + NAVTEX_AUDIO_HZ;
    for (int i = 0; i < NCHAN; i++) {
        const int32_t d = (int32_t)(f - CHAN[i] * 100);
        lv_obj_set_style_bg_color(s_chan[i], lv_color_hex(d > -50 && d < 50 ? 0x235a37 : 0x262c34), 0);
    }
    const navtex_log_t *log = rtty_rx_navtex_log();
    const navtex_msg_t *m = navtex_msg_open(log);
    const bool rx = m != NULL;
    if (!m) m = navtex_msg_get(log, 0);
    char b[96];
    if (m) snprintf(b, sizeof b, "%s %s\n%s", rx ? "Receiving" : "Last:", m->id,
                    navtex_msg_subject(m->id[1]));
    else   snprintf(b, sizeof b, "No message yet");
    if (strcmp(lv_label_get_text(s_last), b) != 0) lv_label_set_text(s_last, b);
}

static void build(lv_obj_t *pane, lv_obj_t *page, int x, int w, int h)
{
    s_box = panel(pane, 0, 232, 320, 334, 0x14181e, false);
    lv_obj_clear_flag(s_box, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < NCHAN; i++) {
        char t[12];
        snprintf(t, sizeof t, "%u.%u", (unsigned)(CHAN[i] / 10), (unsigned)(CHAN[i] % 10));
        s_chan[i] = button(s_box, i % 2 ? 165 : 10, 4 + i / 2 * 62, 145, t, chan_cb, i);
    }
    s_last = text(s_box, 12, 196, &lv_font_montserrat_24, 0xE8E8E8, "");
    button(s_box, 10, 268, 145, "Messages", messages_cb, 0);

    s_list = panel(page, x, 0, w, h, 0x10161e, true);
    s_head = text(s_list, 16, 18, &lv_font_montserrat_24, 0xE8E8E8, "");
    button(s_list, w - 160, 6, 145, "Close", list_close_cb, 0);
    s_rows = panel(s_list, 0, 70, w, h - 70, 0x10161e, true);
    lv_obj_add_flag(s_rows, LV_OBJ_FLAG_SCROLLABLE);

    s_read = panel(s_list, 0, 0, w, h, 0x10161e, true);
    button(s_read, w - 160, 6, 145, "Back", read_close_cb, 0);
    lv_obj_t *scroll = panel(s_read, 0, 70, w, h - 70, 0x10161e, true);
    lv_obj_add_flag(scroll, LV_OBJ_FLAG_SCROLLABLE);
    s_read_text = text(scroll, 16, 4, &lv_font_montserrat_24, 0xE8E8E8, "");
    lv_obj_set_width(s_read_text, w - 32);

    s_timer = lv_timer_create(timer_cb, 500, NULL);
}

void navtex_view_set(lv_obj_t *pane, lv_obj_t *page, int x, int w, int h, bool on)
{
    if (!s_box) {
        if (!on) return;
        build(pane, page, x, w, h);
    }
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_read, LV_OBJ_FLAG_HIDDEN);
    if (on) {
        lv_obj_clear_flag(s_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_list);
        lv_timer_resume(s_timer);
        timer_cb(NULL);
    } else {
        lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
        lv_timer_pause(s_timer);
    }
}
