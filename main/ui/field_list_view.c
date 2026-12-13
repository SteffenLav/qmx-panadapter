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

#define ROWS_MAX 60
#define ROW_H    72

#define FILTERS  (CAT_COUNT + 2)          // All, the categories, Cluster

static lv_obj_t *s_root, *s_title, *s_list, *s_empty, *s_btn_filter[FILTERS];
static bool      s_places;
static int       s_filter;               // 0 = all, 1..CAT_COUNT, then cluster
static int       s_rows;
static lv_timer_t *s_timer;              // runs only while a fetch is waited for

static EXT_RAM_BSS_ATTR spot_t  s_spot[SPOTS_MAX];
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

static void row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= s_rows) return;
    close_list();
    if (s_places) {
        activation_modal_prefill(s_shown_place[i].sig, s_shown_place[i].ref);
    } else {
        const air_t *a = &s_shown_air[i];
        if (page_suits(a->mode)) {
            spots_lane_tune(a->call, a->mode, a->freq_hz);
        } else {
            s_tune_later = *a;
            s_tune_ticks = 12;                       /* 3 s */
            ui_request_base_mode(false);
            lv_timer_create(tune_later_cb, 250, NULL);
        }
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

    for (int i = 0; i < FILTERS; i++)
        s_btn_filter[i] = button(s_root,
                                 !i ? "All" : i <= CAT_COUNT ? places_cat_name[i - 1] : "Cluster",
                                 130, LV_ALIGN_TOP_LEFT, i * 138, 52,
                                 filter_cb, (void *)(intptr_t)i);

    s_list = lv_obj_create(s_root);
    lv_obj_set_size(s_list, LV_PCT(100), 468);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, 132);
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
    lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    return r;
}

static int newest_first(const void *a, const void *b)
{
    int64_t x = ((const air_t *)a)->time, y = ((const air_t *)b)->time;
    return x < y ? 1 : x > y ? -1 : 0;
}

// Programme spots from the fetch, plus the cluster spots the panadapter has.
static void fill_on_air(void)
{
    static const char *const mode[] = { "", "CW", "SSB", "DIGI" };
    int cat = s_filter - 1;
    bool cluster_only = s_filter == FILTERS - 1;
    int n = cluster_only ? 0 : air_get(s_air, AIR_MAX, s_filter ? cat : -1);
    if (!s_filter || cluster_only) {
        int m = spots_get(s_spot, SPOTS_MAX);
        for (int i = 0; i < m; i++) {
            const spot_t *s = &s_spot[i];
            if (s->source != SPOT_SRC_CLUSTER) continue;
            air_t *a = &s_air[n++];
            memset(a, 0, sizeof *a);
            snprintf(a->call, sizeof a->call, "%.15s", s->call);
            snprintf(a->sig, sizeof a->sig, "Cluster");
            a->freq_hz = s->freq_hz;
            a->mode = (uint8_t)s->mode;
            a->time = s->heard_unix;
        }
    }
    qsort(s_air, (size_t)n, sizeof *s_air, newest_first);
    time_t now = time(NULL);
    for (; s_rows < n && s_rows < ROWS_MAX; ) {
        const air_t *a = &s_air[s_rows];
        s_shown_air[s_rows] = *a;
        lv_obj_t *r = new_row(s_rows++);
        char b[32];
        snprintf(b, sizeof b, "%lu.%lu", (unsigned long)(a->freq_hz / 1000),
                 (unsigned long)((a->freq_hz % 1000) / 100));
        cell(r, 8, 150, b);
        cell(r, 180, 90, a->mode <= SPOT_MODE_DIGI ? mode[a->mode] : "");
        cell(r, 290, 260, a->call);
        cell(r, 580, 160, a->sig);
        cell(r, 760, 260, a->ref);
        long age = (long)(now - (time_t)a->time) / 60;
        snprintf(b, sizeof b, "%ld min", age < 0 ? 0 : age);
        cell(r, 1040, 140, b);
    }
}

static void fill_places(char *grid, size_t grid_sz)
{
    s_rows = places_get(s_shown_place, ROWS_MAX, s_filter - 1, grid, grid_sz);
    for (int i = 0; i < s_rows; i++) {
        const place_t *p = &s_shown_place[i];
        lv_obj_t *r = new_row(i);
        char b[24], name[64];
        snprintf(b, sizeof b, "%.0f km %s", p->km, places_compass(p->deg));
        cell(r, 8, 170, b);
        cell(r, 190, 120, p->sig);
        cell(r, 320, 200, p->ref);
        places_fold(name, sizeof name, p->name);
        cell(r, 540, 660, name);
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
    char grid[10] = "", title[40];
    if (s_places) fill_places(grid, sizeof grid);
    else fill_on_air();
    if (s_places && grid[0]) snprintf(title, sizeof title, "Places near %s", grid);
    else snprintf(title, sizeof title, "%s", s_places ? "Places nearby" : "On air now");
    lv_label_set_text(s_title, title);
    if (s_rows) lv_label_set_text(s_empty, "");
    else if (s_places) lv_label_set_text(s_empty, "No places yet. Press Update (needs internet).");
    else if (s_filter == FILTERS - 1 && !spots_any_source_enabled())
        lv_label_set_text(s_empty, "Turn on the cluster in Settings first.");
    else lv_label_set_text(s_empty, places_busy() ? "Fetching..." : "Nothing here right now.");
    lv_obj_move_foreground(s_empty);
}

static void show(bool places)
{
    build();
    s_places = places;
    s_filter = 0;
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    if (!places && time(NULL) - (time_t)air_fetched_unix() > 60) fetch_now();
    fill();
}

void field_list_show_on_air(void) { show(false); }
void field_list_show_places(void) { show(true); }
