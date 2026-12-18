// Activation session editor - see activation_modal.h.
//
// Two things about this screen are deliberate and worth keeping:
//
// 1. STOPPING is as prominent as starting. A forgotten activation is the
//    failure mode that actually happens: the operator drives home and every
//    subsequent QSO is logged as if still in the park, which quietly corrupts
//    the log for POTA, the chasers, and LoTW alike. So when a session is
//    running the primary button is a red "Stop activation", not a save.
//
// 2. The contact count is shown, because it is the number an activator is
//    counting in the field (POTA wants 10). It comes from the log itself
//    rather than a counter we keep, so it survives a reboot and cannot drift
//    out of step with what was actually written.

#include "feat/places_core.h"
#include "activation_modal.h"
#include "ui_theme.h"
#include "ui.h"
#include "storage/settings.h"
#include "adif/adif_log.h"
#include "sched_modal.h"          // the Scheduled events button, below
#include "field_list_view.h"
#include "type_rail.h"
#include "feat/self_spot.h"
#include "feat/self_spot_msg.h"
#include "feat/olivia_mode.h"
#include "rtty_screen_view.h"
#include "ui_mode.h"
#include "ft8_test.h"
#include "cat/cat.h"
#include "storage/sd_archive.h"   // sd_archive_is_mounted - which refusal to report
#include "esp_log.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "activation";

/* ⛔ THE PANEL IS SIZED TO THE TEXT, NOT THE TEXT TO THE PANEL.
 * The first cut kept the old 880 px panel and shrank the programme row to
 * montserrat_20 so "WWBOTA" would fit its 112 px button. That is the wrong
 * trade on this display - the readers are mostly over 60 at arm's length,
 * and the whole modal geometry in this project follows from the body font
 * rather than the other way round (see js8_text_modal.c's header).
 * 1100 px of a 1280 px screen leaves 90 px either side and gives each of
 * the seven buttons 143 px, which holds the longest name in k_act[] at
 * montserrat_24 with room to spare. An eighth programme narrows them to
 * 125 px, still enough; a ninth needs this number raised again. */
#define ACT_PANEL_W   1240
#define ACT_PANEL_PAD 24
#define PANE_X   (TYPE_RAIL_W + 16)        /* same as the list window */
#define PANE_W   (1248 - PANE_X)
/* The stack (card, reference box, three buttons, count) sits midway between the
 * title (bottom at about y 36) and the Close / Start row (top at y 616). The
 * stack is 350 px high with a one-line count, so its top is 36 + (580-350)/2 =
 * 151, i.e. 45 px above where it was. */
#define STACK_DY (-45)
#define BTN_GAP  24                       /* between Close, Self-spot and Start */

static lv_obj_t *s_modal   = NULL;
static lv_obj_t *s_panel   = NULL;
static lv_obj_t *s_ta_ref  = NULL;
static lv_obj_t *s_keyboard = NULL;
/* One button per programme in settings.c's k_act[], index 1..N-1. Index 0 is
 * "not activating" and has no button. Sized from the table rather than
 * written out, so adding a programme there adds its button here. */
#define ACT_BTN_MAX 24
static lv_obj_t *s_rail = NULL, *s_card = NULL, *s_card_ic = NULL, *s_card_name = NULL;
static lv_obj_t *s_lbl_count = NULL;
static lv_obj_t *s_lbl_desc  = NULL;   /* what the chosen programme is */
static lv_obj_t *s_btn_go = NULL, *s_lbl_go = NULL;
static uint8_t   s_sel_type = 1;    // editing state: a k_act[] index

bool activation_is_running(void) { return settings_get_activation_type() != 0; }

bool activation_describe(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return false;
    out[0] = '\0';
    const char *sig = settings_activation_sig_name();
    char ref[16];
    if (!sig || !settings_get_activation_ref(ref, sizeof(ref))) return false;
    snprintf(out, out_sz, "%s %s", sig, ref);
    return true;
}

