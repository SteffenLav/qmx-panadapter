// Manual CW/SSB QSO entry - see manual_log_modal.h.
//
// Structurally based on js8_text_modal.c (modal + textareas + the project's
// on-screen keyboard), extended to three fields.
//
// ⭐ NOTHING THE DEVICE KNOWS IS ASKED FOR. Brian KB9WFS: "you only need the
// worked station call and RST. The rest is there already." Name, QTH and
// Remarks (T181, Gyula HA3HZ) are a second row the operator may leave empty;
// they never block the Log button. Date, time, frequency, band, mode, our callsign, our grid
// and the running activation all come from the device at the moment Log is
// pressed. Anything the Tab5 already knows and asks for anyway is a chance to
// log it wrong.
//
// ⭐ THE REPORTS ARE PRE-FILLED FROM THE MODE. CW defaults to 599 and a phone
// mode to 59, which is what the great majority of contacts actually exchange -
// so the common case is: type the call, press Log. They stay editable, and
// clearing one logs no report rather than a wrong one.
//
// ⭐ IT STAYS OPEN AFTER LOGGING. A run of CW contacts is not one dialog at a
// time: Log writes the record, clears the callsign, keeps the reports, and
// says what it wrote. Closing is a separate, deliberate press.
//
// ⭐ IT DOES NOT BLOCK THE SCREEN, AND IT MOVES (T204, Pete WK8S 2026-11-16:
// "it covers the next signal I may want to work. I'd like to keep the log
// window open while I move to next signal"). Keeping it open was useless
// while a full-screen dimmed layer under it caught every tap: the waterfall,
// the spectrum and the spots could not be reached. That layer is now
// transparent and lets taps through, and the window can be dragged by its
// body (ui_drag.c). It keeps its place between opens.

#include "manual_log_modal.h"
#include "feat/psk31_mode.h"
#include "rtty_log.h"
#include "ft8_test.h"        // ft8_op_mode_name
#include "feat/olivia_mode.h"
#include "activation_modal.h"
#include "adif/adif_log.h"
#include "log_free_text.h"
#include "cat/cat.h"
#include "net/spots.h"
#include "storage/settings.h"
#include "ui_theme.h"
#include "ui.h"
#include "ui_drag.h"
#include "ui_mode.h"
#include "lvgl.h"
#include "esp_log.h"
#include <ctype.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

static const char *TAG = "manual_log";

static lv_obj_t *s_modal    = NULL;
static lv_obj_t *s_panel    = NULL;
static lv_obj_t *s_ta_call  = NULL;
static lv_obj_t *s_ta_sent  = NULL;
static lv_obj_t *s_ta_rcvd  = NULL;
static lv_obj_t *s_ta_name  = NULL;   /* T181: the three are optional */
static lv_obj_t *s_ta_qth   = NULL;
static lv_obj_t *s_ta_rem   = NULL;
static lv_obj_t *s_hdr_lbl  = NULL;   /* freq / mode / UTC, refreshed on show */
static lv_obj_t *s_note_lbl = NULL;   /* what was just logged, or why not */
static lv_obj_t *s_btn_log  = NULL;
static lv_obj_t *s_keyboard = NULL;
static bool      s_open     = false;
/* The callsign came from a tapped spot, so logging it should also retire
 * that pick - the next contact must not be offered a station already in
 * the log. Only a pick-sourced entry clears it; a hand-typed one leaves
 * the pick alone, since the operator may still be working that station. */
static bool      s_from_pick = false;

/* ⛔ THE MODE IS THE RADIO'S, NOT A GUESS FROM THE FREQUENCY. cat_get_mode_str()
 * is what the top bar shows, so the logged mode is the one the operator can see
 * while typing. A dead CAT link leaves it empty, and the Log button refuses
 * rather than writing a record with no MODE field - an ADIF record without one
 * is rejected by LoTW and is awkward to repair by hand later. */
