#include "field_list_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "lvgl.h"
#include "esp_attr.h"
#include "activation_modal.h"
#include "feat/places.h"
#include "places_area_modal.h"
#include "net/spots.h"
#include "spots_lane.h"
#include "storage/settings.h"
#include "ui.h"
#include "ui_theme.h"
#include "font_ui_latin.h"
#include "type_rail.h"

#define ROWS_MAX 60
#define ROW_H    72
#define ROW_PAD  12
#define COLS_MAX 6
#define RAIL_W   TYPE_RAIL_W              /* type rail on the left */
#define PANE_X   (RAIL_W + 16)            /* everything else starts here */
#define PL_ROW_H 76

/* One colour per programme so a row can be told apart from the rail. Index is
 * the filter: 0 All, 1..CAT_COUNT the programmes, last = cluster. */
#define FILTERS  TYPE_RAIL_N
#define PER_ROW  ((FILTERS + 2) / 3)

static lv_obj_t *s_root, *s_title, *s_list, *s_empty, *s_rail;
static lv_point_precise_t s_arrow_pts[ROWS_MAX][2][3];   /* shaft, head: lv_line keeps the pointer */
static bool      s_places;
static int       s_filter;               // 0 = all, 1..CAT_COUNT, then cluster
static int       s_rows;
static lv_timer_t *s_timer;              // runs only while a fetch is waited for

/* One table drives the headings and the cells, so they cannot drift apart. */
typedef struct { const char *name; int x, w; } col_t;
static const col_t k_air_cols[] = {
    {"Freq", 8, 112}, {"Mode", 126, 84}, {"Call", 218, 170},
    {"Type", 396, 112}, {"Reference", 516, 190}, {"Age", 714, 120} };   /* ends before the pane's 922 */
/* Left to right in the order a row reads: type icon and tag, name, reference,
 * distance at the right edge. The enum below is the table's index. */
static const col_t k_place_cols[] = {
    {"Type", 8, 140}, {"Name", 156, 330}, {"Reference", 494, 180},
    {"Distance", 682, 170} };
enum { AIR_FREQ, AIR_MODE, AIR_CALL, AIR_TYPE, AIR_REF, AIR_AGE };
enum { PL_TYPE, PL_NAME, PL_REF, PL_DIST };

static lv_obj_t *s_btn_col[COLS_MAX];
/* [0] on air, [1] places; kept between openings. Newest and nearest first. */
static int       s_sort[2] = { AIR_AGE, PL_DIST };
static bool      s_desc[2];

static EXT_RAM_BSS_ATTR air_t   s_air[AIR_MAX + SPOTS_MAX];
static EXT_RAM_BSS_ATTR air_t   s_shown_air[ROWS_MAX];
static EXT_RAM_BSS_ATTR place_t s_shown_place[ROWS_MAX];

static void fill(void);

static void close_list(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    places_ram_log("list closed");
}

static void close_cb(lv_event_t *e) { (void)e; close_list(); }

/* A list is opened from any page, but only the panadapter suits every spot:
 * the FT8 page stayed up on an SSB spot, and the CW page would clamp it into
 * the CW segment. So switch first and tune when the switch has happened - the
 * switch is deferred, and tune_to_spot() reads the page it is on. */
static air_t s_tune_later;
static int   s_tune_ticks;

static bool page_suits(uint8_t mode)
{
    ui_mode_t m = ui_mode_get();
    if (m == UI_MODE_PANADAPTER) return true;
    if (mode == SPOT_MODE_DIGI) return m == UI_MODE_FT8 || m == UI_MODE_RTTY;
    return mode == SPOT_MODE_CW && m == UI_MODE_CW;
}

static void tune_later_cb(lv_timer_t *t)
{
    if (ui_mode_get() != UI_MODE_PANADAPTER) {
        if (--s_tune_ticks <= 0) { lv_timer_del(t); ui_toast("Page did not change - not tuned"); }
        return;
    }
    lv_timer_del(t);
    spots_lane_tune(s_tune_later.call, s_tune_later.mode, s_tune_later.freq_hz);
}

void field_list_tune(const air_t *a)
{
    if (page_suits(a->mode)) {
        spots_lane_tune(a->call, a->mode, a->freq_hz);
    } else {
        s_tune_later = *a;
        s_tune_ticks = 12;                       /* 3 s */
        ui_request_base_mode(false);
        lv_timer_create(tune_later_cb, 250, NULL);
    }
}