// F03 self-spot: a button (POTA activation only) and a box that shows what
// will be posted. Nothing leaves the device before "Post spot".
static lv_obj_t *s_btn_cancel = NULL;
static lv_obj_t *s_btn_spot = NULL, *s_spot_box = NULL, *s_spot_line = NULL;
static lv_obj_t *s_spot_ta = NULL, *s_spot_title = NULL;
static char      s_spot_call[16], s_spot_ref[16], s_spot_mode[16];
static uint32_t  s_spot_hz;

static void spot_box_close(void)
{
    if (s_spot_box) lv_obj_add_flag(s_spot_box, LV_OBJ_FLAG_HIDDEN);
    if (s_keyboard) lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
}

static uint8_t type_of(const char *sig);

static void modal_close(void)
{
    spot_box_close();
    if (s_modal) lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

static uint32_t sel_color(int *idx_out)
{
    for (int c = 0; c < CAT_COUNT; c++)
        if (type_of(places_cat_name[c]) == s_sel_type) { if (idx_out) *idx_out = c + 1; return type_rail_color(c + 1); }
    if (idx_out) *idx_out = -1;
    return 0x8e969e;
}

// Reflects the LIVE session, not the edit state: the count and the primary
// button describe what is actually running right now.
/* Close, Self-spot (only while a POTA activation runs) and Start sit together
 * in the middle of the pane, BTN_GAP apart (operator, 2026-12-18). */
static void place_bottom_row(void)
{
    if (!s_btn_cancel || !s_btn_go) return;
    bool spot = s_btn_spot && !lv_obj_has_flag(s_btn_spot, LV_OBJ_FLAG_HIDDEN);
    const int wc = 200, ws = 260, wg = 340;
    int total = wc + BTN_GAP + wg + (spot ? ws + BTN_GAP : 0);
    int x = PANE_X + (PANE_W - total) / 2;
    lv_obj_align(s_btn_cancel, LV_ALIGN_BOTTOM_LEFT, x, 0);
    x += wc + BTN_GAP;
    if (spot) { lv_obj_align(s_btn_spot, LV_ALIGN_BOTTOM_LEFT, x, 0); x += ws + BTN_GAP; }
    lv_obj_align(s_btn_go, LV_ALIGN_BOTTOM_LEFT, x, 0);
}

static void refresh(void)
{
    int sel_idx;
    uint32_t sc = sel_color(&sel_idx);
    if (s_rail) type_rail_select(s_rail, sel_idx, false, false);
    if (s_card) {
        lv_obj_set_style_border_color(s_card, lv_color_hex(sc), 0);
        lv_label_set_text(s_card_ic, sel_idx > 0 ? type_rail_icon(sel_idx) : type_rail_icon(CAT_COUNT));
        lv_obj_set_style_text_color(s_card_ic, lv_color_hex(sc), 0);
        lv_label_set_text(s_card_name, s_sel_type == SETTINGS_ACT_OTHER ? settings_activation_other_label()
                                                                       : sel_idx > 0 ? places_cat_name[sel_idx - 1] : "");
        lv_obj_set_style_text_color(s_card_name, lv_color_hex(sc), 0);
    }
    /* The placeholder is the chosen programme's own reference format. A
     * single example covering seven schemes would be an example of none of
     * them, and the format is the part an operator gets wrong. */
    if (s_ta_ref) {
        const char *hint = settings_activation_ref_hint(s_sel_type);
        lv_textarea_set_placeholder_text(s_ta_ref, hint ? hint : "");
    }
    /* ⭐ WHAT THE PROGRAMME IS, under the field (operator, 2026-10-27).
     * Follows the BUTTON, not the running session: it is there to help
     * someone choose, and the moment it is most needed is before anything
     * is running. One line each - the window answers "which of these do I
     * want", not "teach me the hobby". */
    if (s_lbl_desc) {
        const char *d = settings_activation_desc(s_sel_type);
        lv_label_set_text(s_lbl_desc, d ? d : "");
    }

    char running[32];
    bool on = activation_describe(running, sizeof(running));

    if (s_lbl_count) {
        if (on) {
            char ref[16];
            settings_get_activation_ref(ref, sizeof(ref));
            int n = adif_log_count_activation(ref);
            char b[160];   // room for the completeness line below
            // The programme's own threshold - POTA 10, SOTA 4, WWFF 44 -
            // which turns a bare number into an answer to "can I go home
            // yet". 0 where the programme publishes none, and then the line
            // says the count and claims nothing.
            int target = settings_activation_target();
            /* #263 (Don WB0LQW): this panel already answers "can I go home
               yet", and "3 of these may not count" is the same question, so
               it belongs on the same line rather than behind another button.
               Shown ONLY when something is wrong - a clean log says nothing
               extra, because a tick here would read as "POTA will accept
               this" and the Tab5 cannot know that. Same single walk the web
               Check log button uses (adif_log_check), so the two screens
               cannot give different answers. */
            adif_log_check_t chk;
            adif_log_check(true, &chk, NULL, 0);
            int off = target
                ? snprintf(b, sizeof(b), "Running: %s\n%d contact%s logged (need %d)",
                           running, n, n == 1 ? "" : "s", target)
                : snprintf(b, sizeof(b), "Running: %s\n%d contact%s logged",
                           running, n, n == 1 ? "" : "s");
            if (chk.with_problems > 0 && off > 0 && off < (int)sizeof(b))
                snprintf(b + off, sizeof(b) - (size_t)off,
                         "\n%d may be incomplete - check the log in the web UI",
                         chk.with_problems);
            lv_label_set_text(s_lbl_count, b);
            lv_obj_set_style_text_color(s_lbl_count,
                                        lv_color_hex((target && n >= target) ? 0x60D060
                                                                             : 0xFFC864), 0);
        } else {
            lv_label_set_text(s_lbl_count, "No activation running.\nQSOs log normally.");
            lv_obj_set_style_text_color(s_lbl_count, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
        }
    }

    if (s_btn_spot) {
        const char *sig = on ? settings_activation_sig_name() : NULL;
        if (sig && !strcmp(sig, "POTA")) lv_obj_clear_flag(s_btn_spot, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_btn_spot, LV_OBJ_FLAG_HIDDEN);
        place_bottom_row();
    }

    if (s_lbl_go && s_btn_go) {
        lv_label_set_text(s_lbl_go, on ? "Stop activation" : "Start activation");
        lv_obj_set_style_bg_color(s_btn_go, lv_color_hex(on ? 0x962020 : 0x2e8b3a), 0);
        lv_obj_set_style_border_color(s_btn_go, lv_color_hex(on ? 0xc04040 : 0x4caf50), 0);
    }
}

static void rail_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 1 || i > CAT_COUNT) return;
    uint8_t t = type_of(places_cat_name[i - 1]);
    if (!t) return;
    s_sel_type = t;
    refresh();
}