const char *manual_log_mode(void)
{
    /* On a page that owns a digital mode, the PAGE names what is being sent:
     * the radio only says "DiGi", which is not an ADIF mode (LoTW rejects the
     * record). Elsewhere in DiGi nothing names it, so there is no mode and the
     * contact is not written with a wrong one. */
    if (ui_mode_get() == UI_MODE_RTTY) return rtty_log_mode();   /* F06 */
    if (ui_mode_get() == UI_MODE_FT8)  return ft8_op_mode_name();
    const char *m = cat_get_mode_str();
    if (!m || !m[0] || strncmp(m, "DiGi", 4) == 0) return "";
    return m;
}

const char *manual_log_no_mode_reason(void)
{
    const char *m = cat_get_mode_str();
    return (m && m[0]) ? "DiGi: log from the FT8, RTTY, PSK31 or Olivia page"
                       : "No CAT - the radio must be connected to log";
}

/* "599" for CW and RTTY, "59" for anything else. The QMX's mode strings are "CW",
 * "CW-R", "USB", "LSB", "DiGi" and "AM"; only the CW pair take the readability
 * -strength-tone form. */
static const char *default_rst(void)
{
    const char *m = manual_log_mode();
    return (m[0] == 'C' || m[0] == 'c' || m[0] == 'R' || m[0] == 'P') ? "599" : "59";   /* CW, RTTY: RST */
}

/* T120 - THE RECEIVED REPORT'S S DIGIT IS MEASURED, THE OTHER TWO ARE NOT.
 * Gyula HA3HZ: every contact reported 59 or 599 says nothing, and the device
 * is already measuring the signal. It is, at 1.6 Hz, to draw the S-meter -
 * ui_smeter_recent_peak() just hands over the strongest reading of the last
 * few seconds.
 *
 * ⛔ ONLY the S. The other two digits are NOT measurable and are left alone:
 *   R  readability is what the OPERATOR heard. A machine can measure a signal;
 *      it cannot know whether the call was copied. The CW decoder's error rate
 *      is a different quantity and printing it as R would be a lie.
 *   T  tone quality IS measurable in principle - hum sidebands, chirp across a
 *      key-down, click skirts - but every synthesised transmitter on the air
 *      today is T9, so the DSP would buy a digit that is already correct.
 *
 * ⛔ THE SENT REPORT IS NEVER TOUCHED. What we send is the operator's
 * judgement of a signal this device cannot hear at all.
 *
 * S-units above 9 clamp to 9: RST has one digit, and "S9+20" is not a report.
 * No reading in the window (meter never sampled, or the screen was under a
 * full-screen overlay the whole time) falls back to default_rst() rather than
 * offering S0 - absence of a measurement is not a weak signal. */
static void measured_rst_rcvd(char *buf, size_t len)
{
    int units;
    if (!ui_smeter_recent_peak(&units)) {
        snprintf(buf, len, "%s", default_rst());
        return;
    }
    if (units < 1) units = 1;
    if (units > 9) units = 9;

    const char *m = manual_log_mode();
    bool cw = (m[0] == 'C' || m[0] == 'c' || m[0] == 'R');   /* RTTY reports RST too */
    /* R stays 5 and T stays 9 - the defaults the operator would have typed. */
    if (cw) snprintf(buf, len, "5%d9", units);
    else    snprintf(buf, len, "5%d",  units);
}

static void modal_close(void)
{
    if (!s_modal || !s_open) return;
    if (s_keyboard) lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    s_open = false;
}

/* Trim both ends and upper-case in place - a callsign typed with the keyboard's
 * caps off is the same callsign, and ADIF wants it upper. */
static void clean_call(const char *in, char *out, size_t out_sz)
{
    size_t n = 0;
    if (out_sz == 0) return;
    while (*in && isspace((unsigned char)*in)) in++;
    while (*in && n + 1 < out_sz) {
        unsigned char c = (unsigned char)*in++;
        out[n++] = (char)toupper(c);
    }
    while (n > 0 && isspace((unsigned char)out[n - 1])) n--;
    out[n] = '\0';
}

/* Enabled only once there is something to log. A disabled Log button is the
 * honest answer to an empty field - more honest than logging a blank call and
 * leaving the operator to find it in the log later. */
