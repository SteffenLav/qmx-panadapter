// F10: see wefax_view.h.
#include "wefax_view.h"
#include "ui_theme.h"
#include <stdio.h>
#include <string.h>
#include "cat/cat.h"
#include "cw_screen_view.h"      // CW_PANE_W
#include "esp_heap_caps.h"
#include "feat/wefax_mode.h"
#include "feat/wefax_rx.h"
#include "pic_gallery.h"
#include "ui.h"

#define PANE    CW_PANE_W
#define PIC_X   (PANE + 20)
#define SAVED   PIC_GALLERY_MAX

static lv_obj_t *s_root, *s_canvas, *s_status, *s_bar, *s_lbl_station, *s_lbl_saved, *s_lbl_slant;
static lv_timer_t *s_timer;
static uint16_t *s_fb;                  // RGB565, WEFAX_W x s_h
static uint8_t *s_load;                 // a saved picture being shown
static lv_obj_t *s_list;                 // the station list, over the picture
static int s_h, s_drawn, s_browse = -1;
static uint32_t s_gen, s_dial_before;
static int s_w, s_h_root;
static EXT_RAM_BSS_ATTR char s_names[SAVED][40];

static void tune(uint32_t hz)
{
    if (!hz) return;
    ui_note_frequency_jump();
    cat_set_frequency_forced(hz);
    ui_update_frequency(hz);
}

static void draw_row(int y, const uint8_t *g)
{
    if (y >= s_h) return;
    uint16_t *p = s_fb + (size_t)y * WEFAX_W;
    for (int x = 0; x < WEFAX_W; x++) {
        unsigned v = g ? g[x] : 0;
        p[x] = (uint16_t)(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
    }
}

static void invalidate_rows(int from, int to)
{
    lv_area_t a;
    lv_obj_get_coords(s_canvas, &a);
    int top = a.y1;
    a.y1 = top + from;
    a.y2 = top + to - 1;
    lv_obj_invalidate_area(s_canvas, &a);
}

static void redraw(void)
{
    memset(s_fb, 0, (size_t)WEFAX_W * s_h * 2);
    s_drawn = 0;
    lv_obj_invalidate(s_canvas);
}

static void save_now(void)
{
    char name[40], msg[64];
    if (wefax_rx_save(name, sizeof name)) snprintf(msg, sizeof msg, "Saved %s", name);
    else snprintf(msg, sizeof msg, "Not saved (no card or no picture)");
    ui_toast(msg);
}

static void labels(void);

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    // Under 10 ppm is inside the measurement's own scatter: leave it alone.
    int ds = wefax_rx_take_auto_slant();
    if (ds >= 10 || ds <= -10) {
        wefax_rx_slant(ds);
        labels();
        char m[48];
        snprintf(m, sizeof m, "Slant set from phasing: %+d ppm", wefax_mode_slant());
        ui_toast(m);
    }
    if (wefax_rx_take_save()) save_now();
    lv_obj_set_width(s_bar, 1 + (int)(wefax_rx_level() * 189));
    char b[64];
    if (s_browse >= 0) return;          // showing a saved picture
    if (wefax_rx_gen() != s_gen) { s_gen = wefax_rx_gen(); redraw(); }
    int rows = wefax_rx_rows(), from = s_drawn;
    for (; s_drawn < rows; s_drawn++) draw_row(s_drawn, wefax_rx_row(s_drawn));
    if (s_drawn > from) invalidate_rows(from, s_drawn);
    snprintf(b, sizeof b, "%s  line %d", wefax_rx_receiving() ? "Receiving" : "Listening", rows * 2);
    if (strcmp(lv_label_get_text(s_status), b)) lv_label_set_text(s_status, b);
}

static void labels(void)
{
    char b[48];
    snprintf(b, sizeof b, LV_SYMBOL_LIST "  %s", wefax_stations[wefax_mode_station()].name);
    lv_label_set_text(s_lbl_station, b);
    snprintf(b, sizeof b, "Slant %+d ppm", wefax_mode_slant());
    lv_label_set_text(s_lbl_slant, b);
    lv_label_set_text(s_lbl_saved, s_browse >= 0 ? "Back to receive" : "Saved pictures");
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
    if (i == wefax_mode_station()) return;      // keep the picture being received
    wefax_mode_set_station(i);
    tune(wefax_mode_dial_hz());
    live();
    wefax_rx_new();
    labels();
}