/* ⛔ ONE STOP FOR BOTH SURFACES. The per-activation ADIF (T110) was written
 * here, in the Tab5's button handler, while the web's set_activation(0) went
 * straight to settings - so stopping from the browser silently skipped the
 * file. That is the Tab5/web split this project keeps re-finding (T82, T83,
 * T107, and the activation picker), and the answer is the same every time: one
 * function, both callers.
 *
 * Fills `note` with what to tell the operator, and returns the number of
 * records exported (0 or -1 when none were). */
int activation_stop(char *note, size_t note_sz)
{
    if (note && note_sz) note[0] = '\0';
    if (!activation_is_running()) {
        if (note && note_sz) snprintf(note, note_sz, "No activation was running");
        return -1;
    }
    char was[32];
    activation_describe(was, sizeof(was));

    /* BEFORE the session is cleared - clearing it is what makes the reference
     * unavailable, so reading it afterwards exports nothing. */
    char ref[24], path[96];
    int exported = -1;
    if (settings_get_activation_ref(ref, sizeof(ref)))
        exported = adif_log_export_activation(ref, path, sizeof(path));

    settings_set_activation(0, NULL);
    ESP_LOGI(TAG, "activation stopped (was %s), exported %d", was, exported);

    if (note && note_sz) {
        if (exported > 0) {
            const char *base = strrchr(path, '/');
            snprintf(note, note_sz, "Activation stopped - %d QSOs saved as %s",
                     exported, base ? base + 1 : path);
        } else {
            snprintf(note, note_sz, sd_archive_is_mounted()
                     ? "Activation stopped - no contacts today, no file written"
                     : "Activation stopped - no SD card, no file written");
        }
    }
    return exported;
}

