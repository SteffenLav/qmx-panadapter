// FT8/FT4 Roster window - issue 25 (Dan AD8LV). See ft8_roster_modal.h.
//
// Its own window because the Options window was full (operator, 2026-12-05).
// Slice 1 squeezed a 228 px roster column into Options with labels cut to fit
// ("Only wanted"); slice 2 needed three more rows and there was one. Here the
// labels say what they do in full, and later slices (Wavelog, US state) have
// room.
//
// Rows are built with the Options window's own helpers so they look and hit
// the same: ft8_modal_labeled_checkbox() (31 px box + a label that toggles it)
// and ft8_modal_dropdown_open_cb(). Same 54 px row pitch.
//
// Label widths, tools/measure_label.py at montserrat_24: "Only wanted
// entities" 253.9, "RR73 counts as CQ" 229.8, "LoTW users only" 199.9 px -
// all inside the 440 px left column with the ~52 px checkbox. Summary lines
// in a 340 px column, widest "LoTW users 66560" 222.4 px.

#include "ft8_roster_modal.h"
#include "ft8_filter_modal.h"
#include "ui_theme.h"
#include "settings.h"
#include "adif/award.h"
#include "adif/lotw_act.h"
#include "adif/wavelog_pull.h"
#include "adif/subdiv.h"
#include "cat/cat.h"
#include "lvgl.h"
#include "esp_log.h"
#include <stdio.h>
#include <time.h>

static const char *TAG = "ft8_roster";

static lv_obj_t   *s_modal;
static lv_obj_t   *s_cb_only;
static lv_obj_t   *s_dd_wanted;
static lv_obj_t   *s_dd_count;
static lv_obj_t   *s_cb_new;
static lv_obj_t   *s_cb_lotw;
static lv_obj_t   *s_cb_rr73;
static lv_obj_t   *s_cb_wavelog;
static lv_obj_t   *s_lbl_sum;
static lv_obj_t   *s_btn_sub[SUBDIV_GROUPS];   // checkable, one per State group
static lv_timer_t *s_timer;     // refreshes the summary while open (list loading)
static bool        s_open;

static uint8_t sub_mask_from_buttons(void)
{
    uint8_t m = 0;
    for (int g = 0; g < SUBDIV_GROUPS; g++)
        if (s_btn_sub[g] && lv_obj_has_state(s_btn_sub[g], LV_STATE_CHECKED)) m |= (uint8_t)(1u << g);
    return m;
}

/* Worked, confirmed, where the confirmations came from, and the LoTW user
 * list. For the band on the dial when Count is "This band", else Mixed. The
 * list line follows the CHECKBOX, not the saved setting: the list is only
 * downloaded while the saved setting is on, so a box ticked but not yet saved
 * reads "save to load". A failed fetch keeps an older list, so "failed" shows
 * only when there is no list at all. */
