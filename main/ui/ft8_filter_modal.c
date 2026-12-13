// FT8/FT4 Options window. Opened via the "Options" button beside ADIF-log
// (named "Filter" until Roy KI0ER's report). Lets the operator narrow the auto-reply target picker
// by matching the *whole* decoded message text (callsign, POTA/SOTA tags,
// grid, etc.) — not just the remote callsign.
//
// Structurally based on ft8_cq_modal.c (modal + textarea + on-screen
// keyboard), extended with plain checkboxes (not exclusive radios — several
// filters can be active at once).

#include "ft8_filter_modal.h"
#include "ft8_time_modal.h"
#include "ft8_screen_view.h"
#include "ft8_test.h"
#include "ui_theme.h"
#include "ui.h"
#include "settings.h"
#include "lvgl.h"
#include "esp_log.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <time.h>
#include "ft8_roster_modal.h"   // Roster button (#25)

static const char *TAG = "ft8_filter_modal";

static lv_obj_t *s_modal    = NULL;
static lv_obj_t *s_keyboard = NULL;

static lv_obj_t *s_cb_incl[2]  = { NULL, NULL };
static lv_obj_t *s_ta_incl[2]  = { NULL, NULL };
static lv_obj_t *s_cb_excl[2]  = { NULL, NULL };
static lv_obj_t *s_ta_excl[2]  = { NULL, NULL };
static lv_obj_t *s_cb_worked_before = NULL;
static lv_obj_t *s_cb_plain_cq      = NULL;
static lv_obj_t *s_cb_incl_cq_only  = NULL;
static lv_obj_t *s_cb_cq_show_others = NULL;
static lv_obj_t *s_cb_hide_worked   = NULL;  // hide worked-before rows outright (Randy N4OPI)
static lv_obj_t *s_cb_skip_directed = NULL;  // robot: pass over a CQ aimed elsewhere (Randy N4OPI)
static lv_obj_t *s_cb_tap_auto     = NULL;  // a row tap starts the auto QSO, no Confirm window
static lv_obj_t *s_cb_keep_calling = NULL;  // own pounce keeps calling a busy station (#30)
static lv_obj_t *s_cb_skip_tx1      = NULL;  // pounce: skip grid, send report first
static lv_obj_t *s_cb_robot         = NULL;  // auto-answer enable
static lv_obj_t *s_dd_robot_pri     = NULL;  // priority dropdown
static lv_obj_t *s_dd_hound         = NULL;  // Fox/Hound: off / guided / automatic
static lv_obj_t *s_cb_auto_pileup   = NULL;  // auto-work waiting pileup callers on QSO completion
static lv_obj_t *s_cb_greylist      = NULL;  // grey-list stations after repeated failed pounces
static lv_obj_t *s_cb_manual_pick   = NULL;  // running CQ: never auto-answer, wait for a tap
static lv_obj_t *s_dd_max_age       = NULL;  // "Max age in list" - how long a row survives with no fresh decode

// Options for s_dd_max_age, index -> seconds. The pileup list is deliberately
// NOT covered by this - see ft8_filters_t.max_age_sec's comment in settings.h.
static const uint8_t MAX_AGE_OPTS[] = { 30, 45, 60, 75, 90 };
#define MAX_AGE_OPTS_N (sizeof(MAX_AGE_OPTS) / sizeof(MAX_AGE_OPTS[0]))
#define MAX_AGE_DEFAULT_IDX 4   // 90 s - today's fixed FT8_ROW_STALE_SEC

// The option grid: THREE columns of FIVE rows (operator, 2026-12-06: "the
// window is very crammed" - two columns of seven rows at a 54 px pitch were
// too tight for a finger). No font was made smaller for it; that is the rule.
//
// Column X is set by the WIDEST item in it, measured with
// tools/measure_label.py at montserrat_24 (a checkbox plus its gap is 39 px):
//   col 1  564 px  "Show only CQ callers" + Max age + its 110 px dropdown
//   col 2  357 px  "Fox/Hound:" + its 200 px dropdown
//   col 3  276 px  "Keep calling if busy" -> ends at 1238 of the 1240 inside
// Equal columns cannot hold this: the composite rows need about 600 px and
// the other two then have 600 between them. Two labels were shortened to make
// column 1 fit (operator-approved): "Auto-answer CQ with priority:" (row was
// 613 px) is "Auto-answer CQ:", and "ARRL Field Day mode:" (577 px) is
// "Field Day:". The web UI keeps the long wording.
#define COL1_X     4
#define COL2_X     584
#define COL3_X     962
// Row tops. 62 px pitch: the five rows end at y~625, and the unattended-TX
// warning gets its own line under them (WARN_Y) - it is one 735 px line now,
// not two wrapped lines squeezed into the right column.
#define ROW_Y(r)   (336 + (r) * 62)
#define WARN_Y     642
static lv_obj_t *s_robot_warn       = NULL;  // "unattended TX" warning - shown while robot OR auto-pileup is checked
static lv_obj_t *s_cb_field_day     = NULL;  // ARRL Field Day exchange mode enable
static lv_obj_t *s_ta_fd_class      = NULL;  // e.g. "16A"
static lv_obj_t *s_ta_fd_section    = NULL;  // e.g. "EMA"
static lv_obj_t *s_sync_time_btn    = NULL;  // "Sync Time" button (FT8 + FT4)

static bool      s_open = false;

static void to_upper_inplace(char *s)
{
    for (; *s; s++) *s = (char)toupper((unsigned char)*s);
}

static void ta_focused_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);

    if (!s_keyboard) return;
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(s_keyboard, ta);
    ui_osk_show(s_keyboard);
}