static void row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= s_rows) return;
    close_list();
    if (s_places) {
        activation_modal_prefill(s_shown_place[i].sig, s_shown_place[i].ref);
    } else {
        activation_modal_hide();                      /* the tune leaves the window */
        field_list_tune(&s_shown_air[i]);
    }
}

/* Runs while the list is on screen. It redraws once when a fetch ends, whoever
 * started it. Before 2026-12-18 it was created by fetch_now() and deleted itself
 * after the first redraw; a list opened from the Activation window and fetched
 * on open stayed blank until it was closed and opened again (operator, bench1,
 * 2026-12-18). The cause was not found, so the redraw no longer depends on how
 * the fetch was started. */
static bool s_was_busy;
static void timer_cb(lv_timer_t *t)
{
    (void)t;
    bool busy = places_busy();
    bool ended = s_was_busy && !busy;
    s_was_busy = busy;
    if (ended) fill();
}

static void timer_ensure(void)
{
    if (!s_timer) { s_was_busy = places_busy(); s_timer = lv_timer_create(timer_cb, 500, NULL); }
}

static void fetch_now(void)
{
    const char *why = s_places ? places_update() : air_update();
    if (why) { ui_toast(why); return; }
    ui_toast("Fetching...");
    timer_ensure();
}

static lv_obj_t *s_btn_area;
static void area_cb(lv_event_t *e) { (void)e; places_area_modal_show(); }

static void update_cb(lv_event_t *e)
{
    (void)e;
    if (!s_places) spots_request_refresh();      // the cluster part
    fetch_now();
}

static void filter_cb(lv_event_t *e)
{
    s_filter = (int)(intptr_t)lv_event_get_user_data(e);
    fill();
}

static void sort_cb(lv_event_t *e)
{
    int c = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_sort[s_places] == c) s_desc[s_places] = !s_desc[s_places];
    else { s_sort[s_places] = c; s_desc[s_places] = false; }
    fill();
}

static void headings(void)
{
    const col_t *col = s_places ? k_place_cols : k_air_cols;
    int n = s_places ? 4 : 6;
    for (int i = 0; i < COLS_MAX; i++) {
        lv_obj_t *b = s_btn_col[i];
        if (i >= n) { lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_clear_flag(b, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(b, col[i].w);
        /* list pad 4 + row pad, less the 8 the label sits in from the edge */
        lv_obj_set_x(b, PANE_X + 4 + ROW_PAD + col[i].x - 8);
        bool on = s_sort[s_places] == i;
        lv_obj_set_style_bg_color(b, lv_color_hex(on ? UI_COLOR_PRIMARY : 0x333a42), 0);
        char t[32];
        snprintf(t, sizeof t, "%s%s%s", col[i].name, on ? " " : "",
                 !on ? "" : s_desc[s_places] ? LV_SYMBOL_DOWN : LV_SYMBOL_UP);
        lv_label_set_text(lv_obj_get_child(b, 0), t);
    }
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int w, lv_align_t al,
                        int x, int y, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, 72);
    lv_obj_align(b, al, x, y);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_center(l);
    return b;
}

static void build(void)
{
    if (s_root) return;
    s_root = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_root, 0, 0);
    lv_obj_set_style_radius(s_root, 0, 0);
    lv_obj_set_style_pad_all(s_root, 16, 0);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

    s_title = lv_label_create(s_root);
    lv_obj_set_style_text_font(s_title, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(s_title, lv_color_hex(0xffffff), 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_LEFT, PANE_X, 0);

    s_rail = type_rail_build(s_root, filter_cb);

    for (int i = 0; i < COLS_MAX; i++) {
        lv_obj_t *b = button(s_root, "", 100, LV_ALIGN_TOP_LEFT, 0, 46,
                             sort_cb, (void *)(intptr_t)i);
        lv_obj_set_height(b, 50);
        lv_obj_set_style_pad_hor(b, 8, 0);
        lv_obj_align(lv_obj_get_child(b, 0), LV_ALIGN_LEFT_MID, 0, 0);
        s_btn_col[i] = b;
    }

    s_list = lv_obj_create(s_root);
    lv_obj_set_size(s_list, 1248 - PANE_X, 500);
    lv_obj_set_pos(s_list, PANE_X, 104);
    lv_obj_set_style_bg_color(s_list, lv_color_hex(0x12161c), 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_pad_all(s_list, 4, 0);
    lv_obj_set_style_pad_row(s_list, 4, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);

    s_empty = lv_label_create(s_root);
    lv_obj_set_style_text_font(s_empty, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_empty, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align(s_empty, LV_ALIGN_CENTER, RAIL_W / 2, 0);

    lv_obj_t *bu = button(s_root, LV_SYMBOL_REFRESH "  Update", 200, LV_ALIGN_BOTTOM_RIGHT, -432, 0, update_cb, NULL);
    lv_obj_set_style_bg_color(bu, lv_color_hex(UI_COLOR_SUCCESS), 0);
    s_btn_area = button(s_root, LV_SYMBOL_GPS "  Area", 200, LV_ALIGN_BOTTOM_RIGHT, -216, 0, area_cb, NULL);
    lv_obj_set_style_bg_color(s_btn_area, lv_color_hex(0x9a7418), 0);
    lv_obj_t *bc = button(s_root, LV_SYMBOL_CLOSE "  Close", 200, LV_ALIGN_BOTTOM_RIGHT, 0, 0, close_cb, NULL);
    lv_obj_set_style_bg_color(bc, lv_color_hex(0x333a42), 0);
}

static void cell(lv_obj_t *row, int x, int w, const char *text)
{
    lv_obj_t *l = lv_label_create(row);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_width(l, w);
    lv_obj_set_height(l, 30);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, x, 0);
}

static lv_obj_t *new_row(int i)
{
    lv_obj_t *r = lv_btn_create(s_list);
    lv_obj_set_size(r, LV_PCT(100), ROW_H);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x252b33), 0);
    lv_obj_set_style_radius(r, 6, 0);
    lv_obj_set_style_pad_hor(r, ROW_PAD, 0);
    lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    return r;
}