static void refresh_log_enabled(void)
{
    if (!s_btn_log || !s_ta_call) return;
    char call[32];
    clean_call(lv_textarea_get_text(s_ta_call), call, sizeof(call));
    bool ok = call[0] && manual_log_mode()[0];
    if (ok) lv_obj_clear_state(s_btn_log, LV_STATE_DISABLED);
    else    lv_obj_add_state(s_btn_log, LV_STATE_DISABLED);
}

static void ta_changed_cb(lv_event_t *e)
{
    (void)e;
    refresh_log_enabled();
}

/* The keyboard follows whichever field was tapped. Same reasoning as
 * js8_text_modal.c: re-aligning and re-showing on every focus is what stops the
 * keyboard disappearing for good after a close. */
static void ta_focused_cb(lv_event_t *e)
{
    lv_obj_t *ta = lv_event_get_target(e);
    if (!s_keyboard) return;
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(s_keyboard, ta);
    /* A window dragged low would end up under the on-screen keyboard (280 px). */
    if (!ui_phys_kbd_active()) ui_drag_keep_above(s_panel, 720 - 280);
    ui_osk_show(s_keyboard);
}

static void header_refresh(void)
{
    if (!s_hdr_lbl) return;
    uint32_t hz = ui_get_dial_freq_hz();
    const char *mode = manual_log_mode();
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    char b[96];
    snprintf(b, sizeof(b), "%.3f MHz   %s   %02d:%02dZ",
             hz / 1e6, mode[0] ? mode : "no CAT", tm.tm_hour, tm.tm_min);
    lv_label_set_text(s_hdr_lbl, b);
}

static void note_set(const char *txt, uint32_t col)
{
    if (!s_note_lbl) return;
    lv_label_set_text(s_note_lbl, txt);
    lv_obj_set_style_text_color(s_note_lbl, lv_color_hex(col), 0);
}

static void log_cb(lv_event_t *e)
{
    (void)e;
    char call[32];
    clean_call(lv_textarea_get_text(s_ta_call), call, sizeof(call));
    if (!call[0]) return;

    const char *mode = manual_log_mode();
    if (!mode[0]) {
        /* No CAT means no mode and no frequency worth writing. Refusing is the
         * only honest option: a record with the wrong band is worse in a log
         * than a record that was never made. */
        note_set(manual_log_no_mode_reason(), UI_COLOR_DANGER);
        return;
    }

    SETTINGS_ON_HEAP(cfg);
    settings_load_all(cfg);

    const char *sent = lv_textarea_get_text(s_ta_sent);
    const char *rcvd = lv_textarea_get_text(s_ta_rcvd);

    char om[24];
    char name[ADIF_NAME_MAX], qth[ADIF_QTH_MAX], rem[ADIF_COMMENT_MAX];
    log_free_text(name, sizeof name, lv_textarea_get_text(s_ta_name));
    log_free_text(qth,  sizeof qth,  lv_textarea_get_text(s_ta_qth));
    log_free_text(rem,  sizeof rem,  lv_textarea_get_text(s_ta_rem));
    adif_qso_t qso = {
        .their_call = call,
        .my_call    = cfg->my_callsign,
        .my_grid    = cfg->my_grid,
        .their_grid = NULL,
        .freq_hz    = ui_get_dial_freq_hz(),
        .mode       = mode,
        .submode    = strcmp(mode, "OLIVIA") == 0 ? olivia_mode_submode(om, sizeof om) : NULL,
        /* An emptied field means "no report exchanged", which is a real state
         * in CW contesting and in a quick SSB contact. adif_log_record() omits
         * the field rather than writing an empty one. */
        .rst_sent   = (sent && sent[0]) ? sent : NULL,
        .rst_rcvd   = (rcvd && rcvd[0]) ? rcvd : NULL,
        .name       = name,
        .qth        = qth,
        .comment    = rem,
        .qso_time   = time(NULL),
    };
    /* OUR activation is NOT set here on purpose - adif_log_record() stamps it
     * from settings, so a hand-typed QSO cannot miss the park the automatic
     * ones carry. See the comment on adif_qso_t. */
    if (!adif_log_record(&qso)) {
        /* Refused (storage full): say so here, and keep the call in the box -
         * the operator has to log this contact somewhere else, and wiping it
         * would also wipe the only record of it on this screen. */
        note_set("NOT logged - log full: download it, then clear", UI_COLOR_DANGER);
        return;
    }
    ESP_LOGI(TAG, "logged %s %s %s/%s at %lu Hz", call, mode,
             qso.rst_sent ? qso.rst_sent : "-", qso.rst_rcvd ? qso.rst_rcvd : "-",
             (unsigned long)qso.freq_hz);

    /* Say what went in, and - while activating - how the count stands. That
     * number is the one an activator is counting in the field, so showing it
     * here saves opening the Activation window to find out. */
    char note[96], ref[24];
    if (activation_is_running() && settings_get_activation_ref(ref, sizeof(ref))) {
        int n = adif_log_count_activation(ref);
        int target = settings_activation_target();
        if (target) snprintf(note, sizeof(note), "Logged %s - %d/%d for %s", call, n, target, ref);
        else        snprintf(note, sizeof(note), "Logged %s - %d for %s", call, n, ref);
    } else {
        snprintf(note, sizeof(note), "Logged %s - %d in the log", call, adif_log_count());
    }
    note_set(note, UI_COLOR_SUCCESS);

    /* Ready for the next one: the call goes, the reports stay. In a run they
     * are the same report every time, and re-typing 599 for each contact is
     * the thing this window exists to avoid. */
    lv_textarea_set_text(s_ta_call, "");
    lv_textarea_set_text(s_ta_name, "");   /* they belong to the station just logged */
    lv_textarea_set_text(s_ta_qth, "");
    lv_textarea_set_text(s_ta_rem, "");
    if (s_from_pick) { spots_clear_pick(); s_from_pick = false; }
    header_refresh();
    refresh_log_enabled();
    lv_keyboard_set_textarea(s_keyboard, s_ta_call);
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    modal_close();
}

