/* F17b: four voice messages with Listen and SEND, and STOP TX. */
#include "ui/voice_view.h"

#include <stdint.h>
#include <stdio.h>

#include "lvgl.h"

#include "feat/voice_tx.h"
#include "ui/ui.h"
#include "ui/ui_theme.h"

#define PANEL_W 1000
#define PANEL_H  600

static lv_obj_t   *s_modal, *s_len[VOICE_SLOTS], *s_listen[VOICE_SLOTS], *s_send[VOICE_SLOTS];
static lv_timer_t *s_timer;
static int         s_secs[VOICE_SLOTS];
static bool        s_was_sending;

static lv_obj_t *make_btn(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                          uint32_t bg, lv_event_cb_t cb, int slot)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)slot);
    return b;
}

static void refresh(void)
{
    const int on_air = voice_tx_sending();
    for (int i = 0; i < VOICE_SLOTS; i++) {
        if (on_air == i)   lv_label_set_text(s_len[i], "ON AIR");
        else if (s_secs[i]) lv_label_set_text_fmt(s_len[i], "%d s", s_secs[i]);
        else               lv_label_set_text(s_len[i], "empty");
        const bool can = s_secs[i] > 0 && on_air < 0;
        lv_obj_set_state(s_listen[i], LV_STATE_DISABLED, !can);
        lv_obj_set_state(s_send[i],   LV_STATE_DISABLED, !can);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    const bool sending = voice_tx_sending() >= 0;
    if (s_was_sending && !sending && voice_tx_error()[0]) ui_toast(voice_tx_error());
    s_was_sending = sending;
    refresh();
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    voice_tx_stop();       // no transmission without its STOP on screen
    if (s_timer) { lv_timer_delete(s_timer); s_timer = NULL; }
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

static void send_cb(lv_event_t *e)
{
    const int slot = (int)(intptr_t)lv_event_get_user_data(e);
    char err[96] = "";
    if (voice_tx_send(slot, err, sizeof err) != ESP_OK) ui_toast(err[0] ? err : "Not sent");
    else s_was_sending = true;
    refresh();
}

static void listen_cb(lv_event_t *e)
{
    if (!voice_tx_listen((int)(intptr_t)lv_event_get_user_data(e)))
        ui_toast("Speaker not available - turn RX audio on");
}

static void stop_cb(lv_event_t *e) { (void)e; voice_tx_stop(); }

static void build(void)
{
    s_modal = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_modal);
    lv_obj_set_size(s_modal, 1280, 720);
    lv_obj_set_style_bg_color(s_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_modal, LV_OPA_60, 0);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_CLICKABLE);     // swallow taps behind

    lv_obj_t *p = lv_obj_create(s_modal);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, PANEL_W, PANEL_H);
    lv_obj_center(p);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x161b21), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(UI_COLOR_PRIMARY_BORDER), 0);
    lv_obj_set_style_border_width(p, 3, 0);
    lv_obj_set_style_radius(p, 14, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(p);
    lv_label_set_text(title, "Voice messages (SSB)");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_ACCENT_GOLD), 0);
    lv_obj_set_pos(title, 30, 30);
    make_btn(p, "Close", PANEL_W - 180, 16, 150, 70, 0x3a4149, close_cb, 0);

    for (int i = 0; i < VOICE_SLOTS; i++) {
        const int y = 104 + i * 96;
        lv_obj_t *name = lv_label_create(p);
        lv_label_set_text_fmt(name, "%d  %s", i + 1, voice_tx_name(i));
        lv_obj_set_style_text_font(name, &lv_font_montserrat_32, 0);
        lv_obj_set_style_text_color(name, lv_color_hex(0xffffff), 0);
        lv_obj_set_pos(name, 30, y + 22);
        s_len[i] = lv_label_create(p);
        lv_obj_set_style_text_font(s_len[i], &lv_font_montserrat_32, 0);
        lv_obj_set_style_text_color(s_len[i], lv_color_hex(0x9aa4ae), 0);
        lv_obj_set_pos(s_len[i], 280, y + 22);
        s_listen[i] = make_btn(p, "Listen", 540, y, 200, 80, 0x262c34, listen_cb, i);
        s_send[i]   = make_btn(p, "SEND", 770, y, 200, 80, 0xaa2d28, send_cb, i);
    }
    make_btn(p, "STOP TX", 30, 500, 300, 76, 0xaa2d28, stop_cb, 0);

    lv_obj_t *note = lv_label_create(p);
    lv_label_set_text(note, "Add messages on the web page:\nMisc, Voice messages");
    lv_obj_set_style_text_font(note, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(note, lv_color_hex(0x9aa4ae), 0);
    lv_obj_set_pos(note, 370, 510);
}

void voice_view_show(void)
{
    if (!s_modal) build();
    for (int i = 0; i < VOICE_SLOTS; i++) s_secs[i] = voice_tx_seconds(i);
    refresh();
    if (!s_timer) s_timer = lv_timer_create(tick_cb, 250, NULL);
    lv_obj_remove_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
}