static int newest_first(const void *a, const void *b)
{
    int64_t x = ((const air_t *)a)->time, y = ((const air_t *)b)->time;
    return x < y ? 1 : x > y ? -1 : 0;
}

static int air_cmp(const void *a, const void *b)
{
    const air_t *x = a, *y = b;
    int c = 0;
    switch (s_sort[0]) {
    case AIR_FREQ: c = (x->freq_hz > y->freq_hz) - (x->freq_hz < y->freq_hz); break;
    case AIR_MODE: c = x->mode - y->mode; break;
    case AIR_CALL: c = strcmp(x->call, y->call); break;
    case AIR_TYPE: c = strcmp(x->sig, y->sig); break;
    case AIR_REF:  c = strcmp(x->ref, y->ref); break;
    default:       c = newest_first(a, b); break;       // youngest age first
    }
    if (!c) return newest_first(a, b);
    return s_desc[0] ? -c : c;
}

static int place_cmp(const void *a, const void *b)
{
    const place_t *x = a, *y = b;
    int near = (x->km > y->km) - (x->km < y->km), c = 0;
    switch (s_sort[1]) {
    case PL_TYPE: c = strcmp(x->sig, y->sig); break;
    case PL_REF:  c = strcmp(x->ref, y->ref); break;
    case PL_NAME: c = strcmp(x->name, y->name); break;
    default:      c = near; break;
    }
    if (!c) return near;
    return s_desc[1] ? -c : c;
}

// Programme spots from the fetch, plus the cluster spots the panadapter has,
// newest first. filter: 0 = all, 1..CAT_COUNT a programme, CAT_COUNT + 1 the
// cluster only. out holds AIR_MAX + SPOTS_MAX.
int field_list_air_rows(air_t *out, int filter)
{
    int cat = filter - 1;
    bool cluster_only = filter == FILTERS - 1;
    int n = cluster_only ? 0 : air_get(out, AIR_MAX, filter ? cat : -1);
    if (!filter || cluster_only) {
        static EXT_RAM_BSS_ATTR spot_t spot[SPOTS_MAX];
        int m = spots_get(spot, SPOTS_MAX);
        for (int i = 0; i < m; i++) {
            const spot_t *s = &spot[i];
            if (s->source != SPOT_SRC_CLUSTER) continue;
            air_t *a = &out[n++];
            memset(a, 0, sizeof *a);
            snprintf(a->call, sizeof a->call, "%.15s", s->call);
            snprintf(a->sig, sizeof a->sig, "Cluster");
            a->freq_hz = s->freq_hz;
            a->mode = (uint8_t)s->mode;
            a->time = s->heard_unix;
        }
    }
    qsort(out, (size_t)n, sizeof *out, newest_first);
    return n;
}