static void go_btn_cb(lv_event_t *e)
{
    (void)e;
    if (activation_is_running()) {
        char note[160];
        activation_stop(note, sizeof(note));
        ui_toast(note);
        refresh();
        return;
    }
    const char *ref = s_ta_ref ? lv_textarea_get_text(s_ta_ref) : NULL;
    if (!ref || !ref[0]) {
        ui_toast("Enter the park or summit reference first");
        return;
    }
    if (s_sel_type == SETTINGS_ACT_OTHER &&
        !strcmp(settings_activation_other_label(), "Other")) {
        ui_toast("Pick the place under Places nearby");
        return;
    }
    settings_set_activation(s_sel_type, ref);
    if (!activation_is_running()) {          // rejected (empty after trimming)
        ui_toast("That reference is not usable");
        return;
    }
    char now[32];
    activation_describe(now, sizeof(now));
    ESP_LOGI(TAG, "activation started: %s", now);
    char t[64];
    snprintf(t, sizeof(t), "Activating %s", now);
    ui_toast(t);
    refresh();
}

/* ⭐ NEXT TO THE REFERENCE FIELD, because this is where the operator is when
 * planning - he has just picked a programme and is about to type a park.
 * "Which park is somebody already doing tonight" is the same thought. */
static void on_air_btn_cb(lv_event_t *e) { (void)e; field_list_show_on_air(); }
static void places_btn_cb(lv_event_t *e) { (void)e; field_list_show_places(settings_activation_sig_name_for(s_sel_type)); }

static void sched_btn_cb(lv_event_t *e)
{
    (void)e;
    sched_modal_show();
}

static void cancel_btn_cb(lv_event_t *e) { (void)e; modal_close(); }

static void ta_focused_cb(lv_event_t *e)
{
    if (!s_keyboard) return;
    lv_keyboard_set_textarea(s_keyboard, lv_event_get_target(e));
    ui_osk_show(s_keyboard);
}

static void keyboard_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL)
        lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *make_btn(lv_obj_t *parent, const char *text, int w, int h,
                          lv_align_t align, int x, int y,
                          lv_event_cb_t cb, void *ud, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, align, x, y);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    return b;
}

static const char *spot_page_mode(void)
{
    switch (ui_mode_get()) {
    case UI_MODE_FT8:
        return ft8_op_mode_get() == FT8_OP_MODE_FT8 ? "FT8" :
               ft8_op_mode_get() == FT8_OP_MODE_FT4 ? "FT4" : "JS8";
    case UI_MODE_RTTY:
        return psk31_mode_active() ? "PSK31" : olivia_mode_active() ? "OLIVIA" : "RTTY";
    default:
        return NULL;
    }
}

static void spot_cancel_cb(lv_event_t *e) { (void)e; spot_box_close(); }

static void spot_post_cb(lv_event_t *e)
{
    (void)e;
    char json[400];
    if (!self_spot_json(json, sizeof json, s_spot_call, s_spot_ref, s_spot_hz,
                        s_spot_mode, lv_textarea_get_text(s_spot_ta))) {
        ui_toast("Spot not sent: call, park or frequency missing");
        return;
    }
    const char *why = self_spot_post(json);
    if (why) { ui_toast(why); return; }
    spot_box_close();
}

const char *activation_spot_values(char call[16], char ref[16], char mode[16], uint32_t *hz)
{
    settings_get_my_callsign(call, 16);
    if (!call[0]) return "Set your callsign first";
    if (!settings_get_activation_ref(ref, 16)) return "Start an activation first";
    *hz = cat_get_frequency();
    if (!*hz) return "No radio frequency to spot";
    // RTTY, PSK31 and Olivia: spot the signal, the number Freq shows, not the dial.
    if (ui_mode_get() == UI_MODE_RTTY) *hz += rtty_screen_view_mark_offset_hz();
    snprintf(mode, 16, "%s", self_spot_mode(spot_page_mode(), cat_get_mode_str()));
    return NULL;
}

