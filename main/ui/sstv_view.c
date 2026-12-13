// F11: see sstv_view.h.
#include "sstv_view.h"
#include "ui_theme.h"
#include <stdio.h>
#include <string.h>
#include "cat/cat.h"
#include "cw_screen_view.h"      // CW_PANE_W
#include "esp_heap_caps.h"
#include "feat/sstv_mode.h"
#include "feat/sstv_rx.h"
#include "feat/sstv_tx.h"
#include "ui.h"

#define PANE    CW_PANE_W
#define PIC_W   (2 * SSTV_W)     // the picture at twice its size
#define PIC_H   (2 * SSTV_H)
#define SAVED   32
#define LIST_W  320
#define PANE_END 300             // right edge of the left panel's buttons
#define MAN_W   140              // the manual-start column, at the right edge
#define MAN_X(w) ((w) - MAN_W - 12)

// The modes offered for transmit, in the order of sstv_mode_tx().
static const int TX_MODE[3] = { SSTV_R36, SSTV_M1, SSTV_S1 };
static const int TX_SECS[3] = { 39, 117, 112 };

static lv_obj_t *s_root, *s_canvas, *s_status, *s_bar, *s_lbl_freq, *s_lbl_saved;
static lv_obj_t *s_lbl_txm, *s_lbl_send;
static bool s_sending;
static lv_timer_t *s_timer;
static uint16_t *s_fb;                  // RGB565, PIC_W x PIC_H
static uint16_t *s_load;                // a saved picture being shown
static lv_obj_t *s_list;                // the frequency list, over the picture
static int s_drawn, s_browse = -1;
static uint32_t s_gen, s_dial_before;
static EXT_RAM_BSS_ATTR char s_names[SAVED][40];

static void tune(uint32_t hz)
{
    if (!hz) return;
    ui_note_frequency_jump();
    cat_set_frequency_forced(hz);
    ui_update_frequency(hz);
}

static void draw_row(int y, const uint16_t *g)
{
    if (y >= SSTV_H || !g) return;
    uint16_t *p = s_fb + (size_t)y * 2 * PIC_W;
    for (int x = 0; x < SSTV_W; x++) p[2 * x] = p[2 * x + 1] = g[x];
    memcpy(p + PIC_W, p, PIC_W * 2);
}

static void redraw(void)
{
    memset(s_fb, 0, (size_t)PIC_W * PIC_H * 2);
    s_drawn = 0;
    lv_obj_invalidate(s_canvas);
}

static void save_now(void)
{
    char name[40], msg[64];
    if (sstv_rx_save(name, sizeof name)) snprintf(msg, sizeof msg, "Saved %s", name);
    else snprintf(msg, sizeof msg, "Not saved (no card or no picture)");
    ui_toast(msg);
}

static void labels(void)
{
    uint32_t hz = cat_get_frequency();
    if (!hz) hz = sstv_mode_dial_hz();
    char b[48];
    snprintf(b, sizeof b, LV_SYMBOL_LIST "  %u kHz %s", (unsigned)(hz / 1000),
             hz < 10000000 ? "LSB" : "USB");
    if (strcmp(lv_label_get_text(s_lbl_freq), b)) lv_label_set_text(s_lbl_freq, b);
    char x[48];
    const int tm = sstv_mode_tx();
    snprintf(x, sizeof x, "TX: %s, %d s", sstv_modes[TX_MODE[tm]].name, TX_SECS[tm]);
    if (strcmp(lv_label_get_text(s_lbl_txm), x)) lv_label_set_text(s_lbl_txm, x);
    if (sstv_tx_keyed()) snprintf(x, sizeof x, LV_SYMBOL_STOP "  Stop  (%d s)", sstv_tx_seconds());
    else snprintf(x, sizeof x, "Send Picture");
    if (strcmp(lv_label_get_text(s_lbl_send), x)) {
        lv_label_set_text(s_lbl_send, x);
        lv_obj_set_style_bg_color(lv_obj_get_parent(s_lbl_send),
                                  lv_color_hex(sstv_tx_keyed() ? 0xb02020 : 0x6a2a2a), 0);
    }
    if (s_sending && !sstv_tx_keyed()) {
        s_sending = false;
        if (sstv_tx_error()[0]) ui_toast(sstv_tx_error());
    }
    const char *t = s_browse >= 0 ? "Older" : "Saved pictures";
    if (strcmp(lv_label_get_text(s_lbl_saved), t)) lv_label_set_text(s_lbl_saved, t);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (sstv_rx_take_save()) save_now();
    lv_obj_set_width(s_bar, 1 + (int)(sstv_rx_level() * 189));
    labels();
    if (s_browse >= 0) return;          // showing a saved picture
    if (sstv_rx_gen() != s_gen) { s_gen = sstv_rx_gen(); redraw(); }
    int rows = sstv_rx_rows(), from = s_drawn;
    for (; s_drawn < rows; s_drawn++) draw_row(s_drawn, sstv_rx_row(s_drawn));
    if (s_drawn > from) lv_obj_invalidate(s_canvas);
    char b[64];
    const char *m = sstv_rx_mode(), *h = sstv_rx_hunting();
    if (h) snprintf(b, sizeof b, "Looking for %s", h);
    else if (!m) snprintf(b, sizeof b, "Waiting for a picture");
    else snprintf(b, sizeof b, "%s  %d%s", m, rows, sstv_rx_receiving() ? "" : " done");
    if (strcmp(lv_label_get_text(s_status), b)) lv_label_set_text(s_status, b);
}