static void summary_refresh(int64_t catch_up_us)
{
    if (!s_lbl_sum) return;
    bool band_mode = lv_dropdown_get_selected(s_dd_count) == 1;
    int band = band_mode ? award_band_for_hz(cat_get_frequency()) : AWARD_BAND_ANY;
    // 50 ms only when the window opens. The 2 s timer passes 0: the list's
    // own redraw advances the table, and 50 ms of LVGL time every 2 s is not
    // free on core 0 (project_core0_cpu_budget).
    if (catch_up_us > 0) award_tick(catch_up_us);
    award_summary_t sm;
    award_summary(band, &sm);

    char src[32];
    if (sm.ref_loaded && sm.ref_time > 0) {
        time_t t = (time_t)sm.ref_time;
        struct tm tm;
        gmtime_r(&t, &tm);
        strftime(src, sizeof src, (sm.ref_flags & AWARD_SRC_WAVELOG) ? "Wavelog %d %b"
                                                                     : "LoTW report %d %b", &tm);
    } else if (sm.ref_loaded) {
        snprintf(src, sizeof src, (sm.ref_flags & AWARD_SRC_WAVELOG) ? "Wavelog loaded"
                                                                     : "LoTW report loaded");
    } else {
        snprintf(src, sizeof src, "No LoTW report");
    }

    char users[32];
    lotw_act_status_t ls;
    lotw_act_status(&ls);
    bool ticked = lv_obj_has_state(s_cb_lotw, LV_STATE_CHECKED);
    if (ls.loaded)                          snprintf(users, sizeof users, "LoTW users %d", ls.calls);
    else if (!ticked)                       snprintf(users, sizeof users, "LoTW users: off");
    else if (!settings_get_roster_lotw_only()) snprintf(users, sizeof users, "LoTW users: save");
    else if (ls.error[0])                   snprintf(users, sizeof users, "LoTW users: failed");
    else                                    snprintf(users, sizeof users, "LoTW users: loading");

    /* Wavelog, by the same rule as the LoTW line: the checkbox, then the saved
     * setting, then the last attempt. A failure prints the reason itself
     * (wraps to up to three lines in the 380 px column): "failed" alone would
     * leave the operator guessing whether it is the URL, key or station. */
    char wl[128];
    wavelog_pull_status_t ws;
    wavelog_pull_status(&ws);
    bool wl_ticked = lv_obj_has_state(s_cb_wavelog, LV_STATE_CHECKED);
    if (ws.busy)                             snprintf(wl, sizeof wl, "Wavelog: pulling");
    else if (ws.when && !ws.ok)              snprintf(wl, sizeof wl, "Wavelog failed: %s", ws.msg);
    else if (!wl_ticked)                     snprintf(wl, sizeof wl, "Wavelog: off");
    else if (!settings_get_roster_wavelog()) snprintf(wl, sizeof wl, "Wavelog: save");
    else if (ws.when)                        snprintf(wl, sizeof wl, "Wavelog: %d rows", ws.rows);
    else                                     snprintf(wl, sizeof wl, "Wavelog: waiting");

    /* States, worked/confirmed per group the BUTTONS chase (live, like the
     * LoTW line follows its checkbox). A reference loaded before the table
     * carried states counts for entities only: say so, the operator has to
     * load it again. */
    char sub[160];
    uint8_t mask = sub_mask_from_buttons();
    if (!mask) {
        snprintf(sub, sizeof sub, "States: off");
    } else if (sm.ref_loaded && !sm.ref_has_sub) {
        snprintf(sub, sizeof sub, "States: load report again");
    } else {
        int n = snprintf(sub, sizeof sub, "States wkd/cfm:\n");
        for (int g = 0; g < SUBDIV_GROUPS && n < (int)sizeof sub; g++) {
            if (!(mask & (1u << g))) continue;
            n += snprintf(sub + n, sizeof sub - n, "%s %d/%d  ", subdiv_group_name(g),
                          sm.sub_worked[g], sm.sub_confirmed[g]);
        }
    }

    const char *scope = band_mode ? "This band" : "All bands";
    if (!sm.own_ready)
        lv_label_set_text_fmt(s_lbl_sum, "%s\nReading log...\n\n%s\n%s\n%s", scope, src, users, wl);
    else
        lv_label_set_text_fmt(s_lbl_sum, "%s\n%d worked\n%d confirmed\n%s\n%s\n%s\n%s",
                              scope, sm.worked, sm.confirmed, src, users, wl, sub);
}

static void changed_cb(lv_event_t *e)
{
    (void)e;
    summary_refresh(0);
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    summary_refresh(0);
}

static void close_modal(void)
{
    if (!s_open) return;
    if (s_timer) { lv_timer_delete(s_timer); s_timer = NULL; }
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    s_open = false;
}

static void save_cb(lv_event_t *e)
{
    (void)e;
    // Only the roster fields; everything else as saved (the Options window
    // underneath does the same the other way round).
    SETTINGS_ON_HEAP(cur);
    settings_load_all(cur);
    ft8_filters_t f = cur->ft8_filters;
    f.roster_only_wanted = lv_obj_has_state(s_cb_only, LV_STATE_CHECKED);
    f.roster_wanted      = (uint8_t)lv_dropdown_get_selected(s_dd_wanted);
    f.roster_band_mode   = (uint8_t)lv_dropdown_get_selected(s_dd_count);
    f.roster_new_calls   = lv_obj_has_state(s_cb_new, LV_STATE_CHECKED);
    f.roster_lotw_only   = lv_obj_has_state(s_cb_lotw, LV_STATE_CHECKED);
    f.roster_rr73_cq     = lv_obj_has_state(s_cb_rr73, LV_STATE_CHECKED);
    f.roster_wavelog     = lv_obj_has_state(s_cb_wavelog, LV_STATE_CHECKED);
    f.roster_sub_groups  = sub_mask_from_buttons();
    settings_set_ft8_filters(&f);
    // Save with the box ticked pulls now, also when it was on already: Save is
    // how the operator refreshes after logging QSOs elsewhere.
    if (f.roster_wavelog) wavelog_pull_request();
    ESP_LOGI(TAG, "saved roster: only_wanted=%d wanted=%d band_mode=%d new_calls=%d lotw_only=%d rr73_cq=%d wavelog=%d sub_groups=0x%02x",
             f.roster_only_wanted, f.roster_wanted, f.roster_band_mode,
             f.roster_new_calls, f.roster_lotw_only, f.roster_rr73_cq, f.roster_wavelog,
             f.roster_sub_groups);
    close_modal();
}