// Field Day class/section row sits near the bottom of the panel - the
// bottom-anchored keyboard would cover it while typing, so these two fields
// pop the keyboard at the TOP of the screen instead (everything else keeps
// the normal bottom keyboard, since those rows are higher up and unaffected).
static void ta_focused_top_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);

    if (!s_keyboard) return;
    lv_obj_align(s_keyboard, LV_ALIGN_TOP_MID, 0, 0);
    lv_keyboard_set_textarea(s_keyboard, ta);
    ui_osk_show(s_keyboard);
}

static void keyboard_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    }
}

static void modal_close(void)
{
    if (!s_modal || !s_open) return;
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    s_open = false;
}

static void save_btn_cb(lv_event_t *e)
{
    (void)e;
    /* Start from what is saved, not from zero: the roster fields (#25) live
     * in the same ft8_filters_t but are edited in the Roster window, and a
     * zeroed struct would switch them all off on every Options save. */
    SETTINGS_ON_HEAP(cur);
    settings_load_all(cur);
    ft8_filters_t f = cur->ft8_filters;

    for (int i = 0; i < 2; i++) {
        f.incl_en[i] = lv_obj_has_state(s_cb_incl[i], LV_STATE_CHECKED);
        const char *raw = lv_textarea_get_text(s_ta_incl[i]);
        strncpy(f.incl_text[i], raw, sizeof(f.incl_text[i]) - 1);
        to_upper_inplace(f.incl_text[i]);

        f.excl_en[i] = lv_obj_has_state(s_cb_excl[i], LV_STATE_CHECKED);
        raw = lv_textarea_get_text(s_ta_excl[i]);
        strncpy(f.excl_text[i], raw, sizeof(f.excl_text[i]) - 1);
        to_upper_inplace(f.excl_text[i]);
    }
    f.excl_worked_before = lv_obj_has_state(s_cb_worked_before, LV_STATE_CHECKED);
    f.excl_plain_cq      = lv_obj_has_state(s_cb_plain_cq, LV_STATE_CHECKED);
    f.incl_cq_only       = lv_obj_has_state(s_cb_incl_cq_only, LV_STATE_CHECKED);
    f.cq_show_others     = lv_obj_has_state(s_cb_cq_show_others, LV_STATE_CHECKED);
    f.hide_worked_before = lv_obj_has_state(s_cb_hide_worked, LV_STATE_CHECKED);
    f.robot_skip_directed_cq = lv_obj_has_state(s_cb_skip_directed, LV_STATE_CHECKED);
    f.tap_auto_work      = lv_obj_has_state(s_cb_tap_auto, LV_STATE_CHECKED);
    f.keep_calling_busy  = lv_obj_has_state(s_cb_keep_calling, LV_STATE_CHECKED);
    f.skip_tx1           = lv_obj_has_state(s_cb_skip_tx1, LV_STATE_CHECKED);
    f.robot_en           = lv_obj_has_state(s_cb_robot, LV_STATE_CHECKED);
    f.robot_priority     = (uint8_t)lv_dropdown_get_selected(s_dd_robot_pri);
    f.auto_pileup        = lv_obj_has_state(s_cb_auto_pileup, LV_STATE_CHECKED);
    f.cq_manual_pick     = lv_obj_has_state(s_cb_manual_pick, LV_STATE_CHECKED);
    {
        uint32_t idx = lv_dropdown_get_selected(s_dd_max_age);
        f.max_age_sec = MAX_AGE_OPTS[idx < MAX_AGE_OPTS_N ? idx : MAX_AGE_DEFAULT_IDX];
    }

    settings_set_ft8_filters(&f);
    settings_set_greylist_en(lv_obj_has_state(s_cb_greylist, LV_STATE_CHECKED));
    settings_set_hound_mode((uint8_t)lv_dropdown_get_selected(s_dd_hound));

    {
        char cls[8], sect[8];
        strncpy(cls, lv_textarea_get_text(s_ta_fd_class), sizeof(cls) - 1);
        cls[sizeof(cls) - 1] = '\0';
        to_upper_inplace(cls);
        strncpy(sect, lv_textarea_get_text(s_ta_fd_section), sizeof(sect) - 1);
        sect[sizeof(sect) - 1] = '\0';
        to_upper_inplace(sect);
        settings_set_field_day_en(lv_obj_has_state(s_cb_field_day, LV_STATE_CHECKED));
        settings_set_fd_class(cls);
        settings_set_fd_section(sect);
        ESP_LOGI(TAG, "saved Field Day: en=%d class='%s' section='%s'",
                 lv_obj_has_state(s_cb_field_day, LV_STATE_CHECKED), cls, sect);
        // The Call CQ button label (and the CQ preset editor's FD hint, if
        // open) shows the live "CQ FD ..." tag - it only reflects the saved
        // setting on its next refresh, so without this it stayed stuck on
        // whatever it showed before this save (e.g. still "CQ FD ..." after
        // unchecking Field Day mode here).
        ft8_screen_view_refresh_cq_label();
    }
    ESP_LOGI(TAG, "saved filters: incl=[%d:'%s' %d:'%s'] excl=[%d:'%s' %d:'%s'] wb=%d cq=%d skip_tx1=%d robot=%d pileup=%d cq_show_others=%d hide_wb=%d skip_directed=%d",
             f.incl_en[0], f.incl_text[0], f.incl_en[1], f.incl_text[1],
             f.excl_en[0], f.excl_text[0], f.excl_en[1], f.excl_text[1],
             f.excl_worked_before, f.excl_plain_cq, f.skip_tx1, f.robot_en, f.auto_pileup,
             f.cq_show_others, f.hide_worked_before, f.robot_skip_directed_cq);
    modal_close();
}

static void cancel_btn_cb(lv_event_t *e)
{
    (void)e;
    modal_close();
}

static void roster_btn_cb(lv_event_t *e)
{
    (void)e;
    ft8_roster_modal_show();   // over this window; this one stays open
}

static void sync_time_btn_cb(lv_event_t *e)
{
    (void)e;
    modal_close();
    ft8_time_modal_show();
}