static void live(void)
{
    if (s_browse < 0) return;
    s_browse = -1;
    redraw();
}

static void pick_cb(lv_event_t *e)
{
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    sstv_mode_set_freq(i);
    tune(sstv_freqs[i]);
    live();
    labels();
}

static void new_cb(lv_event_t *e) { (void)e; live(); sstv_rx_new(); labels(); }
static void save_cb(lv_event_t *e) { (void)e; save_now(); }

static void manual_cb(lv_event_t *e)
{
    live();
    sstv_rx_manual((int)(intptr_t)lv_event_get_user_data(e));
    labels();
}

static void txm_cb(lv_event_t *e)
{
    (void)e;
    if (sstv_tx_keyed()) return;
    sstv_mode_set_tx((sstv_mode_tx() + 1) % 3);
    labels();
}

static void send_cb(lv_event_t *e)
{
    (void)e;
    char err[96] = "";
    if (sstv_tx_keyed()) sstv_tx_stop();
    else if (sstv_tx_send_card(TX_MODE[sstv_mode_tx()], err, sizeof err) == ESP_OK) s_sending = true;
    else ui_toast(err);
    labels();
}

// Each press shows the next older picture; after the oldest, the live one.
static void saved_cb(lv_event_t *e)
{
    (void)e;
    int n = sstv_rx_list(s_names, SAVED);
    if (!s_load) s_load = heap_caps_malloc(SSTV_W * SSTV_H * 2, MALLOC_CAP_SPIRAM);
    int rows = 0;
    if (s_browse + 1 >= n || !s_load || !sstv_rx_load(s_names[s_browse + 1], s_load, &rows)) {
        if (s_browse < 0) ui_toast("No saved pictures");
        live();
    } else {
        s_browse++;
        redraw();
        for (int y = 0; y < rows; y++) draw_row(y, s_load + y * SSTV_W);
        lv_label_set_text(s_status, s_names[s_browse] + 5);    // without "SSTV_"
    }
    labels();
}

static lv_obj_t *button(int x, int y, int w, const char *text, uint32_t col, lv_event_cb_t cb, int ud)
{
    lv_obj_t *b = lv_button_create(s_root);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, 60);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), 0);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)ud);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return l;
}

static lv_obj_t *label(int x, int y, const lv_font_t *f, uint32_t col, const char *text)
{
    lv_obj_t *l = lv_label_create(s_root);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, text);
    return l;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t col)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