static void cancel_cb(lv_event_t *e)
{
    (void)e;
    close_modal();
}

/* Layout (operator 2026-12-06: "crammed drop downs and boxes + Save Cancel
 * far away from the rest"), the same treatment as the Options window:
 *   left column   seven rows at a 68 px pitch (was 54). Dropdown rows are
 *                 50 px tall, so 54 left 4 px between the two dropdowns;
 *                 68 leaves 18. No font is reduced.
 *   right column  the summary on top, then Save | Cancel beside the last two
 *                 rows, as tall as those two rows - next to the controls,
 *                 not in the far corner.
 * ROW_Y is a checkbox's top edge; a dropdown row is centred on the same
 * line (50 px dropdown vs the 31 px box: -9). */
#define RW_ROW_Y(r)  (56 + (r) * 68)
#define RW_LBL_X     43      /* where ft8_modal_labeled_checkbox puts its text */
#define RW_DD_X      180     /* "Wanted:" is 104.2 px at montserrat_24 */
#define RW_RIGHT_X   480
#define RW_RIGHT_W   380     /* 860 content width - RW_RIGHT_X */
/* Issue 25 item 1: one checkable button per State group under the seven
 * rows, across the full 860 px. 8 x 100 + 7 x 8 = 856. 100 x 80 px is
 * 8.7 x 6.9 mm: wide, like the 140 px buttons the 8 mm rule accepts where
 * height is tight (feedback_touch_target_minimum_8mm). Codes at
 * montserrat_32 are 45-52 px. Heading "Chase States/provinces in:" 318.8 px. */
#define RW_SUB_LBL_Y 518
#define RW_SUB_BTN_Y 556
#define RW_SUB_BTN_W 100
#define RW_SUB_BTN_H 80
#define RW_SUB_GAP   8