// The newest ROWS_MAX are picked first; a heading then orders those rows.
static void fill_on_air(void)
{
    static const char *const mode[] = { "", "CW", "SSB", "DIGI" };
    int n = field_list_air_rows(s_air, s_filter);
    if (n > ROWS_MAX) n = ROWS_MAX;
    memcpy(s_shown_air, s_air, (size_t)n * sizeof *s_air);
    qsort(s_shown_air, (size_t)n, sizeof *s_shown_air, air_cmp);
    time_t now = time(NULL);
    while (s_rows < n) {
        const air_t *a = &s_shown_air[s_rows];
        lv_obj_t *r = new_row(s_rows++);
        char t[6][32];
        long age = (long)(now - (time_t)a->time) / 60;
        snprintf(t[0], sizeof t[0], "%lu.%lu", (unsigned long)(a->freq_hz / 1000),
                 (unsigned long)((a->freq_hz % 1000) / 100));
        snprintf(t[1], sizeof t[1], "%s", a->mode <= SPOT_MODE_DIGI ? mode[a->mode] : "");
        snprintf(t[2], sizeof t[2], "%s", a->call);
        snprintf(t[3], sizeof t[3], "%s", a->sig);
        snprintf(t[4], sizeof t[4], "%s", a->ref);
        snprintf(t[5], sizeof t[5], "%ld min", age < 0 ? 0 : age);
        for (int c = 0; c < 6; c++) cell(r, k_air_cols[c].x, k_air_cols[c].w, t[c]);
    }
}