// Only nag about unattended TX while one of the auto-TX features (robot or
// auto-work-pileup) is actually enabled - no reason to show it to operators
// who never touch either checkbox. Shared by both checkboxes' handlers.
static void update_unattended_warn(void)
{
    if (!s_robot_warn) return;
    bool on = (s_cb_robot       && lv_obj_has_state(s_cb_robot,       LV_STATE_CHECKED)) ||
              (s_cb_auto_pileup && lv_obj_has_state(s_cb_auto_pileup, LV_STATE_CHECKED));
    if (on) lv_obj_clear_flag(s_robot_warn, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(s_robot_warn, LV_OBJ_FLAG_HIDDEN);
}

static void robot_checked_cb(lv_event_t *e)
{
    (void)e;
    update_unattended_warn();
}

// LVGL creates a dropdown's option list lazily when it opens, so style it
// here rather than at creation time (matches the existing pattern in ui.c's
// drawer dropdowns) - sized to match the rest of the filter window's text
// instead of the dropdown widget's smaller default list font.
static void robot_pri_dropdown_open_cb(lv_event_t *e)
{
    lv_obj_t *dd = lv_event_get_target(e);
    lv_obj_t *list = lv_dropdown_get_list(dd);
    if (!list) return;
    lv_obj_set_style_text_font(list, &lv_font_montserrat_24, 0);
    lv_obj_set_style_bg_color(list, lv_color_hex(UI_COLOR_KEY_BG), 0);
    lv_obj_set_style_text_color(list, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_border_color(list, lv_color_hex(UI_COLOR_BORDER), 0);
    // The bigger montserrat_24 font (above) needs a taller list than the
    // dropdown's own default sizing gives it - the 3rd option ("Most
    // distant") was getting clipped. Grow it 15px.
    lv_obj_set_height(list, lv_obj_get_height(list) + 15);
}

// Plain (non-exclusive) checkbox with a themed square indicator. Extra
// padding on the indicator gives a bigger touch target (matches the CQ
// preset modal's radio buttons).
static lv_obj_t *make_checkbox(lv_obj_t *parent, const char *text)
{
    static lv_style_t style_ind;
    static bool        style_inited = false;
    if (!style_inited) {
        lv_style_init(&style_ind);
        lv_style_set_bg_color(&style_ind, lv_color_hex(UI_COLOR_SURFACE_RAISED));
        lv_style_set_border_color(&style_ind, lv_color_hex(UI_COLOR_BORDER));
        lv_style_set_border_width(&style_ind, 2);
        lv_style_set_pad_all(&style_ind, 8);
        style_inited = true;
    }
    static lv_style_t style_ind_checked;
    static bool        style_checked_inited = false;
    if (!style_checked_inited) {
        lv_style_init(&style_ind_checked);
        lv_style_set_bg_color(&style_ind_checked, lv_color_hex(UI_COLOR_PRIMARY));
        lv_style_set_border_color(&style_ind_checked, lv_color_hex(UI_COLOR_PRIMARY_BORDER));
        style_checked_inited = true;
    }

    lv_obj_t *cb = lv_checkbox_create(parent);
    lv_checkbox_set_text(cb, text);
    lv_obj_set_style_text_color(cb, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_add_style(cb, &style_ind, LV_PART_INDICATOR);
    lv_obj_add_style(cb, &style_ind_checked, LV_PART_INDICATOR | LV_STATE_CHECKED);
    /* The indicator is 31x32 px and, until now, was the ENTIRE touch target in
     * this modal - the drawer's checkboxes were given both of these lines after
     * Don WB0LQW reported the same thing on 2026-07-29 and this modal was never
     * brought into line. He reported it again on v1.9.6, about these ones.
     *
     * ext_click_area grows the hittable region on all sides without changing
     * how it looks; clearing SCROLL_CHAIN_VER stops a tap that wanders a few px
     * being reinterpreted as a scroll of the panel underneath, which is what
     * made them feel intermittent rather than simply small. */
    lv_obj_set_ext_click_area(cb, 28);
    lv_obj_clear_flag(cb, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    return cb;
}

/* Tapping the LABEL toggles its checkbox. The label is a separate object here
 * (see make_labeled_checkbox below), so without this the operator must hit a
 * 31 px box while a perfectly good ~200 px word sits beside it doing nothing.
 * This is the single biggest thing that makes these rows easy to hit. */
static void label_toggles_cb(lv_event_t *e)
{
    lv_obj_t *cb = (lv_obj_t *)lv_event_get_user_data(e);
    if (!cb || lv_obj_has_state(cb, LV_STATE_DISABLED)) return;
    if (lv_obj_has_state(cb, LV_STATE_CHECKED)) lv_obj_clear_state(cb, LV_STATE_CHECKED);
    else                                        lv_obj_add_state(cb, LV_STATE_CHECKED);
    lv_obj_send_event(cb, LV_EVENT_VALUE_CHANGED, NULL);
}

// A textless checkbox plus a separate label object placed beside it.
// Pixel-measured on real hardware: giving lv_checkbox_set_text() actual text
// makes LVGL size that checkbox's indicator larger (41x41) than a textless
// checkbox's indicator (31x32) - a style override on LV_PART_INDICATOR did
// NOT fix this (measured no effect), so instead every checkbox in this modal
// is now textless and uses this same code path as the rows next to the
// textareas (which were already the smaller, correct size) - identical
// construction guarantees identical rendered size, not just a style hint
// that may or may not be honored.
// NOTE: cb must be positioned (lv_obj_align) BEFORE the label is aligned
// relative to it - lv_obj_align_to() resolves against the checkbox's
// position at the time of the call, not wherever it ends up later. Doing
// this in one helper that positions cb itself first avoids the ordering bug
// (label aligning to cb's pre-positioned default, not its final spot).
static lv_obj_t *make_labeled_checkbox(lv_obj_t *panel, const char *text, int x, int y, lv_obj_t **lbl_out)
{
    lv_obj_t *cb = make_checkbox(panel, "");
    lv_obj_align(cb, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_t *lbl = lv_label_create(panel);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_24, 0);
    lv_obj_align_to(lbl, cb, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
    /* Make the WORD a target too, not just the box beside it. A label is not
     * clickable by default, so this needs the flag as well as the handler. */
    lv_obj_add_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lbl, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_ext_click_area(lbl, 12);
    lv_obj_add_event_cb(lbl, label_toggles_cb, LV_EVENT_CLICKED, cb);
    if (lbl_out) *lbl_out = lbl;
    return cb;
}

// One include/exclude row: a bare (textless) checkbox left of a one-line
// textarea, vertically centred against it.
static void make_filter_row(lv_obj_t *panel, int y, lv_obj_t **cb_out, lv_obj_t **ta_out,
                             const char *placeholder)
{
    lv_obj_t *ta = lv_textarea_create(panel);
    // 700, was 750: the 2x2 button block sits to the right (x 780..1240).
    lv_obj_set_size(ta, 700, 56);
    lv_obj_align(ta, LV_ALIGN_TOP_LEFT, 60, y);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, FT8_FILTER_TEXT_LEN - 1);
    lv_textarea_set_placeholder_text(ta, placeholder);
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_24, 0);
    ui_theme_style_textarea(ta);
    lv_obj_set_style_text_color(ta, lv_color_hex(UI_COLOR_TEXT_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(ta, ta_focused_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(ta, ta_focused_cb, LV_EVENT_CLICKED, NULL);  /* see ui_osk_show() */

    // Extra gap so a finger on the checkbox can't also clip the textarea.
    // No text on this one, so font doesn't matter here - make_checkbox()'s
    // fixed indicator size keeps it the same size as the labeled checkboxes
    // below regardless.
    lv_obj_t *cb = make_checkbox(panel, "");
    lv_obj_align_to(cb, ta, LV_ALIGN_OUT_LEFT_MID, -16, 0);

    *cb_out = cb;
    *ta_out = ta;
}

static void modal_build(void)
{
    if (s_modal) return;

    lv_obj_t *scr = lv_screen_active();

    s_modal = lv_obj_create(scr);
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
    // Flush top-to-bottom of the 720 px screen: was 768 tall at a +14 offset
    // (bottom edge at 782, overflowing the screen by 62 px) - shrunk to fit
    // exactly. 1280, the whole screen: was 1040. Widened for a roster column
    // (#25); the roster then moved to its own window, and the width is what
    // lets the options go to three columns (see COL1_X).
    lv_obj_set_size(panel, 1280, 720);
    lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 10, 0);
    lv_obj_set_style_pad_all(panel, 20, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    // --- Include section ---------------------------------------------
    lv_obj_t *incl_lbl = lv_label_create(panel);
    lv_label_set_text(incl_lbl, "Include decodes matching ANY of the following:");
    lv_obj_set_style_text_color(incl_lbl, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(incl_lbl, &lv_font_montserrat_24, 0);
    lv_obj_align(incl_lbl, LV_ALIGN_TOP_LEFT, 0, 0);

    make_filter_row(panel, 38, &s_cb_incl[0], &s_ta_incl[0], "e.g. POTA SOTA");
    make_filter_row(panel, 100, &s_cb_incl[1], &s_ta_incl[1], "e.g. /P, /M");

    // --- Exclude section ---------------------------------------------
    lv_obj_t *excl_lbl = lv_label_create(panel);
    lv_label_set_text(excl_lbl, "Exclude decodes matching ANY of the following:");
    lv_obj_set_style_text_color(excl_lbl, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(excl_lbl, &lv_font_montserrat_24, 0);
    lv_obj_align(excl_lbl, LV_ALIGN_TOP_LEFT, 0, 172);

    make_filter_row(panel, 206, &s_cb_excl[0], &s_ta_excl[0], "e.g. R7 UA9");
    make_filter_row(panel, 268, &s_cb_excl[1], &s_ta_excl[1], "e.g. JA, VK");

    // --- Options: three columns of five rows (see COL1_X / ROW_Y) -------
    // Pitch 44 -> 60 -> 54 -> 62. Each cut was for one more row; the 3x5
    // grid needs only five, so the pitch could grow again for the finger.
    lv_obj_t *lbl_worked_before, *lbl_plain_cq, *lbl_incl_cq_only, *lbl_skip_tx1, *lbl_robot;
    lv_obj_t *lbl_cq_show_others, *lbl_hide_worked;

    /* ⛔ "EXCLUDE" WAS THE WRONG WORD AND IT COST A REPORT. Randy N4OPI,
     * 2026-10-16: "I would expect that with this checked, worked before
     * stations wouldn't show up at all ... So maybe I don't understand what
     * the checkbox is supposed to do or it isn't working for me."
     *
     * It never hid anything. It gates the four places the MACHINE picks
     * somebody - the CQ-run answer picker, the pile-up capture, auto-work and
     * the robot - and the decode row's grey is UNCONDITIONAL and per band
     * (ft8_screen_view.c), so the list looks identical either way. A label
     * that says "exclude" beside a list is a promise about the list.
     *
     * ⭐ 372.4 px at montserrat_24, measured off the compiled font with
     * tools/measure_label.py - NOT a character count, which is the proxy
     * that let "Show CQs during my run" (22 ch, 307 px) ship clipped while
     * a 37-character label beside it was fine. Column 1 is sized for 564 px
     * (see COL1_X), so this one cannot clip. The full
     * explanation lives on the web, the same split this file already uses
     * for "Show CQs in my run". */
    s_cb_worked_before = make_labeled_checkbox(panel, "Never auto-call worked-before", COL1_X, ROW_Y(0), &lbl_worked_before);
    lv_obj_set_style_text_color(lbl_worked_before, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    s_cb_plain_cq = make_labeled_checkbox(panel, "Exclude plain CQ callers", COL2_X, ROW_Y(1), &lbl_plain_cq);
    lv_obj_set_style_text_color(lbl_plain_cq, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    s_cb_incl_cq_only = make_labeled_checkbox(panel, "Show only CQ callers", COL1_X, ROW_Y(1), &lbl_incl_cq_only);
    lv_obj_set_style_text_color(lbl_incl_cq_only, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    /* Randy N4OPI, 2026-10-02: while a CQ run is up, every other station's CQ
     * row is hidden so replies to us are not buried - and that was not a
     * setting, so there was nothing he could turn off. He wants them during his
     * listening slot: "if a station of particular interest is calling CQ ... I
     * could take a break from calling CQ and make a quick contact." Off keeps
     * the old behaviour, which is what every existing NVS blob reads back. */
    /* Column 2, row 3. The label is kept short; the web UI carries the full
     * explanation.
     *
     * ⚠ MEASURED ON THE SCREEN, not guessed: "Show CQs during my run" (22
     * chars) was clipped to "Show CQs during my r" in the old 340 px right
     * column. 247.7 px now (tools/measure_label.py). */
    s_cb_cq_show_others = make_labeled_checkbox(panel, "Show CQs in my run", COL2_X, ROW_Y(2), &lbl_cq_show_others);
    lv_obj_set_style_text_color(lbl_cq_show_others, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    /* The other half of Randy N4OPI's 2026-10-16 report, as its own switch -
     * operator's decision 2026-10-20. "Never auto-call worked-before" (left
     * column, same row) gates the machine; this gates the LIST, on both
     * screens. Separate because working duplicates by hand while the machine
     * passes over them is a real way to operate.
     *
     * ⚠ Row 1 of column 2, beside the switch it is paired with, so the two
     * worked-before questions read as a pair rather than being found one at
     * a time. 244.7 px at montserrat_24 (tools/measure_label.py). */
    s_cb_hide_worked = make_labeled_checkbox(panel, "Hide worked-before", COL2_X, ROW_Y(0), &lbl_hide_worked);
    lv_obj_set_style_text_color(lbl_hide_worked, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    // --- Max age in list — same row, 16 px after "Show only CQ callers"
    // (was 40; operator 2026-12-06: it belongs with its row, on the left) ---
    // How long a station stays in the LIVE decode list with no fresh decode.
    // Was a fixed 90 s (ft8_screen.c's FT8_ROW_STALE_SEC); the pileup list is
    // deliberately NOT covered by this - it has no expiry of its own by
    // design, so someone who called a while ago can still be worked from
    // there after their row here has gone.
    lv_obj_t *lbl_max_age = lv_label_create(panel);
    lv_label_set_text(lbl_max_age, "Max age:");
    lv_obj_set_style_text_font(lbl_max_age, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(lbl_max_age, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align_to(lbl_max_age, lbl_incl_cq_only, LV_ALIGN_OUT_RIGHT_MID, 16, 0);

    s_dd_max_age = lv_dropdown_create(panel);
    lv_dropdown_set_options(s_dd_max_age, "30s\n45s\n60s\n75s\n90s");
    lv_obj_set_width(s_dd_max_age, 110);
    lv_obj_align_to(s_dd_max_age, lbl_max_age, LV_ALIGN_OUT_RIGHT_MID, 12, 0);
    lv_obj_set_style_text_font(s_dd_max_age, &lv_font_montserrat_24, 0);
    lv_obj_set_style_bg_color(s_dd_max_age, lv_color_hex(UI_COLOR_KEY_BG), 0);
    lv_obj_set_style_border_color(s_dd_max_age, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_text_color(s_dd_max_age, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(s_dd_max_age, robot_pri_dropdown_open_cb, LV_EVENT_CLICKED, NULL);

    // Pounce shortcut: first TX is a signal report (skip the grid exchange),
    // going straight into the roger/RR73 wait - see ft8_qso_start(). Does not
    // affect CQ-run, which already answers with a report first by default.
    s_cb_skip_tx1 = make_labeled_checkbox(panel, "Skip TX1 (send report first, no grid)", COL1_X, ROW_Y(2), &lbl_skip_tx1);
    lv_obj_set_style_text_color(lbl_skip_tx1, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    // --- Robot (auto-answer) row — LIVE TX ---------------------------
    // Unattended: when enabled, the robot picks a CQ caller (per the filters
    // above + the chosen priority) and runs a full QSO with no per-exchange
    // confirmation. See ft8_robot.h for the safety/scope notes. The warning
    // label is only shown while the checkbox is checked - no need to nag
    // operators who never turn this on.
    s_cb_robot = make_labeled_checkbox(panel, "Auto-answer CQ:", COL1_X, ROW_Y(3), &lbl_robot);
    lv_obj_set_style_text_color(lbl_robot, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    // Order MUST match ft8_robot_priority_t (STRONGEST=0, WEAKEST=1, DISTANT=2).
    s_dd_robot_pri = lv_dropdown_create(panel);
    lv_dropdown_set_options(s_dd_robot_pri, "Strongest\nWeakest\nMost distant");
    // Narrow: it only ever shows Strongest / Weakest / Most distant, and the
    // right-hand checkbox column sits beside it - 280 ran underneath them.
    lv_obj_set_width(s_dd_robot_pri, 200);
    lv_obj_align_to(s_dd_robot_pri, lbl_robot, LV_ALIGN_OUT_RIGHT_MID, 12, 0);
    lv_obj_set_style_text_font(s_dd_robot_pri, &lv_font_montserrat_24, 0);
    lv_obj_set_style_bg_color(s_dd_robot_pri, lv_color_hex(UI_COLOR_KEY_BG), 0);
    lv_obj_set_style_border_color(s_dd_robot_pri, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_text_color(s_dd_robot_pri, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(s_dd_robot_pri, robot_pri_dropdown_open_cb, LV_EVENT_CLICKED, NULL);

    s_robot_warn = lv_label_create(panel);
    lv_label_set_text(s_robot_warn, LV_SYMBOL_WARNING " Transmits unattended - never leave running unsupervised");
    lv_obj_set_style_text_font(s_robot_warn, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_robot_warn, lv_color_hex(0xFF8800), 0);
    // One line under the five option rows (WARN_Y), full width. It once sat
    // under the robot row and collided with the Field Day row (operator).
    lv_obj_align(s_robot_warn, LV_ALIGN_TOP_LEFT, COL1_X, WARN_Y);
    lv_obj_add_event_cb(s_cb_robot, robot_checked_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // --- Auto-work pileup row — LIVE TX (unattended) ------------------
    // When on, finishing a QSO auto-pounces the strongest station still waiting
    // in the pileup (someone who called during a busy exchange) instead of
    // dropping back to CQ, draining the list unattended. Shares the robot's
    // unattended-TX warning below. Column 3, row 0.
    lv_obj_t *lbl_auto_pileup;
    s_cb_auto_pileup = make_labeled_checkbox(panel, "Auto-work pileup", COL3_X, ROW_Y(0), &lbl_auto_pileup);
    lv_obj_set_style_text_color(lbl_auto_pileup, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(s_cb_auto_pileup, robot_checked_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // Grey-listing: after repeated failed pounces at a station (they never
    // respond - deaf to QRP, or ignoring us) the auto pickers stop re-calling
    // it; its rows recolour and a tap offers "Clear from grey-list". The
    // tracked list is RAM-only (reboot clears it). Roy KI0ER field request.
    lv_obj_t *lbl_greylist;
    s_cb_greylist = make_labeled_checkbox(panel, "Allow grey-listing", COL3_X, ROW_Y(2), &lbl_greylist);
    lv_obj_set_style_text_color(lbl_greylist, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    // --- Pick callers myself (Eric K3FNB) -----------------------------
    // Running CQ, a caller answering does NOT start the exchange - they wait in
    // the pile-up until tapped. Only the CHOICE becomes manual; a tapped caller
    // runs the normal automated exchange afterwards, which is exactly what he
    // asked for: "I don't mind the firmware automating the rest of the exchange,
    // I just would like to have the option to not auto-pounce on hunters."
    //
    // Deliberately NOT next to the two unattended-TX rows above it in meaning:
    // this one REDUCES what happens without you, so it carries no warning. It
    // also overrides Auto-work pileup, which would otherwise pick for you a
    // moment later.
    lv_obj_t *lbl_manual_pick;
    s_cb_manual_pick = make_labeled_checkbox(panel, "Pick callers myself", COL3_X, ROW_Y(1), &lbl_manual_pick);
    lv_obj_set_style_text_color(lbl_manual_pick, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    /* Randy N4OPI, 2026-10-21: pass over a CQ that was aimed at somebody else.
     * Column 2, row 3.
     *
     * ⭐ 243.2 px at montserrat_24, tools/measure_label.py. MEASURED, and it
     * changed the label: "Skip CQs not aimed at me"
     * reads better and is 317.9 px, which would have shipped clipped exactly
     * as "Show CQs during my run" did.
     *
     * ⚠ The label says SKIP rather than promising "only CQs for me":
     * ft8_directed_cq.c judges "CQ DX" and US state calls only, and does not
     * judge continents at all. */
    lv_obj_t *lbl_skip_directed;
    s_cb_skip_directed = make_labeled_checkbox(panel, "Skip CQs not for me", COL2_X, ROW_Y(3), &lbl_skip_directed);
    lv_obj_set_style_text_color(lbl_skip_directed, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    /* A tap on a decode starts the auto QSO at once (operator, 2026-11-24:
     * "it can be a race to actually get to work a station asap"). Column 3,
     * row 3. NOT an unattended-TX switch:
     * it only answers what the operator tapped, so it carries no warning.
     *
     * ⭐ 212.5 px at montserrat_24 (tools/measure_label.py). The operator's
     * "Single-click will Auto-work" is 324.8 px and would clip like "Skip
     * CQs not aimed at me" (317.9) did in this same column. */
    lv_obj_t *lbl_tap_auto;
    s_cb_tap_auto = make_labeled_checkbox(panel, "Tap to Auto-work", COL3_X, ROW_Y(3), &lbl_tap_auto);
    lv_obj_set_style_text_color(lbl_tap_auto, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    // --- ARRL Field Day exchange mode ---------------------------------
    // When on, FT8 QSOs (manual and auto) exchange class+section instead of
    // grid/signal report - see CLAUDE.md "FT8 robot" / ft8_qso.c. Class and
    // section are short fixed-format fields, not free text.
    lv_obj_t *lbl_fd;
    s_cb_field_day = make_labeled_checkbox(panel, "Field Day:", COL1_X, ROW_Y(4), &lbl_fd);
    lv_obj_set_style_text_color(lbl_fd, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);

    s_ta_fd_class = lv_textarea_create(panel);
    lv_obj_set_size(s_ta_fd_class, 100, 50);
    lv_obj_align_to(s_ta_fd_class, lbl_fd, LV_ALIGN_OUT_RIGHT_MID, 16, 0);
    lv_textarea_set_one_line(s_ta_fd_class, true);
    lv_textarea_set_max_length(s_ta_fd_class, 3);
    lv_textarea_set_placeholder_text(s_ta_fd_class, "16A");
    lv_obj_set_style_text_font(s_ta_fd_class, &lv_font_montserrat_24, 0);
    ui_theme_style_textarea(s_ta_fd_class);
    lv_obj_set_style_text_color(s_ta_fd_class, lv_color_hex(UI_COLOR_TEXT_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(s_ta_fd_class, ta_focused_top_cb, LV_EVENT_FOCUSED, NULL);

    s_ta_fd_section = lv_textarea_create(panel);
    lv_obj_set_size(s_ta_fd_section, 140, 50);
    lv_obj_align_to(s_ta_fd_section, s_ta_fd_class, LV_ALIGN_OUT_RIGHT_MID, 12, 0);
    lv_textarea_set_one_line(s_ta_fd_section, true);
    lv_textarea_set_max_length(s_ta_fd_section, 3);
    lv_textarea_set_placeholder_text(s_ta_fd_section, "EMA");
    lv_obj_set_style_text_font(s_ta_fd_section, &lv_font_montserrat_24, 0);
    ui_theme_style_textarea(s_ta_fd_section);
    lv_obj_set_style_text_color(s_ta_fd_section, lv_color_hex(UI_COLOR_TEXT_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(s_ta_fd_section, ta_focused_top_cb, LV_EVENT_FOCUSED, NULL);

    // --- Fox/Hound (DXpedition) ---------------------------------------
    // A ladder, not a switch, so it is a dropdown: off / guided / automatic.
    // See ft8_hound.h - it suspends three of our politeness rules (the
    // busy-station hold, the final re-send, the grey-list), which is exactly why
    // it is a mode the operator turns on deliberately rather than something
    // inferred from a low-frequency CQ.
    //
    // Column 2, last row. History: three placements hung off neighbours
    // collided (priority dropdown, the "EMA" box, "Skip CQs not for me" -
    // operator 2026-10-23). It is anchored to the PANEL grid, never to a
    // neighbour, so a neighbour that moves cannot drag it into a collision.
    // Fonts are never shrunk to fit (Sam W7STF's eyesight).
    lv_obj_t *lbl_hound = lv_label_create(panel);
    lv_label_set_text(lbl_hound, "Fox/Hound:");
    lv_obj_set_style_text_font(lbl_hound, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(lbl_hound, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    // Order MUST match ft8_hound_mode_t (OFF=0, GUIDED=1, AUTO=2).
    s_dd_hound = lv_dropdown_create(panel);
    lv_dropdown_set_options(s_dd_hound, "Off\nGuided\nAutomatic");
    lv_obj_set_width(s_dd_hound, 200);

    // The DROPDOWN is aligned to the section box, and the LABEL hangs off the
    // dropdown - not the other way round. Aligning the label first centred the
    // dropdown on the LABEL'S text height instead of on the box, which is why it
    // still sat a few pixels low (operator, twice). Box and dropdown centres now
    // coincide by construction.
    // -5 on the vertical: OUT_RIGHT_MID centres the two objects' boxes, but the
    // dropdown and the textarea have different borders and padding, so their
    // visible middles are not their box middles. The operator's eye is the
    // authority here, and it said five pixels.
    lv_obj_align(lbl_hound, LV_ALIGN_TOP_LEFT, COL2_X, ROW_Y(4) + 3);
    lv_obj_align_to(s_dd_hound, lbl_hound, LV_ALIGN_OUT_RIGHT_MID, 16, 0);
    lv_obj_set_style_text_font(s_dd_hound, &lv_font_montserrat_24, 0);
    lv_obj_set_style_bg_color(s_dd_hound, lv_color_hex(UI_COLOR_KEY_BG), 0);
    lv_obj_set_style_border_color(s_dd_hound, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_text_color(s_dd_hound, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_add_event_cb(s_dd_hound, robot_pri_dropdown_open_cb, LV_EVENT_CLICKED, NULL);

    /* "Keep calling if busy" (issue #30, Dan AD8LV). Column 3, last row,
     * opposite Fox/Hound in column 2. */
    {
        lv_obj_t *lbl_keep;
        s_cb_keep_calling = make_labeled_checkbox(panel, "Keep calling if busy", COL3_X, ROW_Y(4), &lbl_keep);
        lv_obj_set_style_text_color(lbl_keep, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    }

    // --- Save | Cancel / Sync Time | Roster: a 2x2 grid right of the four
    // text fields (operator, 2026-12-06: all four above the option rows,
    // taller, larger font). Textareas end at x=760; the grid spans
    // 780..1240 of the 1240 content width, 20 px clear of them.
    //
    // MEASURED FROM THE WIDGETS, not from numbers typed here. Two rounds of
    // hand arithmetic off the row constants were visibly out by a few pixels
    // (the operator spotted both): the constants are the textareas' align
    // OFFSETS, and the panel padding and real heights also count.
    //   top row    spans include field 1 top .. include field 2 bottom
    //   bottom row spans exclude field 1 top .. exclude field 2 bottom
    {
        lv_obj_update_layout(panel);
        const int r0_top = lv_obj_get_y(s_ta_incl[0]);
        const int r0_h   = lv_obj_get_y(s_ta_incl[1]) + lv_obj_get_height(s_ta_incl[1]) - r0_top;
        const int r1_top = lv_obj_get_y(s_ta_excl[0]);
        const int r1_h   = lv_obj_get_y(s_ta_excl[1]) + lv_obj_get_height(s_ta_excl[1]) - r1_top;
        const int bw = 222, gap = 16;

        struct { const char *lbl; uint32_t col; lv_event_cb_t cb; int x, y, h; } btns[4] = {
            { "Save",      0x2e8b3a,         save_btn_cb,      -(bw + gap), r0_top, r0_h },
            { "Cancel",    0x962020,         cancel_btn_cb,    0,           r0_top, r0_h },
            { "Sync Time", UI_COLOR_PRIMARY, sync_time_btn_cb, -(bw + gap), r1_top, r1_h },
            /* Roster (issue 25, Dan AD8LV) has its own window. It opens OVER
             * this one and saves its own fields; this window's Save starts
             * from the saved struct, so neither overwrites the other. */
            { "Roster",    0x163d5e,         roster_btn_cb,    0,           r1_top, r1_h },
        };
        lv_obj_t *bo[4];
        for (int i = 0; i < 4; i++) {
            lv_obj_t *b = lv_btn_create(panel);
            lv_obj_set_size(b, bw, btns[i].h);
            lv_obj_align(b, LV_ALIGN_TOP_RIGHT, btns[i].x, btns[i].y);
            lv_obj_set_style_bg_color(b, lv_color_hex(btns[i].col), 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_border_width(b, 0, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_add_event_cb(b, btns[i].cb, LV_EVENT_CLICKED, NULL);
            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, btns[i].lbl);
            lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
            lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
            lv_obj_center(l);
            bo[i] = b;
        }
        // Roster: ADIF-log's darker blue with the primary border.
        lv_obj_set_style_border_color(bo[3], lv_color_hex(UI_COLOR_PRIMARY_BORDER), 0);
        lv_obj_set_style_border_width(bo[3], 2, 0);
        s_sync_time_btn = bo[2];  // mode-specific show/hide
        // Physical keyboard: Enter -> Save, Esc -> Cancel.
        ui_kbd_set_buttons(bo[0], bo[1]);
    }

    s_keyboard = lv_keyboard_create(s_modal);
    ui_theme_style_keyboard(s_keyboard);
    lv_obj_set_size(s_keyboard, LV_PCT(100), 280);
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    // Start in ABC (caps-lock) — filter terms are always uppercase callsigns/tags.
    ui_theme_keyboard_attach_caps_cycle_upper(s_keyboard);
    lv_obj_set_style_text_font(s_keyboard, &lv_font_montserrat_28, 0);
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_keyboard, keyboard_event_cb, LV_EVENT_READY,  NULL);
    lv_obj_add_event_cb(s_keyboard, keyboard_event_cb, LV_EVENT_CANCEL, NULL);

    ESP_LOGI(TAG, "filter modal built");
}

lv_obj_t *ft8_modal_labeled_checkbox(lv_obj_t *panel, const char *text, int x, int y, lv_obj_t **lbl_out)
{
    return make_labeled_checkbox(panel, text, x, y, lbl_out);
}

void ft8_modal_dropdown_open_cb(lv_event_t *e)
{
    robot_pri_dropdown_open_cb(e);
}

static void apply_checkbox_state(lv_obj_t *cb, bool checked)
{
    if (checked) lv_obj_add_state(cb, LV_STATE_CHECKED);
    else lv_obj_clear_state(cb, LV_STATE_CHECKED);
}

void ft8_filter_modal_init(void)
{
    modal_build();
}

void ft8_filter_modal_show(void)
{
    modal_build();
    if (s_open) return;

    SETTINGS_ON_HEAP(s);
    settings_load_all(s);
    const ft8_filters_t *f = &s->ft8_filters;

    for (int i = 0; i < 2; i++) {
        apply_checkbox_state(s_cb_incl[i], f->incl_en[i]);
        lv_textarea_set_text(s_ta_incl[i], f->incl_text[i]);
        apply_checkbox_state(s_cb_excl[i], f->excl_en[i]);
        lv_textarea_set_text(s_ta_excl[i], f->excl_text[i]);
    }
    apply_checkbox_state(s_cb_worked_before, f->excl_worked_before);
    apply_checkbox_state(s_cb_plain_cq, f->excl_plain_cq);
    apply_checkbox_state(s_cb_incl_cq_only, f->incl_cq_only);
    apply_checkbox_state(s_cb_cq_show_others, f->cq_show_others);
    apply_checkbox_state(s_cb_hide_worked, f->hide_worked_before);
    apply_checkbox_state(s_cb_skip_directed, f->robot_skip_directed_cq);
    apply_checkbox_state(s_cb_tap_auto, f->tap_auto_work);
    apply_checkbox_state(s_cb_keep_calling, f->keep_calling_busy);
    apply_checkbox_state(s_cb_skip_tx1, f->skip_tx1);
    apply_checkbox_state(s_cb_robot, f->robot_en);
    lv_dropdown_set_selected(s_dd_robot_pri,
                             f->robot_priority <= FT8_ROBOT_PRI_DISTANT ? f->robot_priority : 0);
    apply_checkbox_state(s_cb_auto_pileup, f->auto_pileup);
    apply_checkbox_state(s_cb_greylist, s->greylist_en);
    apply_checkbox_state(s_cb_manual_pick, f->cq_manual_pick);
    {
        // 0 = never written (pre-existing NVS blob) - show the same 90 s the
        // firmware falls back to, not an arbitrary index.
        uint32_t idx = MAX_AGE_DEFAULT_IDX;
        for (uint32_t i = 0; i < MAX_AGE_OPTS_N; i++)
            if (MAX_AGE_OPTS[i] == f->max_age_sec) { idx = i; break; }
        lv_dropdown_set_selected(s_dd_max_age, idx);
    }
    lv_dropdown_set_selected(s_dd_hound, s->hound_mode <= 2 ? s->hound_mode : 0);
    update_unattended_warn();   // shows the warning if robot OR auto-pileup is on
    apply_checkbox_state(s_cb_field_day, s->field_day_en);
    lv_textarea_set_text(s_ta_fd_class, s->fd_class);
    lv_textarea_set_text(s_ta_fd_section, s->fd_section);

    // "Sync Time" used to be hidden in FT4 mode because the timing-offset calc
    // was silently wrong for FT4's block geometry; fixed 2026-06-30
    // (decode_candidate_range() now reads mon->block_size/subblock_size
    // instead of hardcoded FT8 constants), so it's shown in both modes now.
    if (s_sync_time_btn) {
        lv_obj_clear_flag(s_sync_time_btn, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
    s_open = true;
    ESP_LOGI(TAG, "filter modal shown");
}