/* The keyboard's own tick and cross: READY logs, CANCEL closes - the same
 * meaning they have in every other modal here. */
static void keyboard_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        /* The tick steps through the fields and logs from the last one, so
         * Name, QTH and Remarks can be typed after the callsign. The Log
         * button logs from any field. */
        lv_obj_t *cur  = lv_keyboard_get_textarea(s_keyboard);
        lv_obj_t *next = cur == s_ta_name ? s_ta_qth
                       : cur == s_ta_qth  ? s_ta_rem
                       : cur == s_ta_rem  ? NULL : s_ta_name;
        if (next) {
            if (cur) lv_obj_remove_state(cur, LV_STATE_FOCUSED);
            lv_obj_add_state(next, LV_STATE_FOCUSED);
            lv_keyboard_set_textarea(s_keyboard, next);
        } else if (!lv_obj_has_state(s_btn_log, LV_STATE_DISABLED)) {
            log_cb(NULL);
        }
    } else if (code == LV_EVENT_CANCEL) {
        modal_close();
    }
}

/* One field: label above, textarea below, at x with width w. */
static lv_obj_t *field_create(const char *label, int x, int y, int w, int maxlen)
{
    lv_obj_t *l = lv_label_create(s_panel);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, x, y);

    lv_obj_t *ta = lv_textarea_create(s_panel);
    lv_obj_set_size(ta, w, 56);
    lv_obj_align(ta, LV_ALIGN_TOP_LEFT, x, y + 32);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, maxlen);
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_24, 0);
    ui_theme_style_textarea(ta);
    lv_obj_set_style_text_color(ta, lv_color_hex(UI_COLOR_TEXT_MUTED),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(ta, ta_focused_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(ta, ta_focused_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(ta, ta_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    return ta;
}

static void modal_build(void)
{
    if (s_modal) return;

    lv_obj_t *scr = lv_screen_active();

    s_modal = lv_obj_create(scr);
    lv_obj_set_size(s_modal, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_modal, 0, 0);
    /* A holder, not a scrim: transparent and not clickable, so a tap that
     * misses the window reaches the page under it (T204). */
    lv_obj_set_style_bg_opa(s_modal, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(s_modal, 0, 0);
    lv_obj_set_style_radius(s_modal, 0, 0);
    lv_obj_set_style_pad_all(s_modal, 0, 0);
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);

    /* Top-aligned for the same reason js8_text_modal is: the on-screen keyboard
     * owns the bottom 280 px, and a centred panel ends up behind it. */
    s_panel = lv_obj_create(s_modal);
    /* 300, was 340: the buttons sit right under the fields now (operator,
     * 2026-11-16: remove the dead space, centre the buttons). */
    /* T181: 396 high for the second row. Top at 30 so the whole window stays
     * above the keyboard (720 - 280 = 440). */
    lv_obj_set_size(s_panel, 900, 396);
    lv_obj_align(s_panel, LV_ALIGN_TOP_MID, 0, 30);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_panel, 10, 0);
    lv_obj_set_style_pad_all(s_panel, 20, 0);
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    /* No dimmed layer behind it: a brighter, wider border keeps it reading
     * as on top. NOT a shadow - a 24 px shadow is redrawn on every drag step
     * and made the drag lag (bench1 2026-11-16). */
    lv_obj_set_style_border_color(s_panel, lv_color_hex(0x8a93a0), 0);
    lv_obj_set_style_border_width(s_panel, 3, 0);

    lv_obj_t *title = lv_label_create(s_panel);
    lv_label_set_text(title, "Log a contact");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    /* ⭐ WHAT WILL BE WRITTEN, shown rather than asked for. The operator can
     * see the band and mode the record will carry before pressing Log, which
     * is the only check that catches a dial left on the wrong band. */
    s_hdr_lbl = lv_label_create(s_panel);
    lv_obj_set_style_text_font(s_hdr_lbl, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_hdr_lbl, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align(s_hdr_lbl, LV_ALIGN_TOP_RIGHT, 0, 6);
    lv_label_set_text(s_hdr_lbl, "");

    s_ta_call = field_create("Callsign",  0,   50, 420, 16);
    s_ta_sent = field_create("RST sent",  450, 50, 190, 8);
    s_ta_rcvd = field_create("RST rcvd",  670, 50, 190, 8);
    lv_textarea_set_placeholder_text(s_ta_call, "K1ABC");
    s_ta_name = field_create("Name",    0,   146, 250, ADIF_NAME_MAX - 1);
    s_ta_qth  = field_create("QTH",     266, 146, 250, ADIF_QTH_MAX - 1);
    s_ta_rem  = field_create("Remarks", 532, 146, 328, ADIF_COMMENT_MAX - 1);

    s_note_lbl = lv_label_create(s_panel);
    lv_label_set_long_mode(s_note_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_note_lbl, 820);
    lv_obj_set_style_text_align(s_note_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_note_lbl, LV_ALIGN_TOP_MID, 0, 320);   /* under the buttons */
    lv_obj_set_style_text_font(s_note_lbl, &lv_font_montserrat_24, 0);
    lv_label_set_text(s_note_lbl, "");

    struct { const char *lbl; uint32_t col; lv_event_cb_t cb; int dx; } btns[2] = {
        { "Log",   UI_COLOR_SUCCESS, log_cb,    98 },   /* centred pair, 16 px apart */
        { "Close", UI_COLOR_DANGER,  close_cb, -98 },
    };
    lv_obj_t *btn_close = NULL;
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_button_create(s_panel);
        lv_obj_set_size(b, 180, 64);
        lv_obj_align(b, LV_ALIGN_TOP_MID, btns[i].dx, 246);   /* right under the fields (end at 234) */
        lv_obj_set_style_bg_color(b, lv_color_hex(btns[i].col), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        /* An explicit bg_color survives LV_STATE_DISABLED - without this a
         * greyed-out Log would still be green. */
        lv_obj_set_style_bg_color(b, lv_color_hex(UI_COLOR_BT_OFF), LV_STATE_DISABLED);
        lv_obj_add_event_cb(b, btns[i].cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, btns[i].lbl);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT), 0);
        lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_MUTED), LV_STATE_DISABLED);
        lv_obj_center(l);
        if (i == 0) s_btn_log = b;
        else        btn_close = b;
    }
    lv_obj_add_state(s_btn_log, LV_STATE_DISABLED);
    ui_kbd_set_buttons(s_btn_log, btn_close);
    ui_drag_enable(s_panel);   /* T204: after its children, at its built place */

    /* The project's keyboard, not LVGL's default - the three calls are copied
     * from js8_text_modal.c rather than reinvented. */
    s_keyboard = lv_keyboard_create(s_modal);
    ui_theme_style_keyboard(s_keyboard);
    lv_obj_set_size(s_keyboard, LV_PCT(100), 280);
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    /* Caps, because a callsign is upper-case on the air and in the log. */
    ui_theme_keyboard_attach_caps_cycle_upper(s_keyboard);
    lv_obj_set_style_text_font(s_keyboard, &lv_font_montserrat_28, 0);
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_keyboard, keyboard_event_cb, LV_EVENT_READY,  NULL);
    lv_obj_add_event_cb(s_keyboard, keyboard_event_cb, LV_EVENT_CANCEL, NULL);
}

