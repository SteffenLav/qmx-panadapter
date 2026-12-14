#include "field_list_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "lvgl.h"
#include "esp_attr.h"
#include "activation_modal.h"
#include "feat/places.h"
#include "net/spots.h"
#include "spots_lane.h"
#include "ui.h"
#include "ui_theme.h"
#include "font_ui_latin.h"

#define ROWS_MAX 60
#define ROW_H    72
#define ROW_PAD  12
#define COLS_MAX 6

#define FILTERS  (CAT_COUNT + 2)          // All, the Activation buttons, Cluster
#define PER_ROW  ((FILTERS + 2) / 3)

static lv_obj_t *s_root, *s_title, *s_list, *s_empty, *s_btn_filter[FILTERS];
static bool      s_places;
static int       s_filter;               // 0 = all, 1..CAT_COUNT, then cluster
static int       s_rows;
static lv_timer_t *s_timer;              // runs only while a fetch is waited for

/* One table drives the headings and the cells, so they cannot drift apart. */
typedef struct { const char *name; int x, w; } col_t;
static const col_t k_air_cols[] = {
    {"Freq", 8, 150}, {"Mode", 180, 100}, {"Call", 290, 270},
    {"Type", 580, 170}, {"Reference", 760, 270}, {"Age", 1040, 150} };
static const col_t k_place_cols[] = {
    {"Distance", 8, 170}, {"Type", 190, 120}, {"Reference", 320, 210},
    {"Name", 540, 660} };
enum { AIR_FREQ, AIR_MODE, AIR_CALL, AIR_TYPE, AIR_REF, AIR_AGE };
enum { PL_DIST, PL_TYPE, PL_REF, PL_NAME };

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
        field_list_tune(&s_shown_air[i]);
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    if (places_busy()) return;
    lv_timer_del(s_timer);
    s_timer = NULL;
    fill();
}

static void fetch_now(void)
{
    const char *why = s_places ? places_update() : air_update();
    if (why) { ui_toast(why); return; }
    ui_toast("Fetching...");
    if (!s_timer) s_timer = lv_timer_create(timer_cb, 500, NULL);
}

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
        lv_obj_set_x(b, 4 + ROW_PAD + col[i].x - 8);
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
    lv_obj_align(s_title, LV_ALIGN_TOP_LEFT, 0, 0);

    for (int i = 0; i < FILTERS; i++) {
        char label[24] = "All";
        if (i == FILTERS - 1) snprintf(label, sizeof label, "Cluster");
        else if (i) snprintf(label, sizeof label, "%s%s%s", places_cat_name[i - 1],
                             places_cat_word[i - 1][0] ? "\n" : "", places_cat_word[i - 1]);
        s_btn_filter[i] = button(s_root, label, 148, LV_ALIGN_TOP_LEFT,
                                 (i % PER_ROW) * 156, 42 + (i / PER_ROW) * 66,
                                 filter_cb, (void *)(intptr_t)i);
        lv_obj_set_height(s_btn_filter[i], 62);
        lv_obj_set_style_text_align(lv_obj_get_child(s_btn_filter[i], 0),
                                    LV_TEXT_ALIGN_CENTER, 0);
    }

    for (int i = 0; i < COLS_MAX; i++) {
        lv_obj_t *b = button(s_root, "", 100, LV_ALIGN_TOP_LEFT, 0, 242,
                             sort_cb, (void *)(intptr_t)i);
        lv_obj_set_height(b, 50);
        lv_obj_set_style_pad_hor(b, 8, 0);
        lv_obj_align(lv_obj_get_child(b, 0), LV_ALIGN_LEFT_MID, 0, 0);
        s_btn_col[i] = b;
    }

    s_list = lv_obj_create(s_root);
    lv_obj_set_size(s_list, LV_PCT(100), 314);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, 298);
    lv_obj_set_style_bg_color(s_list, lv_color_hex(0x12161c), 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_pad_all(s_list, 4, 0);
    lv_obj_set_style_pad_row(s_list, 4, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);

    s_empty = lv_label_create(s_root);
    lv_obj_set_style_text_font(s_empty, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_empty, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align(s_empty, LV_ALIGN_CENTER, 0, 0);

    button(s_root, "Update", 240, LV_ALIGN_BOTTOM_LEFT, 40, 0, update_cb, NULL);
    button(s_root, "Close", 240, LV_ALIGN_BOTTOM_RIGHT, -40, 0, close_cb, NULL);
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

static void fill_places(char *grid, size_t grid_sz)
{
    s_rows = places_get(s_shown_place, ROWS_MAX, s_filter - 1, grid, grid_sz);
    qsort(s_shown_place, (size_t)s_rows, sizeof *s_shown_place, place_cmp);
    for (int i = 0; i < s_rows; i++) {
        const place_t *p = &s_shown_place[i];
        lv_obj_t *r = new_row(i);
        char b[24], name[sizeof p->name];
        snprintf(b, sizeof b, "%.0f km %s", p->km, places_compass(p->deg));
        places_fold(name, sizeof name, p->name);
        const char *t[4] = { b, p->sig, p->ref, name };
        for (int c = 0; c < 4; c++) cell(r, k_place_cols[c].x, k_place_cols[c].w, t[c]);
        // The name is the one cell that needs more than ASCII.
        lv_obj_set_style_text_font(lv_obj_get_child(r, PL_NAME), &font_ui_latin_24, 0);
    }
}

static void fill(void)
{
    lv_obj_clean(s_list);
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    s_rows = 0;
    for (int i = 0; i < FILTERS; i++) {
        lv_obj_set_style_bg_color(s_btn_filter[i],
                                  lv_color_hex(i == s_filter ? UI_COLOR_PRIMARY : 0x333a42), 0);
    }
    if (s_places) lv_obj_add_flag(s_btn_filter[FILTERS - 1], LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(s_btn_filter[FILTERS - 1], LV_OBJ_FLAG_HIDDEN);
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
}

static void show(bool places, int filter)
{
    build();
    s_places = places;
    s_filter = filter >= 0 && filter <= CAT_COUNT ? filter : 0;
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    if (!places && time(NULL) - (time_t)air_fetched_unix() > 60) fetch_now();
    fill();
}

void field_list_show_on_air(void) { show(false, 0); }
void field_list_show_places(const char *sig)
{
    show(true, sig ? places_category(sig) + 1 : 0);
}