// The frequency button opens the list; the same button closes it.
static void freq_cb(lv_event_t *e)
{
    (void)e;
    if (!lv_obj_has_flag(s_list, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    // Only the bands this radio has; its band list arrives after start-up.
    int y = 4;
    for (int i = 0; i < sstv_nfreqs; i++) {
        lv_obj_t *b = lv_obj_get_child(s_list, i);
        if (!sstv_mode_freq_ok(i)) { lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_clear_flag(b, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(b, y);
        y += 80;
    }
    lv_obj_clear_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_list);
}

static void list_build(int w, int h)
{
    s_list = box(s_root, PANE + 8, 2, LIST_W, h - 4, 0x10161e);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    int step = (h - 4) / sstv_nfreqs;
    if (step > 80) step = 80;
    for (int i = 0; i < sstv_nfreqs; i++) {
        lv_obj_t *b = lv_button_create(s_list);
        lv_obj_set_pos(b, 8, 4 + i * step);
        lv_obj_set_size(b, LIST_W - 16, step - 8);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x262c34), 0);
        lv_obj_add_event_cb(b, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = lv_label_create(b);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
        lv_label_set_text_fmt(l, "%u kHz %s", (unsigned)(sstv_freqs[i] / 1000),
                              sstv_freqs[i] < 10000000 ? "LSB" : "USB");
        lv_obj_center(l);
    }
}

static bool build(lv_obj_t *parent, int w, int h)
{
    s_fb = heap_caps_calloc((size_t)PIC_W * PIC_H, 2, MALLOC_CAP_SPIRAM);
    if (!s_fb) return false;

    s_root = box(parent, 0, 0, w, h, 0x0a0e12);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);      // eats taps: no tune underneath
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

    label(8, 8, &lv_font_montserrat_48, UI_COLOR_MODE_PIC_TEXT, "MODE:\nSSTV");
    label(10, 122, &lv_font_montserrat_24, 0xE1E1E1, "Signal");
    box(s_root, 110, 126, 190, 20, 0x1e2630);
    s_bar = box(s_root, 110, 126, 1, 20, 0x3cc85a);
    s_status = label(10, 160, &lv_font_montserrat_24, 0xE1E1E1, "Waiting for a picture");

    s_lbl_freq = button(10, 194, 290, "", 0x1e3250, freq_cb, 0);
    button(10, 258, 140, "Clear", 0x235a37, new_cb, 0);
    button(160, 258, 140, "Save", 0x235a37, save_cb, 0);
    s_lbl_saved = button(10, 322, 290, "", 0x282c32, saved_cb, 0);
    label(10, 394, &lv_font_montserrat_24, 0x8090a0, "A picture starts\nby itself.");
    s_lbl_txm = button(10, 466, 290, "", 0x1e3250, txm_cb, 0);
    s_lbl_send = button(10, 534, 290, "", 0x6a2a2a, send_cb, 0);

    s_canvas = lv_canvas_create(s_root);
    lv_canvas_set_buffer(s_canvas, s_fb, PIC_W, PIC_H, LV_COLOR_FORMAT_RGB565);
    // Centred between the panel's buttons (they end at PANE_END) and MAN_X.
    lv_obj_set_pos(s_canvas, (PANE_END + MAN_X(w) - PIC_W) / 2, (h - PIC_H) / 2);
    list_build(w, h);
    // Manual start sits apart from the automatic side, under its own heading.
    static const char *const MAN[3] = { "Robot 36", "Martin M1", "Scottie S1" };
    const int mx = MAN_X(w), mw = MAN_W;
    label(mx, 46, &lv_font_montserrat_24, 0xE1E1E1, "Missed the\nstart? Tap\nhere:");
    for (int i = 0; i < 3; i++)
        button(mx, 140 + i * 76, mw, MAN[i], 0x282c32, manual_cb, TX_MODE[i]);
    s_timer = lv_timer_create(timer_cb, 500, NULL);
    return true;
}

void sstv_view_set(lv_obj_t *parent, int w, int h, bool on)
{
    bool shown = s_root && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    if (on == shown) return;
    if (on) {
        if (!s_root && !build(parent, w, h)) { ui_toast("No memory for SSTV"); return; }
        lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_timer_resume(s_timer);
        s_browse = -1;
        s_gen = sstv_rx_gen() - 1;           // redraw what is there
        s_dial_before = cat_get_frequency();
        tune(sstv_mode_dial_hz());
        labels();
    } else {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
        lv_timer_pause(s_timer);
        tune(s_dial_before);
    }
}