static void edge_cb(lv_event_t *e)
{
    live();
    wefax_rx_shift((int)(intptr_t)lv_event_get_user_data(e));
    labels();
}

static void slant_cb(lv_event_t *e)
{
    wefax_rx_slant((int)(intptr_t)lv_event_get_user_data(e));
    labels();
}

static void new_cb(lv_event_t *e) { (void)e; live(); wefax_rx_new(); labels(); }
static void save_cb(lv_event_t *e) { (void)e; save_now(); }

static void picked(int i)
{
    int rows = 0;
    if (!s_load || !wefax_rx_load(s_names[i], s_load, &rows)) { ui_toast("Could not read it"); return; }
    s_browse = i;
    redraw();
    for (int y = 0; y < rows; y++) draw_row(y, s_load + y * WEFAX_W);
    lv_label_set_text(s_status, s_names[i] + 6);    // without "WEFAX_"
    labels();
}

// The whole chart fitted into one thumbnail.
static bool thumb(const char *name, uint16_t *buf)
{
    int rows = 0;
    if (!s_load || !wefax_rx_load(name, s_load, &rows)) return false;
    const int high = PIC_THUMB_W * WEFAX_ROWS / WEFAX_W;     // a full chart
    for (int y = 0; y < high && y < PIC_THUMB_H; y++) {
        const int sy = y * WEFAX_W / PIC_THUMB_W;
        if (sy >= rows) break;
        const uint8_t *g = s_load + sy * WEFAX_W;
        for (int x = 0; x < PIC_THUMB_W; x++) {
            const unsigned v = g[x * WEFAX_W / PIC_THUMB_W];
            buf[y * PIC_THUMB_W + x] = (uint16_t)(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
        }
    }
    return true;
}

static void closed(void) { live(); labels(); }

static void saved_cb(lv_event_t *e)
{
    (void)e;
    if (s_browse >= 0) { live(); labels(); return; }
    const int n = wefax_rx_list(s_names, SAVED);
    if (!n) { ui_toast("No saved pictures"); return; }
    if (!s_load) s_load = heap_caps_malloc(WEFAX_W * WEFAX_ROWS, MALLOC_CAP_SPIRAM);
    pic_gallery_open(s_root, s_w, s_h_root, "Saved pictures", s_names, n, thumb, picked, closed);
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

// The station button opens the list; the same button closes it.
static void station_cb(lv_event_t *e)
{
    (void)e;
    if (!lv_obj_has_flag(s_list, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    for (int i = 0; i < wefax_nstations; i++) {
        lv_obj_t *b = lv_obj_get_child(s_list, i + 1);   // child 0: the header
        lv_obj_set_style_bg_color(b, lv_color_hex(i == wefax_mode_station() ? 0x235a37 : 0x262c34), 0);
    }
    lv_obj_clear_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_list);
}

// Four columns, at these x positions in a row and in the header over them.
static const int COL_X[] = { 16, 176, 384, 604 };

static void list_row(lv_obj_t *parent, int y, const lv_font_t *f, uint32_t col,
                     const char *const text[4])
{
    for (int c = 0; c < 4; c++) {
        lv_obj_t *l = lv_label_create(parent);
        lv_obj_set_style_text_font(l, f, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
        lv_label_set_text(l, text[c]);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, COL_X[c], y);
    }
}

static void list_build(int w, int h)
{
    static const char *const HEAD[4] = { "Station", "kHz", "Transmitter", "Country" };
    s_list = box(s_root, PIC_X, 2, w - PIC_X - 8, h - 4, 0x10161e);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *head = box(s_list, 8, 4, w - PIC_X - 24, 36, 0x10161e);
    lv_obj_clear_flag(head, LV_OBJ_FLAG_SCROLLABLE);
    list_row(head, 0, &lv_font_montserrat_24, 0x8090a0, HEAD);
    int step = (h - 4 - 48) / wefax_nstations;
    if (step > 72) step = 72;
    for (int i = 0; i < wefax_nstations; i++) {
        const wefax_station_t *st = &wefax_stations[i];
        const bool dwd = st->name[0] == 'D';
        lv_obj_t *b = lv_button_create(s_list);          // child i + 1: see station_cb
        lv_obj_set_pos(b, 8, 44 + i * step);
        lv_obj_set_size(b, w - PIC_X - 24, step - 6);
        lv_obj_set_style_pad_all(b, 0, 0);
        char khz[16];
        snprintf(khz, sizeof khz, "%u.%u", (unsigned)(st->hz / 1000),
                 (unsigned)(st->hz % 1000 / 100));
        const char *const row[4] = { dwd ? "DWD" : "GYA", khz,
                                     dwd ? "Pinneberg" : "Northwood",
                                     dwd ? "Germany" : "United Kingdom" };
        list_row(b, 0, &lv_font_montserrat_32, 0xE8E8E8, row);
        lv_obj_add_event_cb(b, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static bool build(lv_obj_t *parent, int w, int h)
{
    s_h = h - 4 < WEFAX_ROWS ? h - 4 : WEFAX_ROWS;
    s_fb = heap_caps_calloc((size_t)WEFAX_W * s_h, 2, MALLOC_CAP_SPIRAM);
    if (!s_fb) return false;
    s_w = w;
    s_h_root = h;

    s_root = box(parent, 0, 0, w, h, 0x0a0e12);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);      // eats taps: no tune underneath
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

    ui_title_opens_picker(label(8, 8, &lv_font_montserrat_48, UI_COLOR_MODE_PIC_TEXT, "MODE:\nWEFAX"));
    label(10, 122, &lv_font_montserrat_24, 0xE1E1E1, "Signal");
    box(s_root, 110, 126, 190, 20, 0x1e2630);
    s_bar = box(s_root, 110, 126, 1, 20, 0x3cc85a);
    s_status = label(10, 160, &lv_font_montserrat_24, 0xE1E1E1, "Listening");

    s_lbl_station = button(10, 194, 290, "", 0x1e3250, station_cb, 0);
    button(10, 258, 140, "< Edge", 0x282c32, edge_cb, 8);
    button(160, 258, 140, "Edge >", 0x282c32, edge_cb, -8);
    // A tap is one fine step; holding repeats it.
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_obj_get_parent(button(10 + i * 150, 322, 140, i ? "Slant +" : "Slant -",
                                               0x282c32, NULL, 0));
        void *step = (void *)(intptr_t)(i ? 5 : -5);
        lv_obj_add_event_cb(b, slant_cb, LV_EVENT_SHORT_CLICKED, step);
        lv_obj_add_event_cb(b, slant_cb, LV_EVENT_LONG_PRESSED_REPEAT, step);
    }
    button(10, 386, 290, "New picture", 0x235a37, new_cb, 0);
    button(10, 450, 290, "Save to card", 0x235a37, save_cb, 0);
    s_lbl_saved = button(10, 514, 290, "", 0x282c32, saved_cb, 0);
    s_lbl_slant = label(10, 578, &lv_font_montserrat_20, 0x8090a0, "");

    s_canvas = lv_canvas_create(s_root);
    lv_canvas_set_buffer(s_canvas, s_fb, WEFAX_W, s_h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, PIC_X, 2);
    list_build(w, h);
    s_timer = lv_timer_create(timer_cb, 500, NULL);
    return true;
}

void wefax_view_set(lv_obj_t *parent, int w, int h, bool on)
{
    bool shown = s_root && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    if (on == shown) return;
    if (on) {
        if (!s_root && !build(parent, w, h)) { ui_toast("No memory for WeFax"); return; }
        lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_timer_resume(s_timer);
        s_browse = -1;
        s_gen = wefax_rx_gen() - 1;          // redraw what is there
        s_dial_before = cat_get_frequency();
        tune(wefax_mode_dial_hz());
        labels();
    } else {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
        pic_gallery_close();
        lv_timer_pause(s_timer);
        tune(s_dial_before);
    }
}