void manual_log_modal_init(void)
{
    modal_build();
}

static void manual_log_modal_show_impl(void)
{
    modal_build();
    if (s_open) return;

    /* ⭐ OPENS WITH THE STATION ALREADY IN IT when the operator got here by
     * tapping a spot (operator, 2026-10-27). The tap tuned the radio and set
     * the mode, so the device already knows who is being worked - asking for
     * the callsign again is asking for something it was just told.
     *
     * ⚠ GUARDED BY THE DIAL, not by a timer alone. spots_last_pick() answers
     * only while the radio is still within 500 Hz of where the tap put it: an
     * operator who has turned the dial away is working someone else, and a
     * stale callsign pre-filled into a log entry is worse than an empty field,
     * because it is wrong rather than missing. 30 minutes is the outer bound
     * for a radio left parked on one frequency.
     *
     * The MODE needs nothing from the pick in the normal case - the tap set it
     * on the radio, and this window reads the radio. The pick supplies it only
     * when CAT has not answered yet. */
    {
        char pick[16];
        uint8_t pmode = 0;
        if (spots_last_pick(pick, sizeof(pick), &pmode,
                            ui_get_dial_freq_hz(), 500, 30 * 60)) {
            lv_textarea_set_text(s_ta_call, pick);
            s_from_pick = true;
        } else {
            lv_textarea_set_text(s_ta_call, "");
            s_from_pick = false;
        }
    }
    /* Re-read on every open: the operator may have changed mode between
     * contacts, and a CW window offering 59 would be re-typed every time. */
    lv_textarea_set_text(s_ta_sent, default_rst());
    {
        /* Measured S for what we RECEIVED; the sent report stays the
         * operator's own. See measured_rst_rcvd(). */
        char rcvd[8];
        measured_rst_rcvd(rcvd, sizeof(rcvd));
        lv_textarea_set_text(s_ta_rcvd, rcvd);
    }
    lv_textarea_set_text(s_ta_name, "");
    lv_textarea_set_text(s_ta_qth, "");
    lv_textarea_set_text(s_ta_rem, "");
    note_set("", UI_COLOR_TEXT_SECONDARY);
    header_refresh();
    refresh_log_enabled();

    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
    s_open = true;

    /* ⛔ NO PRE-FOCUS AND NO KEYBOARD UNTIL A FIELD IS TAPPED - the tombstone
     * in ui_theme.h, and the same rule js8_text_modal.c follows. */
}

void manual_log_modal_show(void) { manual_log_modal_show_impl(); }

void manual_log_modal_show_for(const char *call)
{
    bool was_open = s_open;
    manual_log_modal_show_impl();
    /* Not over a window that was already up: the operator may be typing in it. */
    if (was_open || !call || !call[0] || !s_ta_call) return;
    lv_textarea_set_text(s_ta_call, call);
    s_from_pick = false;        /* the caller named the station, not a spot tap */
}