static lv_obj_t *make_dropdown(lv_obj_t *panel, const char *label, const char *opts, int y)
{
    lv_obj_t *dd = lv_dropdown_create(panel);
    lv_dropdown_set_options(dd, opts);
    lv_obj_set_width(dd, 260);
    lv_obj_align(dd, LV_ALIGN_TOP_LEFT, RW_DD_X, y - 9);
    lv_obj_set_style_text_font(dd, &lv_font_montserrat_24, 0);
    lv_obj_set_style_bg_color(dd, lv_color_hex(UI_COLOR_KEY_BG), 0);
    lv_obj_set_style_border_color(dd, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_text_color(dd, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(dd, ft8_modal_dropdown_open_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(dd, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_t *l = lv_label_create(panel);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    // Left-aligned with the checkbox labels, centred on the dropdown.
    lv_obj_align_to(l, dd, LV_ALIGN_OUT_LEFT_MID, 0, 0);
    lv_obj_set_x(l, RW_LBL_X);
    return dd;
}

static lv_obj_t *make_button(lv_obj_t *panel, const char *text, uint32_t col, lv_event_cb_t cb,
                             int x, int y, int w, int h)
{
    lv_obj_t *b = lv_btn_create(panel);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
    lv_obj_center(l);
    return b;
}

static void build(void)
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
    // State buttons end at RW_SUB_BTN_Y + RW_SUB_BTN_H = 636, + 2x20 pad +
    // 2x2 border = 680 of the 720 px screen.
    lv_obj_set_size(panel, 900, 680);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 10, 0);
    lv_obj_set_style_pad_all(panel, 20, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Roster - which stations the list shows");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *l;
    s_cb_only = ft8_modal_labeled_checkbox(panel, "Only wanted entities", 4, RW_ROW_Y(0), &l);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    s_dd_wanted = make_dropdown(panel, "Wanted:", "New entity\nNot confirmed", RW_ROW_Y(1));
    s_dd_count  = make_dropdown(panel, "Count:",  "Mixed bands\nThis band",    RW_ROW_Y(2));
    s_cb_new  = ft8_modal_labeled_checkbox(panel, "Also new calls", 4, RW_ROW_Y(3), &l);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    s_cb_lotw = ft8_modal_labeled_checkbox(panel, "LoTW users only", 4, RW_ROW_Y(4), &l);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(s_cb_lotw, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    s_cb_rr73 = ft8_modal_labeled_checkbox(panel, "RR73 counts as CQ", 4, RW_ROW_Y(5), &l);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    // 353.8 px at montserrat_24: ends at x=397, the right column starts at 480.
    s_cb_wavelog = ft8_modal_labeled_checkbox(panel, "Confirmations from Wavelog", 4, RW_ROW_Y(6), &l);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(s_cb_wavelog, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_lbl_sum = lv_label_create(panel);
    lv_obj_set_width(s_lbl_sum, RW_RIGHT_W);
    lv_obj_set_style_text_font(s_lbl_sum, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_sum, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_align(s_lbl_sum, LV_ALIGN_TOP_LEFT, RW_RIGHT_X, RW_ROW_Y(0));
    lv_label_set_text(s_lbl_sum, "");

    lv_obj_t *sh = lv_label_create(panel);
    lv_label_set_text(sh, "Chase States/provinces in:");
    lv_obj_set_style_text_font(sh, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(sh, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align(sh, LV_ALIGN_TOP_LEFT, 4, RW_SUB_LBL_Y);
    for (int g = 0; g < SUBDIV_GROUPS; g++) {
        lv_obj_t *b = lv_btn_create(panel);
        lv_obj_set_size(b, RW_SUB_BTN_W, RW_SUB_BTN_H);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, g * (RW_SUB_BTN_W + RW_SUB_GAP), RW_SUB_BTN_Y);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CHECKABLE);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(UI_COLOR_KEY_BG), 0);
        lv_obj_set_style_border_color(b, lv_color_hex(UI_COLOR_BORDER), 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(UI_COLOR_PRIMARY), LV_STATE_CHECKED);
        lv_obj_set_style_border_color(b, lv_color_hex(UI_COLOR_PRIMARY_BORDER), LV_STATE_CHECKED);
        lv_obj_add_event_cb(b, changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_t *t = lv_label_create(b);
        lv_label_set_text(t, subdiv_group_name(g));
        lv_obj_set_style_text_font(t, &lv_font_montserrat_32, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(UI_COLOR_TEXT), 0);
        lv_obj_center(t);
        s_btn_sub[g] = b;
    }

    // Save | Cancel span the last two rows (RR73, Wavelog), measured from the
    // widgets. That leaves the summary rows 0-4 (340 px, ~11 lines).
    lv_obj_update_layout(panel);
    const int by = lv_obj_get_y(s_cb_rr73);
    const int bh = lv_obj_get_y(s_cb_wavelog) + lv_obj_get_height(s_cb_wavelog) - by;
    const int bw = (RW_RIGHT_W - 16) / 2;
    lv_obj_t *save   = make_button(panel, "Save",   0x2e8b3a, save_cb,   RW_RIGHT_X,           by, bw, bh);
    lv_obj_t *cancel = make_button(panel, "Cancel", 0x962020, cancel_cb, RW_RIGHT_X + bw + 16, by, bw, bh);
    ui_kbd_set_buttons(save, cancel);
}

void ft8_roster_modal_show(void)
{
    build();
    if (s_open) return;
    SETTINGS_ON_HEAP(s);
    settings_load_all(s);
    const ft8_filters_t *f = &s->ft8_filters;
    #define SETCB(cb, on) do { if (on) lv_obj_add_state(cb, LV_STATE_CHECKED); else lv_obj_clear_state(cb, LV_STATE_CHECKED); } while (0)
    SETCB(s_cb_only, f->roster_only_wanted);
    SETCB(s_cb_new,  f->roster_new_calls);
    SETCB(s_cb_lotw, f->roster_lotw_only);
    SETCB(s_cb_rr73, f->roster_rr73_cq);
    SETCB(s_cb_wavelog, f->roster_wavelog);
    for (int g = 0; g < SUBDIV_GROUPS; g++) SETCB(s_btn_sub[g], f->roster_sub_groups & (1u << g));
    #undef SETCB
    lv_dropdown_set_selected(s_dd_wanted, f->roster_wanted ? 1 : 0);
    lv_dropdown_set_selected(s_dd_count,  f->roster_band_mode ? 1 : 0);
    summary_refresh(50000);
    s_timer = lv_timer_create(timer_cb, 2000, NULL);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
    s_open = true;
    ESP_LOGI(TAG, "roster window shown");
}