/* Arrow in a small round dial: the bearing from us to the place, north up. */
static void bearing_dial(lv_obj_t *row, int idx, float deg, uint32_t col)
{
    lv_obj_t *d = lv_obj_create(row);
    lv_obj_set_size(d, 56, 56);
    lv_obj_align(d, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(d, lv_color_hex(0x0e151d), 0);
    lv_obj_set_style_border_width(d, 2, 0);
    lv_obj_set_style_border_color(d, lv_color_hex(0x3a4857), 0);
    lv_obj_set_style_pad_all(d, 0, 0);
    lv_obj_clear_flag(d, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    float a = deg * 3.14159265f / 180.f, dx = sinf(a), dy = -cosf(a), px = -dy, py = dx;
    const float c = 26.f;                         /* inside the 2 px border */
    lv_point_precise_t (*pt)[3] = s_arrow_pts[idx];
    pt[0][0].x = (lv_value_precise_t)(c - 11 * dx); pt[0][0].y = (lv_value_precise_t)(c - 11 * dy);
    pt[0][1].x = (lv_value_precise_t)(c + 15 * dx); pt[0][1].y = (lv_value_precise_t)(c + 15 * dy);
    pt[1][0].x = (lv_value_precise_t)(c + 15 * dx - 9 * dx + 7 * px); pt[1][0].y = (lv_value_precise_t)(c + 15 * dy - 9 * dy + 7 * py);
    pt[1][1] = pt[0][1];
    pt[1][2].x = (lv_value_precise_t)(c + 15 * dx - 9 * dx - 7 * px); pt[1][2].y = (lv_value_precise_t)(c + 15 * dy - 9 * dy - 7 * py);
    for (int k = 0; k < 2; k++) {
        lv_obj_t *ln = lv_line_create(d);
        lv_line_set_points(ln, pt[k], k ? 3 : 2);
        lv_obj_set_style_line_width(ln, 4, 0);
        lv_obj_set_style_line_rounded(ln, true, 0);
        lv_obj_set_style_line_color(ln, lv_color_hex(col), 0);
    }
}

static lv_obj_t *place_label(lv_obj_t *row, const lv_font_t *f, uint32_t col,
                             lv_align_t al, int x, int y, int w, const char *t)
{
    lv_obj_t *l = lv_label_create(row);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_align(l, al, x, y);
    return l;
}

static void fill_places(char *grid, size_t grid_sz)
{
    bool mi = settings_get_distance_in_miles();       /* the drawer's unit choice */
    s_rows = places_get(s_shown_place, ROWS_MAX, s_filter - 1, grid, grid_sz);
    qsort(s_shown_place, (size_t)s_rows, sizeof *s_shown_place, place_cmp);
    for (int i = 0; i < s_rows; i++) {
        const place_t *p = &s_shown_place[i];
        int cat = places_category(p->sig);
        uint32_t col = type_rail_color(cat + 1);
        lv_obj_t *r = new_row(i);
        lv_obj_set_height(r, PL_ROW_H);
        lv_obj_set_style_pad_ver(r, 0, 0);
        lv_obj_set_style_bg_color(r, lv_color_hex(0x1a222b), 0);
        lv_obj_set_style_border_width(r, 6, 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(col), 0);
        char name[sizeof p->name], d[16];
        places_fold(name, sizeof name, p->name);
        float v = mi ? p->km * 0.621371f : p->km;
        if (v < 10.f) snprintf(d, sizeof d, "%.1f %s", v, mi ? "mi" : "km");
        else snprintf(d, sizeof d, "%.0f %s", v, mi ? "mi" : "km");
        int nw = 1248 - PANE_X - 8 - 2 * ROW_PAD - 6 - 190 - 68 - 46;
        lv_obj_t *ic = lv_label_create(r);
        lv_label_set_text(ic, type_rail_icon(cat + 1));
        lv_obj_set_style_text_font(ic, &font_ui_icons_28, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(col), 0);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 6, 0);
        place_label(r, &font_ui_latin_24, 0xffffff, LV_ALIGN_TOP_LEFT, 52, 8, nw, name);
        place_label(r, &lv_font_montserrat_20, col, LV_ALIGN_BOTTOM_LEFT, 52, -6, 100, p->sig);
        place_label(r, &lv_font_montserrat_20, UI_COLOR_TEXT_SECONDARY, LV_ALIGN_BOTTOM_LEFT, 156, -6, 220, p->ref);
        place_label(r, &lv_font_montserrat_28, 0xffffff, LV_ALIGN_TOP_RIGHT, -68, 6, 130, d);
        lv_obj_set_style_text_align(lv_obj_get_child(r, -1), LV_TEXT_ALIGN_RIGHT, 0);
        place_label(r, &lv_font_montserrat_20, UI_COLOR_TEXT_SECONDARY, LV_ALIGN_BOTTOM_RIGHT, -68, -6, 130, places_compass(p->deg));
        lv_obj_set_style_text_align(lv_obj_get_child(r, -1), LV_TEXT_ALIGN_RIGHT, 0);
        bearing_dial(r, i, p->deg, col);
    }
}

static void fill(void)
{
    lv_obj_clean(s_list);
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    s_rows = 0;
    type_rail_select(s_rail, s_filter, true, !s_places);
    if (s_places) lv_obj_clear_flag(s_btn_area, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_btn_area, LV_OBJ_FLAG_HIDDEN);
    headings();
    char grid[10] = "", title[40];
    if (s_places) fill_places(grid, sizeof grid);
    else fill_on_air();
    if (s_places && grid[0]) snprintf(title, sizeof title, "Places near %s", grid);
    else snprintf(title, sizeof title, "%s", s_places ? "Places nearby" : "On air now");
    lv_label_set_text(s_title, title);
    if (s_rows) lv_label_set_text(s_empty, "");
    else if (s_places && places_get(s_shown_place, 1, -1, NULL, 0))
        lv_label_set_text(s_empty, "None of this type nearby.");
    else if (s_places) lv_label_set_text(s_empty, "No places yet. Press Update (needs internet).");
    else if (s_filter == FILTERS - 1 && !spots_any_source_enabled())
        lv_label_set_text(s_empty, "Turn on the cluster in Settings first.");
    else lv_label_set_text(s_empty, places_busy() ? "Fetching..." : "Nothing here right now.");
    lv_obj_move_foreground(s_empty);
    if (s_places) places_ram_log("list filled");
}

static void show(bool places, int filter)
{
    if (places) places_ram_log("list open, before");
    build();
    s_places = places;
    s_filter = filter >= 0 && filter <= CAT_COUNT ? filter : 0;
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    timer_ensure();
    if (!places && time(NULL) - (time_t)air_fetched_unix() > 60) fetch_now();
    /* Places: nothing stored for the operator's grid (no file on the SD card, or a
     * new grid) - fetch it now, as On air does. Before 2026-12-18 only the Update
     * button did, so a fresh grid showed an empty page. A failed fetch (no WiFi,
     * no grid) is toasted by fetch_now() and tried again at the next open. */
    else if (places && !places_busy() && !places_get(s_shown_place, 1, -1, NULL, 0)) fetch_now();
    fill();
}

void field_list_show_on_air(void) { show(false, 0); }
void field_list_refresh(void)
{
    if (s_root && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) fill();
}
void field_list_show_places(const char *sig)
{
    show(true, sig ? places_category(sig) + 1 : 0);
}