static void spot_btn_cb(lv_event_t *e)
{
    (void)e;
    const char *why = activation_spot_values(s_spot_call, s_spot_ref, s_spot_mode, &s_spot_hz);
    if (why) { ui_toast(why); return; }
    char line[96];
    snprintf(line, sizeof line, "%s   %s   %lu.%lu kHz   %s", s_spot_call, s_spot_ref,
             (unsigned long)(s_spot_hz / 1000), (unsigned long)((s_spot_hz % 1000) / 100),
             s_spot_mode);
    lv_label_set_text(s_spot_line, line);
    lv_label_set_text(s_spot_title, self_spot_is_test() ? "Post this spot to the TEST server?"
                                                        : "Post this spot to POTA?");
    lv_obj_clear_flag(s_spot_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_spot_box);
    lv_obj_move_foreground(s_keyboard);
}

// Built after the keyboard; covers the Activation panel and ends above the OSK.
static void spot_box_build(void)
{
    s_spot_box = lv_obj_create(s_modal);
    lv_obj_set_size(s_spot_box, ACT_PANEL_W, 420);
    lv_obj_align(s_spot_box, LV_ALIGN_TOP_MID, 0, 12);
    lv_obj_set_style_bg_color(s_spot_box, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_bg_opa(s_spot_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_spot_box, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_width(s_spot_box, 2, 0);
    lv_obj_set_style_radius(s_spot_box, 10, 0);
    lv_obj_set_style_pad_all(s_spot_box, ACT_PANEL_PAD, 0);
    lv_obj_clear_flag(s_spot_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_spot_box, LV_OBJ_FLAG_HIDDEN);

    s_spot_title = lv_label_create(s_spot_box);
    lv_obj_set_style_text_color(s_spot_title, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(s_spot_title, &lv_font_montserrat_32, 0);
    lv_obj_align(s_spot_title, LV_ALIGN_TOP_MID, 0, 0);

    s_spot_line = lv_label_create(s_spot_box);
    lv_obj_set_style_text_color(s_spot_line, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(s_spot_line, &lv_font_montserrat_32, 0);
    lv_obj_align(s_spot_line, LV_ALIGN_TOP_MID, 0, 80);

    s_spot_ta = lv_textarea_create(s_spot_box);
    lv_obj_set_size(s_spot_ta, ACT_PANEL_W - 2 * ACT_PANEL_PAD, 60);
    lv_obj_align(s_spot_ta, LV_ALIGN_TOP_LEFT, 0, 160);
    lv_textarea_set_one_line(s_spot_ta, true);
    lv_textarea_set_max_length(s_spot_ta, 60);
    lv_textarea_set_placeholder_text(s_spot_ta, "Comment (optional)");
    lv_obj_set_style_text_font(s_spot_ta, &lv_font_montserrat_24, 0);
    ui_theme_style_textarea(s_spot_ta);
    lv_obj_add_event_cb(s_spot_ta, ta_focused_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(s_spot_ta, ta_focused_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *no = make_btn(s_spot_box, "Cancel", 200, 72,
                            LV_ALIGN_BOTTOM_LEFT, 40, 0, spot_cancel_cb, NULL, NULL);
    lv_obj_set_style_bg_color(no, lv_color_hex(0x3a4149), 0);
    lv_obj_set_style_border_color(no, lv_color_hex(0x5a6169), 0);
    lv_obj_t *yes = make_btn(s_spot_box, "Post spot", 340, 72,
                             LV_ALIGN_BOTTOM_RIGHT, -40, 0, spot_post_cb, NULL, NULL);
    ui_kbd_set_buttons(yes, no);
}

// Activation type of a programme's button; 0 if it has none.
static uint8_t type_of(const char *sig)
{
    if (!strcmp(sig, "Other")) return SETTINGS_ACT_OTHER;
    for (uint8_t t = 1; t < settings_activation_type_count(); t++) {
        if (t == SETTINGS_ACT_OTHER) continue;
        const char *n = settings_activation_sig_name_for(t);
        if (n && !strcmp(n, sig)) return t;
    }
    return 0;
}

static void modal_build(void)
{
    if (s_modal) return;
    if (s_modal) return;
    lv_obj_t *scr = lv_screen_active();

    s_modal = lv_obj_create(scr);
    lv_obj_set_size(s_modal, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_modal, 0, 0);
    lv_obj_set_style_bg_color(s_modal, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_bg_opa(s_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_modal, 0, 0);
    lv_obj_set_style_radius(s_modal, 0, 0);
    lv_obj_set_style_pad_all(s_modal, 0, 0);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);

    /* Same frame as the Places / On air list (pad 16, rail at 0,0, pane at
     * PANE_X), so choosing Places swaps only the right-hand side. */
    s_panel = lv_obj_create(s_modal);
    lv_obj_set_size(s_panel, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_panel, 0, 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_panel, 0, 0);
    lv_obj_set_style_radius(s_panel, 0, 0);
    lv_obj_set_style_pad_all(s_panel, 16, 0);
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);

    s_rail = type_rail_build(s_panel, rail_cb);

    lv_obj_t *title = lv_label_create(s_panel);
    lv_label_set_text(title, "Activation");
    lv_obj_set_style_text_color(title, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_32, 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, PANE_X, 0);

    /* What the chosen programme is. The stack below it sits low, next to the
     * Close / Start row, with the title alone above it. */
    s_card = lv_obj_create(s_panel);
    lv_obj_set_size(s_card, PANE_W, 128);
    lv_obj_align(s_card, LV_ALIGN_TOP_LEFT, PANE_X, 196 + STACK_DY);
    lv_obj_set_style_bg_color(s_card, lv_color_hex(0x161d25), 0);
    lv_obj_set_style_border_width(s_card, 6, 0);
    lv_obj_set_style_border_side(s_card, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_radius(s_card, 6, 0);
    lv_obj_set_style_pad_all(s_card, 0, 0);
    lv_obj_clear_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);
    s_card_ic = lv_label_create(s_card);
    lv_obj_set_style_text_font(s_card_ic, &font_ui_icons_48, 0);
    lv_obj_align(s_card_ic, LV_ALIGN_LEFT_MID, 18, 0);
    s_card_name = lv_label_create(s_card);
    lv_obj_set_style_text_font(s_card_name, &lv_font_montserrat_32, 0);
    lv_obj_align(s_card_name, LV_ALIGN_TOP_LEFT, 96, 12);
    s_lbl_desc = lv_label_create(s_card);
    lv_label_set_long_mode(s_lbl_desc, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_lbl_desc, PANE_W - 96 - 20);
    lv_obj_align(s_lbl_desc, LV_ALIGN_TOP_LEFT, 96, 56);
    lv_obj_set_style_text_font(s_lbl_desc, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_desc, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_label_set_text(s_lbl_desc, "");

    s_ta_ref = lv_textarea_create(s_panel);
    lv_obj_set_size(s_ta_ref, PANE_W, 72);
    lv_obj_align(s_ta_ref, LV_ALIGN_TOP_LEFT, PANE_X, 340 + STACK_DY);
    lv_textarea_set_one_line(s_ta_ref, true);
    lv_textarea_set_max_length(s_ta_ref, 15);
    /* Set from the chosen programme in refresh(); this is only what shows
       before the first refresh runs. */
    lv_textarea_set_placeholder_text(s_ta_ref, "DL-0123");
    lv_obj_set_style_text_font(s_ta_ref, &lv_font_montserrat_24, 0);
    ui_theme_style_textarea(s_ta_ref);
    lv_obj_add_event_cb(s_ta_ref, ta_focused_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(s_ta_ref, ta_focused_cb, LV_EVENT_CLICKED, NULL);  /* see ui_osk_show() */

    {
        static const struct { const char *icon, *text; lv_event_cb_t cb; uint32_t bg, fg; } k[] = {
            { TI_CALENDAR, "Scheduled", sched_btn_cb,  0x1d3a5c, 0x8fc4ff },
            { "\xEF\x87\xA9", "On air now", on_air_btn_cb, 0x5a2a24, 0xff9a8c },     // F32
            { TI_PIN, "Places nearby", places_btn_cb, 0x5a4410, 0xffc864 },             // F33
        };
        const int gap = 10, bw = (PANE_W - 2 * gap) / 3;
        for (int i = 0; i < 3; i++) {
            lv_obj_t *b = lv_btn_create(s_panel);
            lv_obj_set_size(b, bw, 72);
            lv_obj_align(b, LV_ALIGN_TOP_LEFT, PANE_X + i * (bw + gap), 428 + STACK_DY);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_bg_color(b, lv_color_hex(k[i].bg), 0);
            lv_obj_set_style_border_width(b, 0, 0);
            lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(b, 10, 0);
            lv_obj_add_event_cb(b, k[i].cb, LV_EVENT_CLICKED, NULL);
            lv_obj_t *ic = lv_label_create(b);
            lv_label_set_text(ic, k[i].icon);
            lv_obj_set_style_text_font(ic, &font_ui_icons_28, 0);
            lv_obj_set_style_text_color(ic, lv_color_hex(k[i].fg), 0);
            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, k[i].text);
            lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
            lv_obj_set_style_text_color(l, lv_color_hex(k[i].fg), 0);
        }
    }

    s_lbl_count = lv_label_create(s_panel);
    lv_label_set_long_mode(s_lbl_count, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_lbl_count, PANE_W);
    lv_obj_set_style_text_font(s_lbl_count, &lv_font_montserrat_24, 0);
    lv_obj_align(s_lbl_count, LV_ALIGN_TOP_LEFT, PANE_X, 516 + STACK_DY);
    lv_label_set_text(s_lbl_count, "");

    lv_obj_t *cancel_btn = make_btn(s_panel, LV_SYMBOL_CLOSE "  Close", 200, 72,
                                    LV_ALIGN_BOTTOM_LEFT, PANE_X, 0, cancel_btn_cb, NULL, NULL);
    s_btn_cancel = cancel_btn;
    lv_obj_set_style_bg_color(cancel_btn, lv_color_hex(0x333a42), 0);
    lv_obj_set_style_border_width(cancel_btn, 0, 0);

    s_btn_go = make_btn(s_panel, "Start activation", 340, 72,
                        LV_ALIGN_BOTTOM_RIGHT, 0, 0, go_btn_cb, NULL, &s_lbl_go);

    // F03: shown by refresh() only while a POTA activation runs.
    s_btn_spot = make_btn(s_panel, "Self-spot", 260, 72,
                          LV_ALIGN_BOTTOM_LEFT, PANE_X + (PANE_W - 260) / 2, 0, spot_btn_cb, NULL, NULL);
    lv_obj_add_flag(s_btn_spot, LV_OBJ_FLAG_HIDDEN);
    place_bottom_row();

    // Physical keyboard: Enter -> the primary action, Esc -> close.
    ui_kbd_set_buttons(s_btn_go, cancel_btn);

    s_keyboard = lv_keyboard_create(s_modal);
    ui_theme_style_keyboard(s_keyboard);
    lv_obj_set_size(s_keyboard, LV_PCT(100), 280);
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    ui_theme_keyboard_attach_caps_cycle_upper(s_keyboard);
    lv_obj_set_style_text_font(s_keyboard, &lv_font_montserrat_28, 0);   /* as Store-area / JS8 text */
    lv_obj_add_event_cb(s_keyboard, keyboard_event_cb, LV_EVENT_ALL, NULL);
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);

    spot_box_build();

    ESP_LOGI(TAG, "Activation modal built");
}

void activation_modal_init(void) { modal_build(); }
void activation_modal_hide(void) { modal_close(); }

void activation_modal_show(void)
{
    modal_build();
    // Pre-fill from the running session so stopping and restarting the same
    // reference does not mean re-typing it, and so the type buttons agree with
    // what is actually running.
    char ref[16];
    if (settings_get_activation_ref(ref, sizeof(ref))) {
        lv_textarea_set_text(s_ta_ref, ref);
        s_sel_type = settings_get_activation_type();
    }
    refresh();
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
}

void activation_modal_prefill(const char *sig, const char *ref)
{
    activation_modal_show();
    // A running activation keeps its own reference on screen.
    if (activation_is_running()) { ui_toast("Stop the running activation first"); return; }
    uint8_t found = type_of(sig);
    if (found == SETTINGS_ACT_OTHER) found = 0;
    if (!found) { settings_set_activation_sig(sig); found = SETTINGS_ACT_OTHER; }
    s_sel_type = found;
    lv_textarea_set_text(s_ta_ref, ref);
    refresh();
}
