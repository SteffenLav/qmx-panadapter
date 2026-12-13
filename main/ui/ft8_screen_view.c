#include <stddef.h>   // offsetof - the layout assert below
#include "ft8_screen_view.h"
#include "util/format_freq.h"   // #302
#include "ui_theme.h"
#include "ft8_screen.h"
#include "ft8_cq_modal.h"
#include "ft8_filter_modal.h"
#include "js8_text_modal.h"   // the JS8 free-text composer, opened below
#include "ft8_tone_modal.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
#include <stdbool.h>
#include "esp_timer.h"

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "cat/cat.h"
#include "ui.h"
#include "display/display.h"
#include "storage/settings.h"
#include "util/maidenhead.h"
#include "util/dxcc.h"
#include "util/country.h"

// v0.12.0: Manual FT8 TX (Reply + Call CQ) - tap a heard-station row, or
// the "Call CQ" button below, to open the confirmation modal; a small
// state indicator (armed/active, tap to cancel/abort) lives in the left
// info pane alongside "ME: <call> <grid>".
#include "ft8_tx.h"
#include "js8_ftx.h"
#include "js8_submode.h"   /* the submode table and the one refusal rule */
#include "js8_macro_modal.h"
#include "js8_target.h"
#include "ft8_qso.h"
#include "ft8_hound.h"   // Fox/Hound: a tap at a Fox calls from the hound region
#include "ft8_pileup.h"
#include "ft8_pileup_modal.h"
#include "ft8_status.h"
#include "ft8_test.h"   // ft8_op_mode_set() - FT8/FT4 sub-mode flag
#include "ft8_greylist.h"
#include "js8_page.h"
#include "js8_chat.h"
#include "ft8_robot.h"   // ft8_robot_stand_down - cancelling a TX stops the automatics
#include "ft8_tx_modal.h"
#include "identity_config.h"
#include "adif/adif_log.h"
#include "adif/award.h"     // roster: DXCC worked/confirmed tag per row (#25)
#include "adif/subdiv.h"    // roster: State code in the COUNTRY cell (#25 item 1)
#include "adif_view_modal.h"
#include "net/webserver_ws.h"  // webserver_ws_set_paused() - pause spectrum stream off Panadapter
#include "band_hop_picker.h"   // FT8/FT4 band hopping picker, shared with WSPR
#include "ft8_hop.h"

static const char *TAG = "ft8_view";

// Geometry. Display is 1280x720 landscape (sw_rotate). Top bar 60,
// bottom bar 36; middle band = 624 px.
#define TOP_BAR_H        60
#define BOTTOM_BAR_H     36
#define MID_Y            TOP_BAR_H
#define MID_H            (720 - TOP_BAR_H - BOTTOM_BAR_H)
#define MID_W            1280
#define LEFT_W           320
#define RIGHT_W          (MID_W - LEFT_W)

// Column x-offsets / widths within the row.
// Layout: SL | CALL | MESSAGE | CTY | SNR | DT | HZ | KM | AGE
// SL = slot parity (E blue / O amber). SL/CALL/MESSAGE are unchanged from
// the pre-v1.3.1 layout.
//
// The country column was cut to 3-letter codes in v1.3.1 to pay for DT and HZ
// (Roy KI0ER). It is back to spelled-out names at 126 px / ~10 characters,
// paid for by DROPPING BRG (62 px) and by AGE losing its "s" suffix (~12 px) -
// the operator's call, 2026-09-17: a bearing is derivable from the distance
// and the map, and the country is read far more often.
//
// 10 IS A COLUMN WIDTH. country_display() spells the name out when it fits and
// SHORTENS it when it does not - "Netherlan." with the full stop that marks an
// abbreviation, never a bare "Netherlan" and never the 3-letter code.
//
// ⛔ It DID return the code until 2026-09-19, on the reasoning that a clipped
// name reads as a bug while NLD is the shorter true answer. Reversed by the
// operator, who was looking at a column of mixed names and codes: "apples and
// pears". See country_shorten.c, and CLAUDE.md for the width table - at 10
// chars 28 of 340 names need shortening, at 18 none do.
#define COL_SLOT_X      6
#define COL_SLOT_W      22
#define COL_CALL_X      46
#define COL_TEXT_X      184
#define COL_COUNTRY_X   479
#define COL_SNR_X       611
/* ⭐ TONE BEFORE DT (operator, 2026-09-19), so all three list screens read in
 * the same order: ... SNR TONE DT KM ... A straight swap of the two x
 * positions, because both columns are 64 px wide. */
#define COL_HZ_X        673
/* One character (montserrat_24 advances ~12.1 px) closer to KM - operator,
 * 2026-09-19. KM's own box moves with it by half that, so DT's box still ENDS
 * exactly where KM's begins and the two can never overlap even on the widest
 * value KM can print ("~12.345"). */
#define COL_DT_X        755
/* ⛔ KM's VALUES OVERLAPPED AGE's BOX BY 10 px (Gyula HA3HZ, re-reported
 * 2026-09-22 - "those two columns are almost growing together").
 *
 * Measured from the constants, not eyeballed. The KM values are drawn at
 * COL_KM_X + COL_KM_VAL_DX (the offset below), so before this change:
 *
 *     KM  values  829 .. 913   (829 + COL_KM_W 84)
 *     AGE values  903 .. 944   (903 + COL_AGE_W 41)
 *                 ^^^^^^^^^^   10 px of shared box
 *
 * Both columns are right-aligned, so the boxes overlapping is not itself
 * visible - what IS visible is that a 5-digit KM right-aligns at 913 while a
 * 3-digit AGE starts near 907, and the two numbers touch. The +10 offset
 * added on 2026-09-19 pushed KM right without AGE moving out of the way.
 *
 * Fixed by moving BOTH columns left/right into the 16 px of unused right
 * margin rather than by narrowing KM, which still has to print "~20000":
 *
 *     KM  values  819 .. 903   (COL_KM_W unchanged at 84)
 *     AGE values  913 .. 954   (COL_AGE_W unchanged at 41, margin 16 -> 6)
 *                 10 px clear gutter
 *
 * DT's box still ends exactly where KM's VALUE box begins (819), which is
 * what the 2026-09-19 note above asked for. */
#define COL_KM_X        809
#define COL_KM_VAL_DX   10    // KM/HZ values sit this far right of their header box
#define COL_AGE_X       913
#define COL_RIGHT_EDGE  960
#define ROW_H           36

#define COL_CALL_W      (COL_TEXT_X    - COL_CALL_X    - 8)
#define COL_MSG_W       272
// 126 px is ~10 characters of montserrat_24, which spells out 195 of the 227
// entities in dxcc.c whole; the rest fall back to their 3-letter code.
#define COL_COUNTRY_W   126
#define COL_SNR_W       56
#define COL_DT_W        64
#define COL_HZ_W        64
// KM carries a leading "~" when the distance came from a country centroid
// instead of a decoded grid, so it is a character wider than the digits need.
#define COL_KM_W        84
// What COL_COUNTRY_W is worth in characters of montserrat_24 (~12.1 px each).
#define COL_COUNTRY_CHARS 10
// Right margin cut 16 -> 6 to pay for the 10 px gutter in front of AGE (see
// the block above COL_KM_X). AGE never prints more than 3 digits - rows age
// out of the table at the max-age setting - so 41 px still has slack.
#define COL_AGE_W       (COL_RIGHT_EDGE - COL_AGE_X  - 6)

// Pool size: pre-allocated row container/label objects.
// Combined with shared lv_style_t (below), per-row local styles drop
// from ~42 to 1 (SNR colour).
//
// Row count: 40 (raised from 20 in v0.16.0 — the dual-buffer ping-pong
// decode now produces a result every slot, and busy bands can yield
// ~50 decodes/slot, so 20 visible rows lost too many signals).
// The LVGL static pool (CONFIG_LV_MEM_SIZE_KILOBYTES) was raised from
// 128 KB to 256 KB in sdkconfig to accommodate the larger cumulative
// LVGL allocation of pre-built modals + drawer + 40-row FT8 pool
// (~110 KB for 20 rows, so roughly ~220 KB for 40). Below 128 KB the
// allocator hit hard cliffs at ~60 KB of cumulative LVGL objects,
// manifesting as NULL store faults, lv_obj_create hangs, or
// lv_obj_allocate_spec_attr lockup — verify via the boot-time
// "row pool built (... heap_i -> ..., delta ...)" log and the
// "Free PSRAM/free internal" log after this change.
// The cost is additional internal SRAM consumed at link time
// (the pool is a static .bss array in internal RAM).
#define MAX_ROWS        40

// Shared styles. These live in BSS, not on the heap, so the dozens
// of label objects can share them via lv_obj_add_style() without
// triggering per-object local-style allocations. This was the root
// of the burger-press crash at higher row counts.
static lv_style_t s_style_row;          // row container
static lv_style_t s_style_col_slot;     // SL column (font/pos/size; colour set per-row)
static lv_style_t s_style_col_call;     // CALL column (amber, left)
static lv_style_t s_style_col_msg;      // MESSAGE column (white, left)
static lv_style_t s_style_col_country;  // COUNTRY (dim, left)
static lv_style_t s_style_col_snr;      // SNR base (font/pos/align), colour set per-row
static lv_style_t s_style_col_dt;       // DT (dim, right)
static lv_style_t s_style_col_hz;       // HZ (dim, right)
static lv_style_t s_style_col_km;       // KM (dim, right)
static lv_style_t s_style_col_age;      // AGE (dim, right)
static lv_style_t s_style_header;       // column header row
static lv_style_t s_style_header_label; // column header text
static bool s_styles_inited = false;

typedef struct {
    lv_obj_t *row;
    lv_obj_t *l_slot;
    lv_obj_t *l_call;
    lv_obj_t *l_msg;
    lv_obj_t *l_country;
    lv_obj_t *l_snr;
    lv_obj_t *l_dt;
    lv_obj_t *l_hz;
    lv_obj_t *l_km;
    lv_obj_t *l_age;
    // Dirty-tracking cache: skip lv_label_set_text when unchanged.
    char prev_call[16];
    char prev_msg[40];
    char prev_country[24];
    char prev_snr[12];
    char prev_dt[12];
    char prev_hz[12];
    char prev_km[12];
    char prev_age[12];
    int16_t prev_snr_db;
    int8_t  prev_color;          /* -1=unset 0=other 1=CQ/green 2=self/red */
    int8_t  prev_slot_parity;    /* -1=unset 0=odd 1=even */
    int8_t  prev_aw;             /* -1=unset, else roster_tag_t of the COUNTRY colour */
    /* Band hopping: what this row IS. A separator and an other-band row are
     * shown, never acted on - row_activate_ex() checks this first. */
    int8_t  kind;                /* ROW_STATION / ROW_SEPARATOR / ROW_OTHER_BAND */
    char    band[6];             /* "20m" - the band an other-band row was heard on */
} row_widgets_t;
#define ROW_STATION     0
#define ROW_SEPARATOR   1
#define ROW_OTHER_BAND  2

static lv_obj_t *s_container   = NULL;
static bool      s_roster_band_mode = false;   /* qs.ft8_filters.roster_band_mode, per repaint */
static uint8_t   s_roster_sub_groups = 0;      /* qs.ft8_filters.roster_sub_groups, per repaint */
static lv_obj_t *s_left_pane   = NULL;
static lv_obj_t *s_right_pane  = NULL;

static lv_obj_t *s_lbl_mode     = NULL;
static lv_obj_t *s_btn_freq     = NULL;  // "Preset: XX.XXX MHz" button (visual only)
static lv_obj_t *s_btn_freq_hit = NULL;  // screen-level click target, see ft8_screen_view_init
static lv_obj_t *s_lbl_hop_line = NULL;  // 2nd line in s_btn_freq while band hopping
static void preset_button_paint(uint32_t hz);   /* the one writer of s_btn_freq */
static lv_obj_t *s_lbl_count    = NULL;
static lv_obj_t *s_lbl_counts   = NULL;  // "Last cycle: n  In list: n" - always shown in FT8/FT4
static int       s_list_count   = 0;     // rows the filters keep, set by rebuild_list()
static lv_obj_t *s_bar_slot     = NULL;  // tiny countdown bar beside s_lbl_count

// Mini live occupancy strip under the slot countdown: the same 50 Hz grid, the
// same occupancy bitmask and the same colours as the TX tone picker's big strip
// (palette in ft8_tone_modal.h), shrunk to the left pane's width. It answers
// "where is the band busy, and where am I in it" at a glance, without opening
// anything - which is what makes the tone picker's verdict predictable instead
// of a surprise. Display only: not clickable (the TX tone button right below it
// is the way in), so a stray finger near the countdown can't open a modal.
#define MINI_SLOTS_MAX  64
#define MINI_STRIP_W    288      // full left-pane content width
// 40, was 26. Operator, 2026-08-08: the two rows "cannot be observed other than
// with young eyes - the majority of my users are 60+". Rows go 10 -> 17 px and
// the E/O letters follow (14 -> 20). Everything below in the left pane shifts
// down by the same 14 px; that real estate is the price, and it was agreed.
#define MINI_STRIP_H     40
// TWO rows - EVEN on top, ODD below - ALWAYS both (Roy KI0ER, 2026-08-07). The
// single strip could only show the operator's own window once something was
// armed; before that it showed the union ("BOTH"), which on a busy band is
// nearly all red and useless for planning. Only the operator knows which window
// they are about to pounce into, so both pictures must be on screen BEFORE the
// choice. The old EVEN/ODD/BOTH tag is gone - the rows are the label.
static lv_obj_t *s_mini_strip   = NULL;
static lv_obj_t *s_mini_cells_e[MINI_SLOTS_MAX];
static lv_obj_t *s_mini_cells_o[MINI_SLOTS_MAX];
static uint8_t   s_mini_prev_e[MINI_SLOTS_MAX];
static uint8_t   s_mini_prev_o[MINI_SLOTS_MAX];
static int       s_mini_n_slots = 0;
// "No RX while TX'ing" overlay: one label per row, shown only while that row is
// grey FOR THE REASON OF OUR OWN TRANSMIT, not at FT8 start or on a dead band
// (see the gate in mini_paint) - Don WB0LQW asked what the grey strip meant.
static lv_obj_t *s_mini_note_e  = NULL;
static lv_obj_t *s_mini_note_o  = NULL;
static bool      s_mini_note_shown_e = false;
static bool      s_mini_note_shown_o = false;
static void mini_paint(void);
static lv_obj_t *s_btn_cq       = NULL;  // "Call CQ" - short tap TX, long-press edits presets
static lv_obj_t *s_cq_lbl       = NULL;  // label inside s_btn_cq (shows the active CQ message)
static lv_obj_t *s_btn_tx_tone  = NULL;  // "TX <n> Hz" button, right of TXCQ; opens the tone picker
static lv_obj_t *s_lbl_tx_tone  = NULL;
static lv_obj_t *s_lbl_tx       = NULL;  // TX state indicator: armed/active, tap to cancel/abort
static lv_obj_t *s_lbl_tx_pswr  = NULL;  // cyan live PWR/SWR line, shown only while ACTIVE (LVGL v9 has no in-label recolor)
static lv_obj_t *s_btn_override_resend = NULL;  // manual QSO override: re-send current msg
static lv_obj_t *s_lbl_recall          = NULL;  // pending automatic re-calls (#27.1), tap = cancel all
static lv_obj_t *s_lbl_resend          = NULL;  // label inside s_btn_override_resend (updated per-state)
static lv_obj_t *s_btn_override_rr73   = NULL;  // manual QSO override: force RR73
static lv_obj_t *s_btn_override_73     = NULL;  // manual QSO override: force 73
static lv_obj_t *s_btn_override_pause  = NULL;  // manual QSO override: pause next TX
static lv_obj_t *s_lbl_pause           = NULL;  // its label - text changes Pause/Paused
// CQ TX parity preference: -1=any slot, 0=EVEN only, 1=ODD only.
// ONE button cycling ANY -> EVEN -> ODD -> ANY, colour-coded to match the slot
// countdown (grey = any, steel blue = EVEN, warm orange = ODD). It was two
// buttons (EVEN and ODD, each toggling itself off again), which spent a whole
// grid cell on a three-way choice and left "any" as an implied state you
// reached by un-picking - the cycle states it outright and freed the cell for
// the TX tone button.
static lv_obj_t *s_btn_parity   = NULL;
static lv_obj_t *s_lbl_parity   = NULL;
static lv_obj_t *s_btn_filter   = NULL;  // "Options" button (was "Filter") - opens ft8_filter_modal
static lv_obj_t *s_btn_adif     = NULL;  // "ADIF-log" button - swaps to "Pileup" when ft8_pileup_count() > 0
/* TXCQ period lives in settings (ft8_cq_parity: -1 any, 0 even, 1 odd), saved
 * across reboot since 2026-11-26. No copy here: the button, the web page and
 * the hop picker all read and write the setting. */

/* T14: the type box, the third JS8 pane. Declared up here and not beside the
 * other JS8 widgets because its callbacks live with the rest of the button
 * handlers, well above that block - see type_ta_cb(). */
static lv_obj_t *s_type_bar     = NULL;
static lv_obj_t *s_type_ta      = NULL;

static lv_obj_t *s_list         = NULL;
// PSRAM (allocated in the init path below): 8 KB of internal .bss as an array,
// and it holds nothing but LVGL widget pointers touched from the LVGL thread.
static row_widgets_t *s_rows;

// One shared snapshot of the whole heard-station table, in PSRAM.
//
// There used to be TWO `static ft8_call_t snap[FT8_CALL_TABLE_SIZE]` locals in
// this file, 11.25 KB each, 22.5 KB of internal .bss between them. They are
// static rather than automatic on purpose - an 11 KB frame on taskLVGL's ~8 KB
// stack is exactly what crashed v0.20.0 - but internal RAM is the scarcest pool
// on this board, so PSRAM is where they belong.
//
// Sharing one buffer is safe because every caller runs on the LVGL thread and
// none of them reenters another: row_activate() is a touch callback and
// rebuild_list() is called from the refresh timer and from touch callbacks, all
// on the same task.
static ft8_call_t *table_snapshot(void)
{
    static ft8_call_t *buf;
    if (!buf) {
        buf = heap_caps_malloc((size_t)FT8_CALL_TABLE_SIZE * sizeof(ft8_call_t),
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) ESP_LOGE(TAG, "no PSRAM for the heard-table snapshot");
    }
    return buf;
}

static lv_timer_t *s_t_refresh  = NULL;
static lv_timer_t *s_t_clock    = NULL;
static lv_timer_t *s_t_slotbar  = NULL;  // fast tick for smooth countdown bar
static char         s_my_call[16] = {0};  /* operator callsign uppercased; refreshed by 1 Hz clock timer */
/* The station we are working, held at the top of the list while the exchange runs
   (Don WB0LQW). Refreshed ONCE per rebuild_list(), immediately before the sort -
   never from inside the comparator, which qsort calls O(n log n) times and which
   must not take the QSO lock. Empty when no contact is in progress, and the
   comparator then behaves exactly as it did before this existed. */
static char         s_pin_call[16] = {0};
// Station currently mid-exchange in a CQ-run session (empty when none) -
// refreshed once per rebuild_list() and consumed by update_row() so the
// operator can tell, at a glance, who's actively being worked vs. who else
// answered the CQ and is still waiting their turn in the list below.
static char         s_qso_active_target[16] = {0};
static bool         s_greylist_en = false;   // cached once per rebuild (drives row colour)
static bool         s_distance_in_miles = false;  /* FT8 distance display unit; updated on settings change */
static lv_obj_t    *s_lbl_hdr_km = NULL;  /* "KM"/"MI" column header, re-labelled when the unit setting changes */

static volatile bool s_refresh_pending = false;
static volatile bool s_active = false;  // true while the FT8 screen is showing (vs. Panadapter)

// Touch-and-drag row selection.
//
// Movement, not hold time, decides scroll vs. select - a deliberate tap
// fires immediately on release, but a touch that strays into "this is a
// scroll" territory (ROW_SCROLL_CANCEL_PX) is barred from ever selecting:
//   - Finger moves > ROW_SCROLL_CANCEL_PX before the hold gate fires →
//       this touch is a scroll/swipe, permanently barred from selecting
//       for its whole lifetime (even if held past the gate afterwards) →
//       list scrolls, no modal on release
//   - Finger held ≥ ROW_PREVIEW_MS  → dim preview highlight shows which
//       row is targeted (no scroll lock yet — list still scrollable)
//   - Finger held ≥ ROW_HOLD_SELECT_MS → selection mode active: full
//       highlight, scroll locked, dragging shifts the highlight to other
//       rows; whatever's highlighted on release fires
//   - Finger released WITHOUT having scrolled and WITHOUT having crossed
//       ROW_HOLD_SELECT_MS (i.e. a quick tap, however brief) → fires
//       immediately on the row under the release point. This is what lets
//       a one-touch tap work at all - a 250ms-minimum hold before *every*
//       tap fired (even ones that never moved) used to leave a row dimly
//       highlighted with nothing happening on release.
//   - LV_EVENT_PRESS_LOST (LVGL scroll kick-in) → cancel, no action
//
// ROW_SCROLL_CANCEL_PX is generous (20 px) so slight hand-jitter in field
// conditions doesn't get misread as a scroll.
#define ROW_HOLD_SELECT_MS   250   // hold this long to enter selection mode
#define ROW_PREVIEW_MS        80   // show dim highlight this many ms into the hold
#define ROW_SCROLL_CANCEL_PX  20   // finger movement beyond this cancels selection
// Hold this long, then release on a CQ row, to pounce WITHOUT the confirmation
// modal (Roy KI0ER, #137). Comfortably clear of ROW_HOLD_SELECT_MS so the
// ordinary hold-and-drag selection is unaffected: that gate is 250 ms and this
// one is nearly three times it, so a touch that is merely being dragged across
// rows does not reach it by accident.
#define ROW_POUNCE_HOLD_MS   700

static int      s_row_hover         = -1;
static int      s_row_preview       = -1;  // dim pre-activation highlight
static uint32_t s_press_start_ms    = 0;
static bool     s_in_selection_mode = false;  // true while scroll is locked for drag-select
static lv_point_t s_press_start_pt  = {0, 0};
static bool     s_scroll_detected   = false;  // true if finger moved enough to be a scroll, ever

static double s_user_lat = 0.0;
static double s_user_lon = 0.0;
static bool   s_user_loc_valid = false;

// ---------------- shared style init ----------------

static void styles_init(void)
{
    if (s_styles_inited) return;
    s_styles_inited = true;

    // Row container: black bg, thin bottom border, no radius/padding.
    lv_style_init(&s_style_row);
    lv_style_set_bg_color    (&s_style_row, lv_color_hex(0x000000));
    lv_style_set_bg_opa      (&s_style_row, LV_OPA_COVER);
    lv_style_set_radius      (&s_style_row, 0);
    lv_style_set_pad_all     (&s_style_row, 0);
    lv_style_set_border_color(&s_style_row, lv_color_hex(0x303030));
    lv_style_set_border_width(&s_style_row, 1);
    lv_style_set_border_side (&s_style_row, LV_BORDER_SIDE_BOTTOM);

    // Per-column styles. Each owns: font, text colour, text align,
    // width, x offset, y offset. Sharing these saves ~7 local style
    // entries per label.
    #define INIT_COL(s, x, w, align, font, color) \
        lv_style_init(&(s)); \
        lv_style_set_text_font (&(s), (font)); \
        lv_style_set_text_color(&(s), lv_color_hex(color)); \
        lv_style_set_text_align(&(s), (align)); \
        lv_style_set_width     (&(s), (w)); \
        lv_style_set_x         (&(s), (x)); \
        lv_style_set_y         (&(s), 6);

    // Slot parity (E/O): no colour (set per-row), font/pos/align shared.
    lv_style_init(&s_style_col_slot);
    lv_style_set_text_font (&s_style_col_slot, &lv_font_montserrat_24);
    lv_style_set_text_align(&s_style_col_slot, LV_TEXT_ALIGN_LEFT);
    lv_style_set_width     (&s_style_col_slot, COL_SLOT_W);
    lv_style_set_x         (&s_style_col_slot, COL_SLOT_X);
    lv_style_set_y         (&s_style_col_slot, 6);

    INIT_COL(s_style_col_call,    COL_CALL_X,    COL_CALL_W,    LV_TEXT_ALIGN_LEFT,  &lv_font_montserrat_24, UI_COLOR_ACCENT_GOLD);
    INIT_COL(s_style_col_msg,     COL_TEXT_X,    COL_MSG_W,     LV_TEXT_ALIGN_LEFT,  &lv_font_montserrat_24, 0xFFFFFF);
    INIT_COL(s_style_col_country, COL_COUNTRY_X, COL_COUNTRY_W, LV_TEXT_ALIGN_LEFT,  &lv_font_montserrat_24, UI_COLOR_TEXT_SECONDARY);
    // SNR base: no colour (per-row), font/pos/align/width are shared.
    lv_style_init(&s_style_col_snr);
    lv_style_set_text_font (&s_style_col_snr, &lv_font_montserrat_24);
    lv_style_set_text_align(&s_style_col_snr, LV_TEXT_ALIGN_RIGHT);
    lv_style_set_width     (&s_style_col_snr, COL_SNR_W);
    lv_style_set_x         (&s_style_col_snr, COL_SNR_X);
    lv_style_set_y         (&s_style_col_snr, 6);

    INIT_COL(s_style_col_dt,      COL_DT_X,      COL_DT_W,      LV_TEXT_ALIGN_RIGHT, &lv_font_montserrat_24, UI_COLOR_TEXT_SECONDARY);
    // HZ/KM values sit +10 px right of their (unchanged) header labels so
    // the numbers center under the right-aligned headings (operator request).
    INIT_COL(s_style_col_hz,      COL_HZ_X + COL_KM_VAL_DX, COL_HZ_W, LV_TEXT_ALIGN_RIGHT, &lv_font_montserrat_24, UI_COLOR_TEXT_SECONDARY);
    INIT_COL(s_style_col_km,      COL_KM_X + COL_KM_VAL_DX, COL_KM_W, LV_TEXT_ALIGN_RIGHT, &lv_font_montserrat_24, UI_COLOR_TEXT_SECONDARY);
    INIT_COL(s_style_col_age,     COL_AGE_X,     COL_AGE_W,     LV_TEXT_ALIGN_RIGHT, &lv_font_montserrat_24, UI_COLOR_TEXT_SECONDARY);
    #undef INIT_COL

    // Column header bar.
    lv_style_init(&s_style_header);
    lv_style_set_bg_color(&s_style_header, lv_color_hex(0x202028));
    lv_style_set_bg_opa  (&s_style_header, LV_OPA_COVER);
    lv_style_set_border_width(&s_style_header, 0);
    lv_style_set_radius  (&s_style_header, 0);
    lv_style_set_pad_all (&s_style_header, 0);

    // Header label: smaller font, dim grey, top padding.
    lv_style_init(&s_style_header_label);
    lv_style_set_text_font (&s_style_header_label, &lv_font_montserrat_18);
    lv_style_set_text_color(&s_style_header_label, lv_color_hex(UI_COLOR_TEXT_MUTED));
    lv_style_set_y         (&s_style_header_label, 5);
}

// ---------------- helpers ----------------

/* The decode-list ORDER now lives in ft8_screen.c (ft8_screen_sort_rows), so the
   Tab5 and the browser cannot disagree about it. It was here; the tiers and the
   reasoning moved with it. */

// Set label text only if it differs from cache (avoid redundant invalidate).
static void set_text_if_changed(lv_obj_t *lbl, char *cache, size_t cap, const char *txt)
{
    if (!lbl || !cache || !txt) return;
    if (strncmp(cache, txt, cap) == 0) return;
    strncpy(cache, txt, cap - 1);
    cache[cap - 1] = '\0';
    lv_label_set_text(lbl, txt);
}

static lv_color_t snr_color(int snr)
{
    if (snr >=  0)  return lv_color_hex(0x80FF80);
    if (snr >= -5)  return lv_color_hex(0xFFFFFF);
    if (snr >= -15) return lv_color_hex(0xFFA040);
    return lv_color_hex(UI_COLOR_TEXT_MUTED);
}

// Create one label, attach a shared style. No local styles needed.
// Width/position/colour/font/align are all carried by the style.
static lv_obj_t *make_label_styled(lv_obj_t *row, const lv_style_t *style)
{
    lv_obj_t *lbl = lv_label_create(row);
    if (!lbl) return NULL;
    lv_obj_add_style(lbl, (lv_style_t *)style, 0);
    lv_label_set_text(lbl, "");
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_CLIP);
    return lbl;
}

// Dim "about to select" highlight — shown between ROW_PREVIEW_MS and
// ROW_HOLD_SELECT_MS so the user sees which row is targeted before the
// hold gate fires.  List is still scrollable while preview is active.
static void row_clear_preview(void)
{
    if (!s_rows) return;
    if (s_row_preview >= 0 && s_row_preview < MAX_ROWS && s_rows[s_row_preview].row)
        lv_obj_set_style_bg_opa(s_rows[s_row_preview].row, LV_OPA_0, 0);
    s_row_preview = -1;
}

static void row_set_preview(int idx)
{
    if (idx == s_row_preview) return;
    row_clear_preview();
    if (idx >= 0 && idx < MAX_ROWS
        && s_rows[idx].row
        && !lv_obj_has_flag(s_rows[idx].row, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_style_bg_color(s_rows[idx].row, lv_color_hex(UI_COLOR_PRIMARY), 0);
        lv_obj_set_style_bg_opa(s_rows[idx].row, LV_OPA_30, 0);
        s_row_preview = idx;
    }
}

// Set / clear the full selection highlight on a row.  Always clears the
// previous row and any preview highlight first.
static void row_set_hover(int new_idx)
{
    if (!s_rows) return;
    if (new_idx == s_row_hover) return;
    row_clear_preview();
    // Clear previous highlight
    if (s_row_hover >= 0 && s_row_hover < MAX_ROWS && s_rows[s_row_hover].row)
        lv_obj_set_style_bg_opa(s_rows[s_row_hover].row, LV_OPA_0, 0);

    s_row_hover = new_idx;

    // Apply highlight to new row (only if it is actually visible)
    if (new_idx >= 0 && new_idx < MAX_ROWS
        && s_rows[new_idx].row
        && !lv_obj_has_flag(s_rows[new_idx].row, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_style_bg_color(s_rows[new_idx].row, lv_color_hex(UI_COLOR_PRIMARY), 0);
        lv_obj_set_style_bg_opa(s_rows[new_idx].row, LV_OPA_70, 0);
    } else {
        s_row_hover = -1;
    }
}

// Map an absolute screen Y coordinate to a row index in s_list, accounting
// for s_list's screen position and its current vertical scroll offset.
// Returns -1 when the coordinate is outside the list content area.
static int screen_y_to_row(lv_coord_t abs_y)
{
    if (!s_list) return -1;
    lv_area_t a;
    lv_obj_get_coords(s_list, &a);
    int32_t scroll_y = lv_obj_get_scroll_y(s_list);
    int32_t content_y = (int32_t)abs_y - (int32_t)a.y1 + scroll_y;
    if (content_y < 0) return -1;
    int row = (int)(content_y / ROW_H);
    if (row < 0 || row >= MAX_ROWS) return -1;
    return row;
}

// v0.12.0: confirm a row selection - resolve the callsign against a fresh
// table snapshot and open the TX confirmation modal.
// Rows are repopulated every 500 ms by rebuild_list() and are NOT
// permanently bound to a callsign, so we re-resolve here from the live table.
// Index of the row last passed to row_activate() - lets the TX confirm
// modal's up/down nudge buttons (ft8_screen_view_nudge_confirm()) know what
// to move relative to. -1 until the first activation.
static int s_confirmed_row_idx = -1;

// Grey-list clear dialog: tapping a grey-listed row offers to clear the
// station instead of opening the TX modal (the auto pickers skip it anyway;
// clearing it is the one action that makes sense on such a row).
static lv_obj_t *s_grey_modal = NULL;
static char      s_grey_call[12];

static void grey_modal_close(void)
{
    if (s_grey_modal) { lv_obj_delete(s_grey_modal); s_grey_modal = NULL; }
}

static void grey_clear_btn_cb(lv_event_t *e)
{
    (void)e;
    if (s_grey_call[0]) ft8_greylist_clear(s_grey_call);
    grey_modal_close();
    s_refresh_pending = true;   // recolour the row on the next refresh
}

static void grey_cancel_btn_cb(lv_event_t *e)
{
    (void)e;
    grey_modal_close();
}

static void grey_modal_show(const char *call)
{
    grey_modal_close();
    snprintf(s_grey_call, sizeof(s_grey_call), "%s", call);

    s_grey_modal = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_grey_modal, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_grey_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_grey_modal, LV_OPA_60, 0);
    lv_obj_set_style_border_width(s_grey_modal, 0, 0);
    lv_obj_clear_flag(s_grey_modal, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *panel = lv_obj_create(s_grey_modal);
    lv_obj_set_size(panel, 640, 240);
    lv_obj_align(panel, LV_ALIGN_CENTER, 0, -60);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 10, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl = lv_label_create(panel);
    lv_label_set_text_fmt(lbl, "%s is grey-listed\n(no response to repeated calls)", call);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_28, 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 8);

    struct { const char *t; uint32_t col; lv_event_cb_t cb; } btns[2] = {
        { "Clear from grey-list", 0x2e8b3a, grey_clear_btn_cb  },
        { "Cancel",               0x962020, grey_cancel_btn_cb },
    };
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_btn_create(panel);
        lv_obj_set_size(b, 300, 64);
        lv_obj_align(b, i == 0 ? LV_ALIGN_BOTTOM_LEFT : LV_ALIGN_BOTTOM_RIGHT, 0, -4);
        lv_obj_set_style_bg_color(b, lv_color_hex(btns[i].col), 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_add_event_cb(b, btns[i].cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, btns[i].t);
        lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_center(l);
    }
}

// Is this row a plain CQ? The long-press-to-pounce shortcut is limited to those:
// answering a CQ is the case where the next message is never in doubt, and it is
// the case where the next 15 s cycle is worth catching.
static bool row_is_cq(int idx)
{
    if (!s_rows || idx < 0 || idx >= MAX_ROWS) return false;
    row_widgets_t *r = &s_rows[idx];
    if (!r->row || !r->l_msg || lv_obj_has_flag(r->row, LV_OBJ_FLAG_HIDDEN)) return false;
    if (r->kind != ROW_STATION) return false;   /* separator / other band: no pounce */
    const char *msg = lv_label_get_text(r->l_msg);
    return msg && strncmp(msg, "CQ ", 3) == 0;
}

static void row_activate_ex(int idx, bool direct);
/* Defined with the JS8 panes, far below; the 1 Hz clock timer drives it. */
static void conv_repaint(void);
static void js8_tabs_apply(void);
static bool js8_mode_now(void);
/* The JS8 TX bar - the target chip and the SNR/GRID macro buttons. Defined
 * with the JS8 panes; a row tap up here has to refresh it. */
static void js8_tx_bar_sync(void);
/* The two macro sends. Workers rather than callbacks, because the browser
 * presses them too and needs the refusal text - see their definitions. */
static bool js8_send_snr(char *out, size_t out_len);
static bool js8_send_grid(char *out, size_t out_len);
/* The macro SHEET's sends - every directive that is not the report or the
 * grid. One worker for both surfaces, same as the two above. */
static bool js8_send_directive(const char *cmd_text, char *out, size_t out_len);

static void row_activate(int idx) { row_activate_ex(idx, false); }

// Long-press release: same target resolution and same message construction as a
// normal activation, but hands the request straight to the QSO machine instead
// of the confirmation modal.
static void row_pounce_direct(int idx) { row_activate_ex(idx, true); }

// A finger (or mouse) tap on a row. With "Tap to Auto-work" on, it is the
// long press without the wait (operator, 2026-11-24: "it can be a race to
// actually get to work a station asap after discovering it"). Only the two
// touch paths call this; the Confirm window's up/down nudge and the JS8
// conversation tap keep row_activate(), because they are not a first pick.
static void row_tap(int idx)
{
    row_activate_ex(idx, settings_get_ft8_tap_auto_work());
}

static void row_activate_ex(int idx, bool direct)
{
    if (!s_rows) return;
    if (idx < 0 || idx >= MAX_ROWS) return;
    row_widgets_t *r = &s_rows[idx];
    if (!r->row || !r->l_call || lv_obj_has_flag(r->row, LV_OBJ_FLAG_HIDDEN)) return;

    /* Band hopping: a separator is not a station, and a row heard on the band
     * before a hop cannot be answered from this band. Said, not silent. */
    if (r->kind == ROW_SEPARATOR) return;
    if (r->kind == ROW_OTHER_BAND) {
        char t[64];
        snprintf(t, sizeof t, "Heard on %s - not on this band", r->band[0] ? r->band : "another band");
        ui_toast(t);
        return;
    }

    const char *call = lv_label_get_text(r->l_call);
    if (!call || !call[0]) return;

    /* ⛔ IN JS8 A TAP SELECTS AND TRANSMITS NOTHING - not the modal, and
     * not the long-press auto-pounce either. See js8_target.h for the two
     * operator reports behind this; the short version is Ryan KK6DZB's, who
     * held a real QSO: "anytime I would click on a call it would auto start
     * sending the SNR which is not handy in this mode. Works in FT8 :) but not
     * so much in JS8 Call."
     *
     * `direct` (the long press) is deliberately NOT an exception. It starts the
     * full auto-sequencer, which is the one thing JS8 operators do not want
     * happening without a press per message. The SNR and GRID buttons are the
     * explicit sends, and the free-text box is addressed to this selection. */
    if (js8_mode_now()) {
        /* ⭐ RE-TAP ON THE STATION ALREADY SELECTED OPENS THE MACRO SHEET.
         *
         * There is no room on this page for twelve more permanent buttons -
         * it already carries three panes, and v1.23.0 removed the Free text
         * button to make space. A sheet costs ZERO screen estate and keeps
         * the font where it is.
         *
         * ⛔ IT MUST BE THE SECOND TAP ON THE SAME ROW, never the first. A
         * sheet that opened on any tap would put twelve transmit buttons over
         * a station the operator had only just pointed at; requiring them to
         * tap the row they ALREADY chose means the target cannot be a
         * surprise. The first tap keeps its old behaviour exactly: select,
         * filter the pane, transmit nothing. */
        {
            char cur[FT8_CALL_MAX_LEN];
            js8_target_get(cur, sizeof(cur));
            if (cur[0] && strcmp(cur, call) == 0) {
                ESP_LOGI(TAG, "JS8 row re-tapped (%s) -> macro sheet", call);
                js8_macro_modal_show();
                return;
            }
        }
        js8_target_set(call);
        s_confirmed_row_idx = idx;
        char tb[48];
        snprintf(tb, sizeof(tb), "Working %s - SNR / GRID to send", call);
        ui_toast(tb);
        conv_repaint();          /* the pane filters to this station */
        js8_tx_bar_sync();       /* the macro buttons and the target chip */
        return;
    }

    // A grey-listed station's row offers "Clear from grey-list" instead of
    // the TX modal (the auto pickers skip it; a manual pounce needs the
    // clear first, which is one tap away here).
    {
        /* ⛔ THE NARROW ACCESSOR, NOT settings_load_all(). This runs on
         * taskLVGL from the row touch callback, and qmx_settings_t is 3888
         * bytes - a local that size here is the stack protection fault
         * N4OPI and W5NR hit tapping a CQ caller in v1.24.0, 2026-11-03. */
        bool greylist_en = settings_get_greylist_en();
        /* ft8_greylist_skipped_by_hand() is deliberately ungated: without it
         * a station skipped while "Allow grey-listing" is off would have no
         * way back - the clear lives behind this modal. */
        if (ft8_greylist_skipped_by_hand(call) ||
            (greylist_en && ft8_greylist_contains(call))) {
            grey_modal_show(call);
            return;
        }
    }

    s_confirmed_row_idx = idx;

    ft8_call_t *snap = table_snapshot();
    if (!snap) return;
    int n = 0;
    ft8_screen_get_all(snap, FT8_CALL_TABLE_SIZE, &n);
    const ft8_call_t *match = NULL;
    for (int i = 0; i < n; i++) {
        if (strcmp(snap[i].call, call) == 0) { match = &snap[i]; break; }
    }
    if (!match) {
        ESP_LOGW(TAG, "row activate: '%s' no longer in heard table - ignoring", call);
        return;
    }
    // Pick our reply's audio slot — not the CQ station's own tone (that's
    // theirs). ft8_tx_pick_tone_hz() honours TX hold: held tone, or the nearest
    // unoccupied 50 Hz slot to the current preference when it's off.
    int reply_freq_hz = ft8_tx_pick_tone_hz();

    // Tapping a FOX while Fox/Hound is enabled: call from the hound region
    // instead. The ordinary picker searches the whole 200-2800 Hz passband and
    // could hand us a tone inside the Fox's own region, which is the one place a
    // hound must never call from - the Fox is listening there for the hound it
    // already answered, not for new callers. See ft8_hound.h.
    /* The TAP rule, not the detector: with Fox/Hound enabled a tap below the
     * Fox limit runs the Fox/Hound exchange (ft8_qso_start() and the confirm
     * dialog decide by tone alone - enabling the mode is the operator's
     * declaration). The detector became stricter for issue #26.3 (it needs the
     * Fox's compound message); using it here would call from an ordinary tone
     * inside the Fox region while ft8_qso_start() ran the hound flow. */
    if (ft8_hound_enabled(ft8_hound_mode()) &&
        match->last_freq > 0 && match->last_freq < FT8_HOUND_FOX_MAX_HZ) {
        reply_freq_hz = ft8_hound_pick_tx_tone();
        ESP_LOGI(TAG, "row activate: %s is a Fox - calling from the hound region (%d Hz)",
                 match->call, reply_freq_hz);
    }

    ESP_LOGI(TAG, "row activate: reply to %s (their_freq=%d Hz -> our_freq=%d Hz, last_utc=%lld)",
             match->call, (int)match->last_freq, reply_freq_hz, (long long)match->last_utc);

    // Intelligent Transmit: build the correct NEXT message for this row (grid /
    // report / R-report / RR73 / 73) from what the station last sent us, so the
    // Transmit button steps the QSO forward instead of always resending our
    // grid. Auto Pounce (the full auto-sequencer) is offered for every rung
    // but the closing 73; the modal derives that from the request's kind (see
    // ft8_tx_modal_show), the same rule web_reply_drain() below already uses.
    ft8_tx_request_t req;
    char err[64];
    if (ft8_qso_build_manual_reply(match, reply_freq_hz, &req, NULL, err, sizeof(err))) {
        if (direct && req.kind == FT8_TX_KIND_73) {
            // A closing 73 has no exchange left to automate - the Confirm
            // window's own rule (ft8_tx_modal_show hides Auto Pounce for it).
            // The long press never gets here (it is gated to CQ rows); a
            // "Tap to Auto-work" tap can.
            ft8_tx_modal_show(&req);
        } else if (direct && ft8_qso_is_busy(NULL, 0) &&
                   ft8_qso_get_state() == FT8_QSO_WAIT_DONE) {
            // Only a closing message is in the way: queue the CALL, the same
            // hand-over the Confirm window's Auto Pounce does (pounce_btn_cb),
            // so the shortcut and the button cannot drift apart.
            ft8_screen_view_request_reply(match->call);
            ui_toast("Queued - will call after this exchange");
            ESP_LOGI(TAG, "direct pounce queued behind the closing message: %s", match->call);
        } else if (direct) {
            // Straight into the auto-sequencer, exactly what the modal's own
            // "Auto Pounce" button does - so the shortcut and the button cannot
            // drift apart.
            char serr[64];
            if (ft8_qso_start(&req, serr, sizeof(serr))) {
                ft8_qso_note_manual_target(req.target_call);
                char tb[48];
                snprintf(tb, sizeof(tb), "Pouncing %s", match->call);
                ui_toast(tb);
                ESP_LOGI(TAG, "long-press pounce: %s (no modal)", match->call);
            } else {
                ui_toast(serr);
                ESP_LOGW(TAG, "long-press pounce refused for %s: %s", match->call, serr);
            }
        } else {
            ft8_tx_modal_show(&req);
        }
    } else {
        ESP_LOGW(TAG, "build manual reply to %s failed: %s", match->call, err);
        identity_config_modal_show();
    }
}

void ft8_screen_view_nudge_confirm(int delta)
{
    if (!s_rows) return;
    if (s_confirmed_row_idx < 0) return;
    int idx = s_confirmed_row_idx + delta;
    if (idx < 0 || idx >= MAX_ROWS || !s_rows[idx].row
        || lv_obj_has_flag(s_rows[idx].row, LV_OBJ_FLAG_HIDDEN)) {
        ui_toast(delta > 0 ? "No row below" : "No row above");
        return;
    }
    row_activate(idx);
}

// Touch-and-drag row selection handler registered on every row for
// PRESSED / PRESSING / RELEASED / PRESS_LOST:
//
//   PRESSED     - finger touches down: record timestamp + start point, no
//                 highlight yet.
//
//   PRESSING    - fires continuously while held. If the finger ever moves more
//                 than ROW_SCROLL_CANCEL_PX from its start point (before
//                 selection mode locked scroll), this touch is a scroll/swipe
//                 and is permanently barred from selecting, full stop.
//                 Otherwise, once held ≥ ROW_HOLD_SELECT_MS, selection mode
//                 activates: the row under the fingertip highlights, list
//                 scroll locks, and dragging moves the highlight to other rows.
//
//   RELEASED    - finger lifts. A scroll/swipe does nothing (list just
//                 scrolled). A held-and-dragged touch (selection mode was
//                 active) fires whatever row is currently highlighted. A
//                 plain tap - never scrolled, never held long enough to lock
//                 scroll - fires immediately on the row under the release
//                 point, so a quick single tap reliably opens the confirm
//                 modal instead of silently doing nothing.
//
//   PRESS_LOST  - LVGL detected a scroll gesture and stole the touch. Always
//                 cancels selection silently, regardless of hold time.
static void row_touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        // Start the hold clock; don't highlight yet.
        s_press_start_ms    = lv_tick_get();
        s_in_selection_mode = false;
        s_scroll_detected   = false;
        row_set_hover(-1);
        lv_indev_t *indev = lv_indev_get_act();
        if (indev) lv_indev_get_point(indev, &s_press_start_pt);

    } else if (code == LV_EVENT_PRESSING) {
        lv_indev_t *indev = lv_indev_get_act();
        lv_point_t pt = s_press_start_pt;
        if (indev) lv_indev_get_point(indev, &pt);

        if (!s_in_selection_mode && !s_scroll_detected) {
            // If the finger has moved more than ROW_SCROLL_CANCEL_PX before
            // the hold gate fires, this is a scroll/swipe — cancel any preview
            // and permanently bar selection for this touch.
            int32_t dx = pt.x - s_press_start_pt.x;
            int32_t dy = pt.y - s_press_start_pt.y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (dx > ROW_SCROLL_CANCEL_PX || dy > ROW_SCROLL_CANCEL_PX) {
                s_scroll_detected = true;
                row_clear_preview();
            }
        }

        uint32_t held_ms = lv_tick_get() - s_press_start_ms;
        if (!s_scroll_detected) {
            int cur_row = screen_y_to_row(pt.y);
            if (held_ms >= ROW_HOLD_SELECT_MS) {
                // Full selection mode: lock scroll so dragging moves the highlight.
                if (!s_in_selection_mode) {
                    s_in_selection_mode = true;
                    if (s_list) lv_obj_clear_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
                }
                if (cur_row != s_row_hover)
                    row_set_hover(cur_row);
            } else if (held_ms >= ROW_PREVIEW_MS) {
                // Dim preview: user sees which row they're targeting before
                // the hold gate fires.  List is still scrollable at this point.
                row_set_preview(cur_row);
            }
        }

    } else if (code == LV_EVENT_RELEASED) {
        int confirm = s_row_hover;
        row_clear_preview();
        row_set_hover(-1);
        // Restore list scroll before anything else.
        if (s_in_selection_mode && s_list)
            lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
        bool was_selection_mode = s_in_selection_mode;
        s_in_selection_mode = false;

        if (s_scroll_detected) {
            // Moved enough to be a scroll/swipe - let the list scroll, no
            // selection (and no longer a dimly-highlighted row left behind:
            // row_clear_preview() above used to be skipped on this path,
            // which is what made a brief touch look "stuck lit" with
            // nothing happening on release).
        } else if (was_selection_mode) {
            // Held long enough to lock scroll, optionally dragged across
            // rows - whatever's currently highlighted fires.
            //
            // Held a good deal LONGER than that, and released on a plain CQ?
            // Skip the confirmation modal and pounce immediately. Roy KI0ER:
            // "by the time I click the station, then respond to the modal
            // window in order to click the Pounce button, too much time has
            // passed so I cannot respond into the very next 15 second cycle" -
            // and that next cycle is the whole point of answering a CQ.
            //
            // It fires on RELEASE, not when the threshold is reached, so the
            // existing drag-to-reselect still cancels it: slide onto another
            // row, or off the list, and nothing is sent. And it is gated to
            // rows that are CQs, because skipping a confirmation mid-exchange
            // would be skipping it on a message whose content matters more.
            uint32_t held = lv_tick_elaps(s_press_start_ms);
            if (confirm >= 0 && held >= ROW_POUNCE_HOLD_MS && row_is_cq(confirm))
                row_pounce_direct(confirm);
            else if (confirm >= 0) row_tap(confirm);
        } else {
            // A tap that never crossed the hold-to-drag gate, but also
            // never moved far enough to be a scroll - fire immediately on
            // release instead of silently doing nothing. Previously a
            // deliberate single tap needed a 250ms hold to do anything;
            // now any release on a row that wasn't a scroll opens the
            // confirm modal right away, while a held-and-dragged touch
            // still gets to reselect a different row before releasing.
            lv_indev_t *indev = lv_indev_get_act();
            lv_point_t pt = s_press_start_pt;
            if (indev) lv_indev_get_point(indev, &pt);
            int row = screen_y_to_row(pt.y);
            if (row >= 0) row_tap(row);
        }

    } else if (code == LV_EVENT_PRESS_LOST) {
        row_set_hover(-1);
        row_clear_preview();
        // Restore scroll if we somehow get PRESS_LOST while in selection mode.
        if (s_in_selection_mode && s_list)
            lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
        s_in_selection_mode = false;
        s_press_start_ms    = 0;
    }
}

static void build_row(int i)
{
    if (!s_rows) return;
    row_widgets_t *r = &s_rows[i];

    r->row = lv_obj_create(s_list);
    if (!r->row) {
        ESP_LOGE(TAG, "build_row(%d): lv_obj_create returned NULL", i);
        return;
    }
    lv_obj_set_size(r->row, RIGHT_W, ROW_H);
    lv_obj_set_pos(r->row, 0, i * ROW_H);
    lv_obj_add_style(r->row, &s_style_row, 0);
    lv_obj_clear_flag(r->row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r->row, LV_OBJ_FLAG_HIDDEN);

    // v0.12.0: touch-and-drag row selection. Finger-down highlights the row
    // immediately; dragging shifts the highlight to whichever row is under
    // the fingertip; lifting confirms the selection. A scroll swipe triggers
    // PRESS_LOST, which cancels without opening a modal.
    lv_obj_add_flag(r->row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(r->row, (void *)(intptr_t)i);
    lv_obj_add_event_cb(r->row, row_touch_cb, LV_EVENT_PRESSED,    NULL);
    lv_obj_add_event_cb(r->row, row_touch_cb, LV_EVENT_PRESSING,   NULL);
    lv_obj_add_event_cb(r->row, row_touch_cb, LV_EVENT_RELEASED,   NULL);
    lv_obj_add_event_cb(r->row, row_touch_cb, LV_EVENT_PRESS_LOST, NULL);

    r->l_slot    = make_label_styled(r->row, &s_style_col_slot);
    r->l_call    = make_label_styled(r->row, &s_style_col_call);
    r->l_msg     = make_label_styled(r->row, &s_style_col_msg);
    r->l_country = make_label_styled(r->row, &s_style_col_country);
    r->l_snr     = make_label_styled(r->row, &s_style_col_snr);
    r->l_dt      = make_label_styled(r->row, &s_style_col_dt);
    r->l_hz      = make_label_styled(r->row, &s_style_col_hz);
    r->l_km      = make_label_styled(r->row, &s_style_col_km);
    r->l_age     = make_label_styled(r->row, &s_style_col_age);

    // SNR colour starts white; per-row local override on update.
    if (r->l_snr) {
        lv_obj_set_style_text_color(r->l_snr, lv_color_hex(0xFFFFFF), 0);
    }

    r->prev_call[0]    = '\0';
    r->prev_msg[0]     = '\0';
    r->prev_country[0] = '\0';
    r->prev_snr[0]     = '\0';
    r->prev_km[0]      = '\0';
    r->prev_age[0]     = '\0';
    r->prev_snr_db       = -127;
    r->prev_color        = -1;
    r->prev_slot_parity  = -1;
    r->prev_aw           = -1;
}

/* "20m" for a dial, "" outside every band. adif's table says "20M". */
static void band_label(uint32_t hz, char *out, size_t n)
{
    if (!out || !n) return;
    const char *b = hz ? adif_log_band_for_freq(hz) : "";
    snprintf(out, n, "%s", b);
    size_t l = strlen(out);
    if (l && out[l - 1] == 'M') out[l - 1] = 'm';
}

/* A separator row: one line of text across the message column, every other
 * cell blank. prev_slot_parity = -2 marks the row so update_row() restores
 * its colours when it becomes a station again. */
static void separator_row(int i, const char *text)
{
    if (!s_rows) return;
    row_widgets_t *r = &s_rows[i];
    if (!r->row) return;
    r->kind = ROW_SEPARATOR;
    r->band[0] = '\0';
    if (r->prev_slot_parity != -2) {
        r->prev_slot_parity = -2;
        lv_label_set_text(r->l_slot, "");
        lv_obj_set_style_bg_opa(r->l_call, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(r->l_msg,  LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(r->l_country, LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(r->l_msg, lv_color_hex(0x9A9A9A), 0);
        r->prev_color = -1;
        r->prev_aw = -1;
    }
    set_text_if_changed(r->l_call,    r->prev_call,    sizeof(r->prev_call),    "");
    set_text_if_changed(r->l_msg,     r->prev_msg,     sizeof(r->prev_msg),     text);
    set_text_if_changed(r->l_country, r->prev_country, sizeof(r->prev_country), "");
    set_text_if_changed(r->l_snr,     r->prev_snr,     sizeof(r->prev_snr),     "");
    set_text_if_changed(r->l_dt,      r->prev_dt,      sizeof(r->prev_dt),      "");
    set_text_if_changed(r->l_hz,      r->prev_hz,      sizeof(r->prev_hz),      "");
    set_text_if_changed(r->l_km,      r->prev_km,      sizeof(r->prev_km),      "");
    set_text_if_changed(r->l_age,     r->prev_age,     sizeof(r->prev_age),     "");
    if (lv_obj_has_flag(r->row, LV_OBJ_FLAG_HIDDEN))
        lv_obj_clear_flag(r->row, LV_OBJ_FLAG_HIDDEN);
}

static void update_row(int i, const ft8_call_t *src)
{
    if (!s_rows) return;
    row_widgets_t *r = &s_rows[i];
    if (!r->row) return;

    /* Band hopping keeps the previous band's rows until they age out. They
     * are drawn dim and a tap on one starts nothing (row_activate_ex). */
    const bool other_band = !ft8_screen_row_on_current_band(src);
    r->kind = other_band ? ROW_OTHER_BAND : ROW_STATION;
    r->band[0] = '\0';
    if (other_band) band_label(src->dial_hz, r->band, sizeof r->band);
    if (r->prev_slot_parity == -2) {         /* was a separator: restore its cells */
        r->prev_slot_parity = -1;
        r->prev_color = -1;
    }

    /* Width, not truncation - see the layout note at the top of this file.
     * country_display() also falls back to Uwe's geo_coords table for the ~130
     * entities dxcc.c has never known, so Monaco, Malta, Andorra and the rest
     * stop printing nothing. */
    /* State marker (#25 item 1): while the operator chases this station's
     * State group and its State is known, the cell reads "Country ST" - the
     * country cut to leave room for the code - and the colour below takes
     * the State into account. sub_aw is UNKNOWN otherwise. */
    const uint32_t row_dial = src->dial_hz ? src->dial_hz : cat_get_frequency();
    int sub = -1;
    const roster_tag_t sub_aw = (other_band || !s_roster_sub_groups) ? ROSTER_UNKNOWN
        : award_roster_sub_tag(src->call, src->last_grid, row_dial, s_roster_band_mode,
                               s_roster_sub_groups, &sub);
    const char *sub_code = (sub_aw != ROSTER_UNKNOWN && sub >= 0) ? subdiv_code(sub) : "";
    char sub_country[24];
    const char *country;
    if (sub_code[0]) {
        /* Fit in PIXELS: the character estimate let "Canada ON" clip on the
         * preview (wide capitals). Shorten the country one character at a
         * time until the cell holds it; the code itself is never cut. */
        for (int room = COL_COUNTRY_CHARS - 1 - (int)strlen(sub_code); ; room--) {
            const char *c = room > 0 ? country_display(src->call, room) : NULL;
            snprintf(sub_country, sizeof sub_country, "%s%s%s", c ? c : "", c ? " " : "", sub_code);
            if (!c || lv_text_get_width(sub_country, (uint32_t)strlen(sub_country),
                                        &lv_font_montserrat_24, 0) <= COL_COUNTRY_W)
                break;
        }
        country = sub_country;
    } else {
        country = country_display(src->call, COL_COUNTRY_CHARS);
    }
    /* FOX badge (issue #27.3, Dan AD8LV): the Guided hint lives in the shared
     * status line, which the decoder overwrites every slot, so it flickered
     * and was gone half the time. The row itself is the persistent place.
     * Same test as the hint and Automatic mode (ft8_hound_looks_like_fox). */
    const bool is_fox = ft8_hound_enabled(ft8_hound_mode()) && ft8_hound_looks_like_fox(src);
    char fox_country[48];
    if (is_fox) {
        snprintf(fox_country, sizeof fox_country, "FOX %s", country);
        country = fox_country;
    }
    if (!country) country = "--";

    int snr = (int)src->last_snr_db;
    char b_snr[12], b_dt[12], b_hz[12], b_km[12], b_age[12];
    snprintf(b_snr,   sizeof(b_snr),   "%+d", snr);
    // Seconds since last heard, not heard_count - the browser's decode list
    // already shows this (Randy N4OPI asked for parity between the two, and
    // it's the more useful number: how stale is this row, not how many times
    // has it been seen). Rows age out of the table entirely at the max-age
    // setting below, so this never needs more than 2-3 digits.
    {
        int64_t age = (int64_t)time(NULL) - src->last_utc;
        if (age < 0) age = 0;
        // No "s" suffix: the heading says AGE and every value is seconds, so
        // the letter was 12 px of the width the country column now uses.
        snprintf(b_age, sizeof(b_age), "%u", (unsigned)age);
    }

    // DT: the station's slot-timing offset in seconds, relative to the band
    // consensus - the consensus carries our common RX audio latency, so
    // subtracting it makes an on-time station read ~0.0 (the WSJT-X-style
    // number Roy KI0ER asked for) and an off-time one show its true offset.
    // Falls back to the raw value while no consensus exists yet (first slot).
    //
    // ⚠ BLANK when the consensus came from fewer than two STATIONS. With one
    // station on the band the consensus is that station's own offset, so the
    // subtraction is identically zero and the column printed a confident +0.0
    // in every slot - a number that looks like a measurement and is not one
    // (Randy N4OPI, 2026-10-08: two Tab5s on a quiet band, his screen read
    // +0.0 every cycle while the browser's raw column read +0.2 to +1.0, and
    // the two disagreeing was what made him report it).
    //
    // The test is DISTINCT SENDERS, not sample count: his own log shows one
    // station decoded five times in a slot, which is five timing samples.
    {
        int consensus = 0;
        if (ft8_get_last_timing_stations() < 2) {
            snprintf(b_dt, sizeof(b_dt), "--");
        } else {
            (void)ft8_get_last_timing_ms(&consensus);
            snprintf(b_dt, sizeof(b_dt), "%+.1f",
                     ((int)src->last_dt_ms - consensus) / 1000.0f);
        }
    }
    snprintf(b_hz, sizeof(b_hz), "%d", (int)src->last_freq);

    /* Distance. THE GRID IS THE SOURCE AND THE CENTROID IS ONLY THE BACKSTOP,
     * never the other way round: a 4-character Maidenhead square places a
     * station to ~70-150 km, while geo_coords collapses a whole country to one
     * point - ~2,000 km from either US coast. Using the centroid where a grid
     * exists would replace a real measurement with a worse one.
     *
     * The column is blank so often because most FT8 messages carry no grid at
     * all: only a CQ and the opening exchange do, so a station heard sending a
     * report or an RR73 has never told us where it is. Those are the rows the
     * fallback fills.
     *
     * A centroid distance is PREFIXED WITH "~". It is an estimate, and an
     * unmarked estimate is a measurement we did not make - the same rule that
     * keeps a fabricated 599 out of the log. */
    bool km_ok = false, km_approx = false;
    double km_val = 0.0;
    if (s_user_loc_valid && src->last_grid[0]) {
        double rlat = 0.0, rlon = 0.0;
        if (maidenhead_to_latlon(src->last_grid, &rlat, &rlon)) {
            km_val = haversine_km(s_user_lat, s_user_lon, rlat, rlon);
            km_ok  = true;
        }
    }
    if (!km_ok && s_user_loc_valid) {
        km_ok = km_approx = country_centroid_km(src->call, s_user_lat,
                                                s_user_lon, &km_val);
    }
    if (km_ok) {
        double shown = s_distance_in_miles ? km_val * 0.621371 : km_val;
        snprintf(b_km, sizeof(b_km), "%s%d", km_approx ? "~" : "",
                 (int)(shown + 0.5));
    } else {
        snprintf(b_km, sizeof(b_km), "--");
    }

    /* E (blue) / O (amber) slot parity indicator, on the ACTIVE protocol's
     * grid (7.5 s FT4 / 15 s FT8). last_utc is whole seconds (boundary_ms/1000),
     * so an odd FT4 slot's .5 s got truncated - round to the nearest slot index
     * (+period/2 before the divide) to recover it. Hardcoding /15 flipped parity
     * only every OTHER FT4 slot (the "E E O O" bug) and disagreed with the TX
     * engine, which already uses ft8_op_mode_slot_ms(). */
    {
        int per_ms = ft8_op_mode_slot_ms();
        int64_t sidx = ((int64_t)src->last_utc * 1000 + per_ms / 2) / per_ms;
        int8_t parity = (sidx % 2) == 0 ? 1 : 0; /* 1=even 0=odd */
        if (parity != r->prev_slot_parity) {
            r->prev_slot_parity = parity;
            lv_label_set_text(r->l_slot, parity ? "E" : "O");
            lv_obj_set_style_text_color(r->l_slot,
                parity ? lv_color_hex(UI_COLOR_PRIMARY_BORDER)   /* steel blue = EVEN */
                       : lv_color_hex(0xE09040),  /* warm orange = ODD */
                0);
        }
    }

    set_text_if_changed(r->l_call,    r->prev_call,    sizeof(r->prev_call),    src->call);
    set_text_if_changed(r->l_msg,     r->prev_msg,     sizeof(r->prev_msg),     src->last_text);
    set_text_if_changed(r->l_country, r->prev_country, sizeof(r->prev_country), country);
    set_text_if_changed(r->l_snr,     r->prev_snr,     sizeof(r->prev_snr),     b_snr);
    set_text_if_changed(r->l_dt,      r->prev_dt,      sizeof(r->prev_dt),      b_dt);
    set_text_if_changed(r->l_hz,      r->prev_hz,      sizeof(r->prev_hz),      b_hz);
    set_text_if_changed(r->l_km,      r->prev_km,      sizeof(r->prev_km),      b_km);
    set_text_if_changed(r->l_age,     r->prev_age,     sizeof(r->prev_age),     b_age);

    /* Roster (#25, Dan AD8LV): ONLY the COUNTRY cell carries the DXCC state,
     * so the CALL/MESSAGE colours above keep their meaning. Magenta fill = new
     * entity, orange = new on this band (band mode), white = worked, dim grey
     * = confirmed. UNKNOWN (no entity, OWN index not caught up, or a row from
     * the band before a hop) keeps the plain secondary colour. The tag comes
     * from award_roster_tag(), the same function the web list uses. */
    {
        const roster_tag_t ent = other_band ? ROSTER_UNKNOWN
                               : award_roster_tag(src->call, row_dial, s_roster_band_mode);
        /* With a State: a new entity stays magenta; a new State (entity
         * already worked) is TEAL fill; otherwise the colour of whichever of
         * the two is more wanted (award_roster_more_wanted), so a confirmed
         * country with an unconfirmed State reads white, not grey - the
         * reason the filter let it through. */
        const bool new_sub = ent != ROSTER_NEW_ENTITY && sub_aw == ROSTER_NEW_ENTITY;
        const roster_tag_t aw = award_roster_more_wanted(ent, sub_aw);
        const int8_t key = new_sub ? 8 : (int8_t)aw;
        if (key != r->prev_aw) {
            r->prev_aw = key;
            lv_color_t tc = (aw == ROSTER_NEW_ENTITY) ? lv_color_white()
                          : (aw == ROSTER_NEW_BAND)   ? lv_color_hex(0xFFA040)
                          : (aw == ROSTER_WORKED)     ? lv_color_white()
                          : (aw == ROSTER_CONFIRMED)  ? lv_color_hex(0x909090)
                          :                             lv_color_hex(UI_COLOR_TEXT_SECONDARY);
            lv_obj_set_style_text_color(r->l_country, tc, 0);
            lv_obj_set_style_bg_color(r->l_country, lv_color_hex(new_sub ? 0x1F8A8A : 0xC040C0), 0);
            lv_obj_set_style_bg_opa(r->l_country,
                aw == ROSTER_NEW_ENTITY ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }

    /* Colour scheme: AMBER=actively working now, RED=own call heard,
       GREY=worked before, GREEN=CQ, WHITE=other */
    {
        int8_t col = 0; /* other / white */
        if (s_qso_active_target[0] && strcmp(src->call, s_qso_active_target) == 0) {
            col = 4; /* the one station we're mid-exchange with -> amber (highest priority) */
        } else if (s_my_call[0] && strstr(src->last_text, s_my_call)) {
            col = 2; /* own call in message -> red */
        } else if (is_fox) {
            col = 7; /* a Fox (Fox/Hound enabled) -> cyan, with "FOX" in COUNTRY */
        } else if (ft8_greylist_skipped_by_hand(src->call) ||
                   (s_greylist_en && ft8_greylist_contains(src->call))) {
            /* violet. The hand-skip arm is ungated on purpose: with
             * greylist_en off the row would redraw unchanged and the Skip
             * button would look like it had done nothing - the same way the
             * Pause button first read before it lit up. */
            col = 5;
        } else if (other_band) {
            col = 6; /* heard on the band before a hop -> darker grey, never acted on */
        } else if (adif_log_contains_call_on_band(src->call,
                       src->dial_hz ? src->dial_hz : cat_get_frequency())) {
            col = 3; /* worked before on the band it was HEARD on -> dim grey */
        } else if (strncmp(src->last_text, "CQ ", 3) == 0) {
            col = 1; /* CQ -> green */
        }
        if (col != r->prev_color) {
            r->prev_color = col;
            // Own-call and active-exchange rows are inverted (fill + white text)
            // instead of plain colour-on-black: field feedback (Ken KF0AYY,
            // comparing against DXFT8) found plain red text on the dark
            // background hard to read at a glance. Every other colour stays
            // plain text on the row's normal black background.
            bool inverted = (col == 2 || col == 4);
            lv_color_t fill = (col == 4) ? lv_color_hex(0xFFA040)   /* working now: amber */
                                          : lv_palette_main(LV_PALETTE_RED);
            lv_color_t c = (col == 4) ? lv_color_black()            /* amber fill needs dark text */
                         : (col == 2) ? lv_color_white()            /* red fill needs light text */
                         : (col == 3) ? lv_color_hex(0x808080)      /* worked: dim grey */
                         : (col == 6) ? lv_color_hex(0x5A5A5A)      /* other band: darker grey */
                         : (col == 5) ? lv_color_hex(0x9070C8)      /* grey-listed: violet */
                         : (col == 7) ? lv_palette_main(LV_PALETTE_CYAN) /* Fox */
                         : (col == 1) ? lv_palette_main(LV_PALETTE_GREEN)
                         :              lv_color_white();
            lv_obj_set_style_text_color(r->l_call, c, 0);
            lv_obj_set_style_text_color(r->l_msg,  c, 0);
            lv_obj_set_style_bg_color(r->l_call, fill, 0);
            lv_obj_set_style_bg_color(r->l_msg,  fill, 0);
            lv_obj_set_style_bg_opa(r->l_call, inverted ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_bg_opa(r->l_msg,  inverted ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }
    if (src->last_snr_db != r->prev_snr_db) {
        r->prev_snr_db = src->last_snr_db;
        lv_obj_set_style_text_color(r->l_snr, snr_color(snr), 0);
    }

    if (lv_obj_has_flag(r->row, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_clear_flag(r->row, LV_OBJ_FLAG_HIDDEN);
    }
}

static void hide_row(int i)
{
    if (!s_rows) return;
    row_widgets_t *r = &s_rows[i];
    if (!r->row) return;
    if (!lv_obj_has_flag(r->row, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(r->row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(r->row, LV_OPA_0, 0); // clear any hover highlight
    }
    if (s_row_hover == i) s_row_hover = -1;
}

// ft8_filter_match() is the shared filter matcher declared in ft8_qso.h
// (matches a decoded message against the CQ-run include/exclude terms). It was
// promoted out of this file when the robot landed so ft8_qso.c, ft8_robot.c and
// this view all share one implementation - use that one here.

static void rebuild_list(void)
{
    ft8_call_t *snap = table_snapshot();
    if (!snap) return;              // retried on the next refresh tick
    int n = 0;
    /* ALL bands: band hopping keeps the previous band's rows until they age
     * out. They are drawn below a separator and never acted on - every path
     * that acts on a row reads ft8_screen_get_all(), current band only. */
    ft8_screen_get_all_bands(snap, FT8_CALL_TABLE_SIZE, &n);
    /* Who to hold at the top - read once, here, for the reasons at s_pin_call. */
    char prev_pin[sizeof(s_pin_call)];
    snprintf(prev_pin, sizeof(prev_pin), "%s", s_pin_call);
    ft8_qso_get_pinned_call(s_pin_call, sizeof(s_pin_call));
    /* Log only the CHANGES - this runs about once a second. Nobody can watch the
       screen on the night this shipped, so the log is the evidence that the pin
       engaged and released at the right moments. */
    if (strcmp(prev_pin, s_pin_call) != 0) {
        if (s_pin_call[0]) ESP_LOGI(TAG, "decode list: holding %s at the top", s_pin_call);
        else               ESP_LOGI(TAG, "decode list: released %s from the top", prev_pin);
    }
    /* Order via the shared implementation in the data layer, so the browser's
       list (net/webserver.c /api/decodes) cannot drift from this one. The keys
       are handed in rather than read from statics inside the comparator, which
       is what makes it safe to call from the HTTP task too. */
    ft8_screen_sort_rows(snap, n, s_my_call, s_pin_call);

    SETTINGS_ON_HEAP(qs);
    settings_load_all(qs);
    if (s_distance_in_miles != qs->distance_in_miles && s_lbl_hdr_km) {
        lv_label_set_text(s_lbl_hdr_km, qs->distance_in_miles ? "MI" : "KM");
    }
    s_distance_in_miles = qs->distance_in_miles;

    // Keep the own-call cache (used for the red own-call row highlight) and
    // grid-derived location live, not just refreshed on FT8 screen entry
    // (ft8_screen_view_show()) - saving the callsign/grid via the CQ modal
    // while already sitting on the FT8 screen never re-triggers show(), so
    // the highlight would otherwise stay dead until a mode bounce.
    if (qs->my_callsign[0]) {
        size_t ci;
        for (ci = 0; ci < sizeof(s_my_call) - 1 && qs->my_callsign[ci]; ci++)
            s_my_call[ci] = (qs->my_callsign[ci] >= 'a' && qs->my_callsign[ci] <= 'z')
                           ? (char)(qs->my_callsign[ci] - 32) : qs->my_callsign[ci];
        s_my_call[ci] = 0;
    }
    s_user_loc_valid = false;
    if (qs->my_grid[0]) {
        s_user_loc_valid = maidenhead_to_latlon(qs->my_grid, &s_user_lat, &s_user_lon);
    }

    // While we're running our own CQ, hide other stations' CQ rows so replies
    // addressed to us aren't buried under unrelated CQ traffic. The "exclude
    // plain CQ" filter applies the same hide unconditionally.
    bool hide_cq = (ft8_qso_cq_filter_active() && !qs->ft8_filters.cq_show_others)
                   || qs->ft8_filters.excl_plain_cq;

    // Hide worked-before stations outright, when the operator asks for it
    // (Randy N4OPI). Per row, by the band the row was HEARD on (dial_hz):
    // since band hopping keeps rows across a hop, one repaint can hold two
    // bands. hide_wb_freq is the fallback for a row with no dial.
    bool     hide_wb      = qs->ft8_filters.hide_worked_before;
    uint32_t hide_wb_freq = hide_wb ? cat_get_frequency() : 0;

    // Roster (#25): one bounded catch-up of the DXCC index per repaint, never
    // one per row. Then "Only wanted entities" hides by the same tag that
    // colours the COUNTRY cell.
    award_tick(2000);
    s_roster_band_mode = qs->ft8_filters.roster_band_mode != 0;
    s_roster_sub_groups = qs->ft8_filters.roster_sub_groups;
    const roster_filter_t rf = {
        .only_wanted = qs->ft8_filters.roster_only_wanted,
        .wanted      = qs->ft8_filters.roster_wanted,
        .band_mode   = s_roster_band_mode,
        .new_calls   = qs->ft8_filters.roster_new_calls,
        .lotw_only   = qs->ft8_filters.roster_lotw_only,
        .sub_groups  = qs->ft8_filters.roster_sub_groups,
    };
    uint32_t wanted_freq  = (rf.only_wanted || rf.lotw_only) ? cat_get_frequency() : 0;

    // Also hide stations whose last decode landed on OUR TX parity while the
    // CQ run is active: we transmit over every slot we could hear them in, so
    // they can't be worked right now - and since the parity-aging pause
    // (06c8b9f) keeps their rows alive for the whole run (120 s window),
    // they'd otherwise sit frozen in the list for minutes. Display-only: the
    // table keeps them (the clash scan still sees their tones) and they
    // reappear the moment the run ends. Operator request 2026-07-16.
    bool cq_tx_even = false;
    bool cq_hide_our_parity = ft8_qso_cq_filter_active() &&
                              ft8_tx_get_parity_lock(&cq_tx_even);
    int  cq_per_ms = ft8_op_mode_slot_ms();

    // Who (if anyone) we're actively mid-exchange with right now, for the
    // "currently working" row highlight - distinct from the broader own-call
    // red highlight, which covers every station that's answered, not just
    // the one we're presently giving a report / waiting on a roger from.
    // Covers both a machine QSO's target and a manually-stepped partner
    // (ft8_qso_note_manual_target), so hand-run exchanges look the same.
    ft8_qso_get_working_target(s_qso_active_target, sizeof(s_qso_active_target));

    {
        SETTINGS_ON_HEAP(gq);
        settings_load_all(gq);
        s_greylist_en = gq->greylist_en;
    }

    int row = 0;
    /* Which rows the display filters keep; drawn below, band by band. */
    bool keep[FT8_CALL_TABLE_SIZE] = { false };
    for (int i = 0; i < n; i++) {
        // THE STATION WE ARE WORKING IS NEVER HIDDEN BY A DISPLAY FILTER (#176).
        // Roy KI0ER, on "Show only CQ callers": "if there is an active QSO
        // occurring with my callsign, the message display should also show all
        // relevant messages associated with that exchange ... even though they
        // are not CQ messages". He is right, and it generalises: every filter
        // here answers "who is worth looking at", and the answer can never
        // exclude the contact in progress. Applying the exemption to ALL of them
        // rather than only to the filter he happened to be using is what stops
        // this arriving again as a report about the include/exclude terms.
        //
        // s_qso_active_target covers a machine QSO's partner AND a manually
        // stepped one (ft8_qso_note_manual_target), so a hand-run exchange
        // behaves the same - it is the same string the "currently working" row
        // highlight uses, so the row that is highlighted can no longer be the row
        // that is hidden.
        bool is_partner = s_qso_active_target[0] &&
                          strcasecmp(snap[i].call, s_qso_active_target) == 0;
        /* ⛔ AND ANYONE WHO IS TALKING TO US. #176's exemption covered the
         * contact IN PROGRESS; it did not cover the one trying to START.
         *
         * Serhiy AA1SL, 2026-10-21, with only_cq set: "zero connect, not even
         * attempt to handshake any stations". A reply to his CQ does not
         * begin with "CQ ", so incl_cq_only dropped it before any exchange
         * existed to make him a partner - he could not see the people
         * answering him.
         *
         * This row is already painted RED when the text carries our callsign
         * (update_row, col 2), so the information was here and only the
         * filter did not use it. A message addressed to us can never be an
         * answer to "who is worth looking at". */
        const bool mentions_me = s_my_call[0] && strstr(snap[i].last_text, s_my_call);
        const bool js8_list = js8_mode_now();
        if (!is_partner && !mentions_me) {
            if (hide_cq && strncmp(snap[i].last_text, "CQ ", 3) == 0) continue;
            /* Worked before on THIS band, and the operator asked for them to
             * go (Randy N4OPI). Same band-aware test the row grey uses, so a
             * hidden row and a dim row can never disagree about who counts as
             * worked - and the grey stays unconditional, which is what every
             * operator who leaves this off still sees. */
            if (hide_wb && adif_log_contains_call_on_band(snap[i].call,
                               snap[i].dial_hz ? snap[i].dial_hz : hide_wb_freq)) continue;
            /* Roster (#25): the same award_roster_shown() the web list calls.
             * ⛔ NOT in JS8 (operator 2026-12-06). The filters live in the
             * shared qs.ft8_filters, so an FT8 hunting setup (CQ only, Only
             * wanted, LoTW, New calls, States) emptied the JS8 Stations table:
             * JS8 stations rarely send "CQ", and the list is people to talk
             * to, not entities to chase. The COUNTRY tag and worked-before
             * stay. The web list (/api/decodes) makes the same exemption. */
            if (!js8_list && !award_roster_shown(snap[i].call, snap[i].last_grid,
                    snap[i].dial_hz ? snap[i].dial_hz : wanted_freq, &rf)) continue;
            if (cq_hide_our_parity) {
                // Same nearest-slot parity rounding as the per-row E/O indicator.
                int64_t sidx = ((int64_t)snap[i].last_utc * 1000 + cq_per_ms / 2) / cq_per_ms;
                if (((sidx % 2) == 0) == cq_tx_even) continue;
            }
            if (!js8_list && qs->ft8_filters.incl_cq_only &&
                !award_roster_calling(snap[i].last_text, qs->ft8_filters.roster_rr73_cq)) continue;
            if (!ft8_filter_match(snap[i].last_text, &qs->ft8_filters)) continue;
        }
        keep[i] = true;
    }
    s_list_count = 0;
    for (int i = 0; i < n; i++) if (keep[i]) s_list_count++;

    /* The current band first, in the shared order. */
    bool cur[FT8_CALL_TABLE_SIZE];
    for (int i = 0; i < n; i++) cur[i] = ft8_screen_row_on_current_band(&snap[i]);
    for (int i = 0; i < n && row < MAX_ROWS; i++)
        if (keep[i] && cur[i]) update_row(row++, &snap[i]);

    /* Then each other band under its own separator: "20m - before the hop -
     * 14:20 UTC", the time being the newest decode in that group. Normally
     * one group - rows age out (90 s) inside one 2 min dwell. */
    bool done[FT8_CALL_TABLE_SIZE] = { false };
    for (int i = 0; i < n && row < MAX_ROWS; i++) {
        if (!keep[i] || cur[i] || done[i]) continue;
        char b[6], bj[6];
        band_label(snap[i].dial_hz, b, sizeof b);
        int64_t newest = 0;
        for (int j = i; j < n; j++) {
            if (!keep[j] || cur[j] || done[j]) continue;
            band_label(snap[j].dial_hz, bj, sizeof bj);
            if (strcmp(b, bj) == 0 && snap[j].last_utc > newest) newest = snap[j].last_utc;
        }
        char sep[64];
        time_t t = (time_t)newest;
        struct tm tm;
        gmtime_r(&t, &tm);
        snprintf(sep, sizeof sep, "%s - before the hop - %02d:%02d UTC",
                 b[0] ? b : "?", tm.tm_hour, tm.tm_min);
        separator_row(row++, sep);
        for (int j = i; j < n && row < MAX_ROWS; j++) {
            if (!keep[j] || cur[j] || done[j]) continue;
            band_label(snap[j].dial_hz, bj, sizeof bj);
            if (strcmp(b, bj) != 0) continue;
            done[j] = true;
            update_row(row++, &snap[j]);
        }
    }
    for (int i = row; i < MAX_ROWS; i++) {
        hide_row(i);
    }
}

static void t_refresh_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_refresh_pending) return;
    // Don't reorder/reposition rows while the user is drag-selecting one —
    // the row under their finger must stay put until they lift.
    if (s_in_selection_mode) return;
    s_refresh_pending = false;
    rebuild_list();
}

// Smoothly drive the slot countdown bar. Runs fast (~50 ms) and uses
// sub-second time so the bar glides to 0 instead of snapping per second.
// Period is read each tick from ft8_op_mode_slot_ms() (15000 FT8 / 7500 FT4)
// so this never drifts out of sync with the slot engine's actual period -
// the bar's range (lv_bar_set_range) is kept in step alongside it below.
// Also owns the bar colour: red while a TX burst is ACTIVE, otherwise the
// EVEN/ODD slot colour, computed on the ACTIVE protocol's grid (7.5 s FT4 /
// 15 s FT8) so it matches the slot engine and TX parity.
static void t_slotbar_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_bar_slot) return;
    if (!s_container || lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN)) return;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int period_ms = ft8_op_mode_slot_ms();
    lv_bar_set_range(s_bar_slot, 0, period_ms);
    int64_t now_ms = (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
    int slot_ms = (int)(now_ms % period_ms);
    int remain_ms = period_ms - slot_ms;
    if (remain_ms < 0) remain_ms = 0;
    lv_bar_set_value(s_bar_slot, remain_ms, LV_ANIM_OFF);

    lv_color_t col;
    if (ft8_tx_get_status(NULL, 0, NULL) == FT8_TX_ACTIVE) {
        col = lv_palette_main(LV_PALETTE_RED);
    } else {
        // Slot parity (EVEN/ODD) on the ACTIVE protocol's grid (7.5 s FT4 /
        // 15 s FT8) - must match the slot engine and TX parity (ft8_tx also
        // uses ft8_op_mode_slot_ms), or the colour flips every OTHER FT4 slot
        // (the "E E O O" bug the countdown showed).
        bool is_even = ((now_ms / period_ms) % 2) == 0;
        col = is_even ? lv_color_hex(UI_COLOR_PRIMARY_BORDER) : lv_color_hex(0xE09040);
    }
    lv_obj_set_style_bg_color(s_bar_slot, col, LV_PART_INDICATOR);
}

static void start_cq_run(bool interactive);          // defined below
static volatile bool s_web_cq_pending;               // set from the HTTP task

/* The MODE label repaint, raised from the drawer or the HTTP task and serviced
 * on the LVGL task in this file's tick. Defined with mode_label() further
 * down, next to the text it paints. */
static volatile bool s_mode_label_dirty;
static void mode_label_repaint(void);

/* The browser's Flush. Ryan KK6DZB, 2026-10-14: "No flush button in the
 * webUI?" - the Tab5 tab bar has had one since the JS8 page shipped and the
 * page did not. Deferred rather than done on the HTTP task because
 * js8_chat_clear() is a bare memset of a shared store and the repaint is
 * LVGL's: doing it here makes the browser's Flush the SAME code path as the
 * button, rather than a second one that races differently. */
static volatile bool s_web_js8_flush_pending;

/* JS8 free-text send requested from the browser. Same deferral as the CQ flag
 * and for the same reason: the HTTP task leaves the text behind and the 1 Hz
 * LVGL timer acts on it. The result travels back through /api/status, because
 * a toast on the Tab5 is invisible to someone in another room. */
static char          s_web_ftx_text[256];
static volatile bool s_web_ftx_pending;
static char          s_web_ftx_result[64];
/* The JS8 SNR/GRID macros from the browser. -1 = nothing pending, 0 = SNR,
 * 1 = GRID. Same deferral and the same reason as the free text above. */
static volatile int  s_web_js8_macro = -1;
/* The macro SHEET's directive, from the browser. A STRING rather than an
 * index, for the same reason js8_send_directive() takes one: there is no
 * command table here to fall out of step with the library's. Empty = nothing
 * pending; only the HTTP task writes it and only the LVGL timer clears it,
 * which is the same single-writer rule as the flags around it. */
static char          s_web_js8_cmd[16] = "";
// Randy N4OPI: the web FT8 page had no way to choose the CQ slot parity, so a
// browser operator could start a CQ but not say which window it went out in.
// -2 = nothing pending. The HTTP task writes the setting itself; it leaves the
// value here only so the 1 Hz timer repaints the button, which belongs to
// taskLVGL.
static volatile int  s_web_parity_pending = -2;
static void update_parity_btns(void);   // defined with the button, used by the 1 Hz drain above it

// Web reply-to-station request (Phase 6 of web parity: the operator explicitly
// wanted TX from the browser). Same deferral as the CQ flag: the HTTP task only
// writes the request; the 1 Hz LVGL timer builds and arms it, because
// ft8_qso_build_manual_reply() and everything downstream are LVGL-thread-only.
// s_web_reply_result carries the outcome back to the browser via /api/status -
// a toast on the Tab5 is invisible from another room.
static char          s_web_reply_call[FT8_CALL_MAX_LEN];   // "" = nothing pending
static volatile bool s_web_reply_retarget;   // this pick may abandon a live exchange (T43)
static volatile bool s_web_reply_pending;
/* How long a pick may sit waiting for the closing 73 to finish (Randy N4OPI,
 * 2026-09-25). 0 = nothing queued.
 *
 * "When in an exchange, I have received an RR73, and I'm queued up to auto
 * transmit my 73, I'd like to be able to click my next target CQ caller from
 * the list. As it functions now, I have to wait for my 73 to finish
 * transmitting and the exchange to be logged before I can pick a new target,
 * which is a few seconds into the next cycle, and by then the caller I wanted
 * to reach may have cleared from the display."
 *
 * The refusal he is hitting is real and the QSO machine is right to make it -
 * but only for the states where a new target would CLOBBER a live exchange.
 * FT8_QSO_WAIT_DONE is not one of those: the outcome is already decided, the
 * closing message is armed, and nothing the operator picks now can change it.
 * WAIT_DONE is also the LONGEST of the busy states from the operator's point
 * of view - it is entered the moment the 73 is armed, which is typically ~15 s
 * before the burst even starts, and it is not cleared until the next decode
 * slot's ft8_qso_advance() sees TX idle, so it can refuse for most of a minute.
 * That is the window his caller disappears in.
 *
 * So a pick made during WAIT_DONE is HELD rather than refused, and retried by
 * the same 1 Hz drain until the machine is free.
 *
 * ⭐ THE CALLSIGN IS QUEUED, NOT THE BUILT REQUEST. web_reply_drain() derives
 * everything - decode row or pileup fallback, report, tone, TX1-vs-report-first
 * - at the moment it runs. Freezing a request built up to a minute earlier
 * would transmit a stale report at a station whose row may have been refreshed
 * (or aged out into the pileup) in between. Re-running the whole drain costs
 * one table scan a second and is always current.
 *
 * Bounded on purpose: an exchange that does not end - a TIMEOUT that never
 * advances, the FT8 view hidden - must not leave a pick to fire minutes later
 * unasked. That is the same hazard the CQ flag's comment warns about. */
#define WEB_REPLY_QUEUE_MAX_MS 90000
static int64_t s_web_reply_queued_us;   /* 0 = not queued; else when it was */
// Mid-QSO override requested from the browser (#205, Randy N4OPI: operating FT8
// "from another room or location", where the Tab5's Re-send / RR73 / 73 buttons
// and its tap-to-cancel are out of reach). Same deferral as the reply flag - the
// QSO machine belongs to the LVGL task - and consumed even when FT8 is down, so
// a stale request can never fire minutes later unasked.
//   0 = none, 1 = resend, 2 = RR73, 3 = 73, 4 = abort
static volatile int s_web_override_pending;

// #221: FT8/FT4 preset requested over the API. Switching sub-mode is not just a
// setting - apply_freq_preset() also retunes the radio, clears stale decodes and
// repaints two labels, and it must run on taskLVGL. Same deferral as the CQ and
// override requests: the HTTP task leaves a request, the 1 Hz timer performs it.
// Packed rather than two variables so a half-applied request cannot be drained.
/* The protocol a sub-mode means, for the log lines below.
 *
 * ⛔ THIS USED TO BE ITS OWN COPY OF ft8_op_mode_protocol()'s SWITCH, and the
 * JS8 submodes are exactly what a duplicate like that gets wrong: the copy
 * would have kept saying "JS8" while the operator had selected Turbo. The one
 * implementation now lives in ft8_test.c and takes the mode as an argument. */
static inline ftx_protocol_t mode_protocol(ft8_op_mode_t m)
{
    return ft8_op_mode_protocol_for(m);
}

static void apply_freq_preset(uint32_t freq_hz, ft8_op_mode_t mode, const char *src);   // defined below
static volatile uint32_t s_web_preset_hz  = 0;    // 0 = nothing pending
/* The sub-mode a deferred web preset asked for. Was a bool, which could not
 * hold JS8 and put it on the FT8 branch. */
static volatile ft8_op_mode_t s_web_preset_mode = FT8_OP_MODE_FT8;
// The OUTCOME OF THE LAST BROWSER COMMAND - not a description of the current
// state, which is what it looked like to Randy N4OPI: "'Busy: working KA3PMW'
// never clears until a new QSO is initiated", and the same for "QSO cancelled"
// after the picked-up QSO had completed and logged. It was only ever overwritten
// by the NEXT command, so a refusal from ten minutes ago still sat on screen
// describing a station already in the log - and, because the status lines are
// pinned, sat on top of the TX power/SWR readout as well.
//
// Every string written here answers "what happened when I clicked that": it
// belongs to the click, so it expires with it. A live condition has its own
// field in /api/status (ft8.st, working, tx_w/tx_swr) and does not need to be
// mirrored in a sentence.
#define WEB_RESULT_TTL_MS 20000
static char          s_web_reply_result[64];
static int64_t       s_web_reply_result_us;      // 0 = nothing has been said yet
static bool          s_web_result_sticky;        // outlives WEB_RESULT_TTL_MS
static bool          s_web_done_said;            // DONE reported once per QSO
static bool          s_web_timeout_said;          // TIMEOUT reported once per QSO - see web_result_set_sticky's TIMEOUT call below

/* ⭐ THE OUTCOME OF A BROWSER CLICK IS NOW IN THE LOG, NOT ONLY ON THE BANNER.
 *
 * Randy N4OPI, 2026-10-25, twice: "busy when it isn't", with the diag attached
 * both times - "hopefully the clue is in the diag file". It was not, and it
 * could not have been. The Tab5's own refusal logs (ft8_tx_modal.c's
 * "transmit refused: %s"), but every refusal on the web path wrote a sentence
 * for /api/status and nothing at all for the log, so a 1 MB capture of the
 * exact window held no trace of the click or of the answer he got.
 *
 * ⛔ LOGGED HERE RATHER THAN AT THE NINE RETURNS. web_reply_drain() has nine
 * silent exits (busy, queued, expired, no snapshot, not in either list, two
 * build failures, pounce refused, could not arm) and sprinkling an ESP_LOG at
 * each is the version that rots - the tenth one gets added without it. Every
 * one of them already funnels through these two setters for the timestamp, so
 * this is the same choke point, used for the same reason.
 *
 * ⚠ ON CHANGE ONLY. The WAIT_DONE queue re-writes "Queued: ..." on every 1 Hz
 * tick for up to WEB_REPLY_QUEUE_MAX_MS (90 s), so logging unconditionally
 * would put 90 identical lines into the capture and push the window that
 * matters out past the 128 KB flash-persist cap. */
static char s_web_result_logged[64];

static void web_result_log(void)
{
    if (strcmp(s_web_reply_result, s_web_result_logged) == 0) return;
    snprintf(s_web_result_logged, sizeof(s_web_result_logged), "%s", s_web_reply_result);
    ESP_LOGI(TAG, "web result: %s [qso=%s]", s_web_reply_result,
             ft8_qso_state_name(ft8_qso_get_state()));
}

// Every write goes through here so none can forget the timestamp. The printf
// attribute keeps the compiler checking the format strings it used to check
// when these were plain snprintf() calls.
static void web_result_set(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void web_result_set(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_web_reply_result, sizeof(s_web_reply_result), fmt, ap);
    va_end(ap);
    s_web_reply_result_us = esp_timer_get_time();
    s_web_result_sticky   = false;   // an answer to a click expires with the click
    web_result_log();
}

// A completed QSO is the one result here that nobody clicked for, so nothing
// will come along to replace it and a 20 s timer is the wrong owner (Randy
// N4OPI: he steps away, comes back, and wants to see that the contact
// finished). It stands until the operator's NEXT action writes over it.
//
// ⭐ Why this is in web_r and not in the live status: the two obvious
// implementations were both rejected, and this is the third. Holding the engine
// in DONE longer blocks the next QSO - exactly what forced the 20 s expiry onto
// the sticky TIMEOUT notice, which stops the automatic pickers while it stands.
// Freezing the display shows DONE while the machine has moved on, which is a
// lie about live state. web_r is neither: it is a record of something that
// HAPPENED, it holds nothing, and this file's own comment already draws that
// line - a live condition has its own field, an event does not.
static void web_result_set_sticky(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void web_result_set_sticky(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_web_reply_result, sizeof(s_web_reply_result), fmt, ap);
    va_end(ap);
    s_web_reply_result_us = esp_timer_get_time();
    s_web_result_sticky   = true;
    web_result_log();
}

// Cancel is the one browser action that should leave NOTHING behind - the
// operator asked for it to "just cancel and never show Cancelling... go back
// to the initial view", not a confirmation that fades after WEB_RESULT_TTL_MS
// (20 s). Setting s_web_reply_result_us to 0 makes the getter's own "nothing
// has been said yet" check (`!s_web_reply_result_us`) true immediately,
// rather than waiting for the TTL - same field, same getter, just skipping
// straight to the state it would reach on its own in 20 s.
static void web_result_clear(void)
{
    s_web_reply_result[0] = '\0';
    s_web_reply_result_us = 0;
    s_web_result_sticky   = false;
    // Forget what was logged with it, so the SAME sentence after a clear is a
    // new event and gets its own line rather than being swallowed as a repeat.
    s_web_result_logged[0] = '\0';
}

/* ⭐ THE ARRIVAL IS LOGGED SEPARATELY FROM THE OUTCOME, and it has to be.
 *
 * web_result_log() can only speak for picks that reached web_reply_drain().
 * A pick that is dropped before it ever drains - the FT8 screen not up, or the
 * POST never arriving at all because the browser's socket died (Randy's own
 * captures carry httpd_sock_err 11 and 104 either side of the window) - writes
 * nothing, and "no line" would then be indistinguishable from "no click". One
 * line here makes that difference readable: an arrival with no result means
 * the pick was lost inside the firmware, no arrival means it never landed.
 *
 * The state goes in because a single click and the browser's own follow-up
 * dblclick arrive as two picks milliseconds apart, and what separates "the
 * second one collided with the first" from "the machine was already stuck" is
 * which state the second one found. */
static void web_reply_request_log(const char *call, bool retarget)
{
    ESP_LOGI(TAG, "web reply request: %s%s [qso=%s]", call,
             retarget ? " (retarget/double-click)" : "",
             ft8_qso_state_name(ft8_qso_get_state()));
}

void ft8_screen_view_request_reply(const char *call)
{
    if (!call || !call[0]) return;
    snprintf(s_web_reply_call, sizeof(s_web_reply_call), "%s", call);
    s_web_reply_pending  = true;
    s_web_reply_retarget = false;
    web_reply_request_log(call, false);
}

void ft8_screen_view_request_reply_retarget(const char *call)
{
    if (!call || !call[0]) return;
    snprintf(s_web_reply_call, sizeof(s_web_reply_call), "%s", call);
    s_web_reply_pending  = true;
    s_web_reply_retarget = true;
    web_reply_request_log(call, true);
}

// #221: ask for a sub-mode preset from the API. freq_hz of 0 means "keep the
// current frequency, only change sub-mode".
// Defined further down, beside the preset tables it reads - those tables belong
// with the preset UI, and this is used by the API drain above them.
static uint32_t calling_freq_for(ft8_op_mode_t mode, uint32_t near_hz);

void ft8_screen_view_request_preset(uint32_t freq_hz, ft8_op_mode_t mode)
{
    s_web_preset_mode = mode;
    s_web_preset_hz  = freq_hz ? freq_hz : 1;   // 1 = sentinel for "current freq"
}

void ft8_screen_view_request_override(int what)
{
    if (what < 1 || what > 6) return;   /* 6 = skip exchange (T43) */
    s_web_override_pending = what;
}

const char *ft8_screen_view_get_web_reply_result(void)
{
    // Reports expiry rather than clearing it: this runs on the HTTP task while
    // the LVGL task owns the buffer, and a reader must not write into another
    // task's string.
    if (!s_web_reply_result[0] || !s_web_reply_result_us) return "";
    if (!s_web_result_sticky &&
        esp_timer_get_time() - s_web_reply_result_us > (int64_t)WEB_RESULT_TTL_MS * 1000)
        return "";
    return s_web_reply_result;
}

// Runs on the LVGL task from t_clock_cb. Mirrors row_activate() + the TX modal's
// buttons, minus the modal: the browser already confirmed, so the built message
// goes straight to the same arm/pounce calls the modal's buttons make.
static void web_reply_drain(void)
{
    char call[FT8_CALL_MAX_LEN];
    snprintf(call, sizeof(call), "%s", s_web_reply_call);
    const bool retarget = s_web_reply_retarget;
    s_web_reply_pending  = false;
    s_web_reply_call[0]  = '\0';
    /* ⛔ Consumed here with the pick, not left standing. The flag is the
     * licence to abandon a live exchange, and an ordinary single click
     * inheriting it from an earlier double click would throw away a contact
     * nobody meant to drop.
     *
     * The WAIT_DONE queue below re-arms s_web_reply_pending without it, which
     * is correct: by the time that pick fires the exchange has closed, so
     * there is nothing left to abandon. */
    s_web_reply_retarget = false;

    ft8_call_t *snap = table_snapshot();
    if (!snap) { web_result_set("Internal: no snapshot buffer"); return; }
    int n = 0;
    ft8_screen_get_all(snap, FT8_CALL_TABLE_SIZE, &n);
    const ft8_call_t *match = NULL;
    for (int i = 0; i < n; i++)
        if (strcmp(snap[i].call, call) == 0) { match = &snap[i]; break; }

    char busy_target[24] = "";
    if (ft8_qso_is_busy(busy_target, sizeof(busy_target))) {
        /* ⭐ RE-TARGET: abandon what is running and take this station instead
         * (Randy N4OPI - the third piece of T43, after Skip and the
         * directed-CQ filter). Only on a DOUBLE click, and only for a
         * DIFFERENT station.
         *
         * ⛔ NOT when the exchange is already settled. FT8_QSO_WAIT_DONE
         * means our closing 73/RR73 is armed and the contact is made;
         * abandoning there would grey-list a station we have just WORKED, and
         * the queue below already does the right thing - it waits the moment
         * out and then calls the new one. So WAIT_DONE falls through
         * deliberately.
         *
         * ⛔ Re-targeting the SAME station is not a re-target. Double-clicking
         * the row you are already working must not abandon and restart it, so
         * it falls through to the ordinary busy handling.
         *
         * The burst is stopped the way Cancel and Skip stop it:
         * ft8_tx_disarm() clears only an ARMED request, and
         * ft8_tx_request_abort() is what breaks a live symbol-send loop.
         * Without both, the old message keeps going out at the new station. */
        if (retarget && busy_target[0] &&
            strcmp(call, busy_target) != 0 &&
            ft8_qso_get_state() != FT8_QSO_WAIT_DONE) {
            char serr[64] = "", who[FT8_CALL_MAX_LEN] = "";
            ft8_tx_disarm();
            ft8_tx_request_abort();
            if (ft8_qso_skip_exchange(who, sizeof who, serr, sizeof serr)) {
                ft8_qso_final_watch_clear();
                ESP_LOGI(TAG, "web re-target: dropped %s for %s, auto-answer left ON",
                         who, call);
                busy_target[0] = '\0';   /* fall through and work the new one */
            } else {
                web_result_set("%s", serr[0] ? serr : "Could not drop the exchange");
                return;
            }
        } else if (retarget && !busy_target[0] &&
                   ft8_qso_get_state() == FT8_QSO_CQ) {
            /* Calling CQ with nobody answering yet. There is no partner to
             * give up on, so ft8_qso_skip_exchange() rightly refuses - a plain
             * abort is what "work that station instead" means here, and it
             * grey-lists nobody. */
            ft8_tx_disarm();
            ft8_tx_request_abort();
            ft8_qso_abort();
            ESP_LOGI(TAG, "web re-target: dropped the CQ run for %s", call);
        }
    }
    if (busy_target[0] || ft8_qso_is_busy(busy_target, sizeof(busy_target))) {
        /* WAIT_DONE = the closing 73/RR73 is armed and the exchange's outcome
         * is settled. Hold the pick instead of dropping it, and let the next
         * 1 Hz tick try again - see WEB_REPLY_QUEUE_MAX_MS. Every OTHER busy
         * state still refuses outright: those are live exchanges, and starting
         * a second one would clobber the first, which is exactly what
         * ft8_qso_start()'s own guard exists to prevent. */
        if (ft8_qso_get_state() == FT8_QSO_WAIT_DONE) {
            int64_t now = esp_timer_get_time();
            if (s_web_reply_queued_us == 0) s_web_reply_queued_us = now;
            if (now - s_web_reply_queued_us <
                (int64_t)WEB_REPLY_QUEUE_MAX_MS * 1000) {
                /* Put it back for the next tick. Deliberately re-armed rather
                 * than held in a second variable: a newer click overwrites
                 * s_web_reply_call and simply wins, which is what a second
                 * pick means. */
                snprintf(s_web_reply_call, sizeof(s_web_reply_call), "%s", call);
                s_web_reply_pending = true;
                web_result_set("Queued: %s, after this %s", call,
                               busy_target[0] ? "exchange" : "transmission");
                return;
            }
            s_web_reply_queued_us = 0;
            web_result_set("Gave up waiting to call %s", call);
            ESP_LOGW(TAG, "web reply: queued pick '%s' expired after %d s",
                     call, WEB_REPLY_QUEUE_MAX_MS / 1000);
            return;
        }
        s_web_reply_queued_us = 0;
        if (busy_target[0]) web_result_set("Busy: working %s", busy_target);
        else                web_result_set("Busy: calling CQ");
        return;
    }
    s_web_reply_queued_us = 0;   /* got through - the queue is spent */

    ft8_tx_request_t req;
    bool is_fresh_grid = false;
    char err[64];
    if (match) {
        if (!ft8_qso_build_manual_reply(match, ft8_tx_pick_tone_hz(), &req, &is_fresh_grid, err, sizeof(err))) {
            web_result_set("%s", err[0] ? err : "Could not build the reply");
            return;
        }
    } else {
        // Not in the live decode table - a row is gone after FT8_ROW_STALE_SEC
        // (120 s) with no fresh decode, or the browser's own poll can be a
        // cycle older still. But the pileup list has NO expiry of its own by
        // design (ft8_pileup.h: "so the operator can go back and work someone
        // ... even after they've aged out of the live decode list"), so a
        // caller can sit there for minutes - and this endpoint used to refuse
        // outright the moment the decode row was gone, even though the Tab5's
        // own pileup screen has always had a working fallback for exactly this
        // (Randy N4OPI: he could click a pileup entry on the web page and get
        // "no longer in the decode list" for a caller he could work fine from
        // the Tab5 sitting right next to it). Same fallback here now: reply
        // report-first from the pileup entry's own cached SNR, same shape
        // cqrun_answer() and ft8_pileup_modal.c's row_work_cb already use.
        ft8_pileup_entry_t pile[FT8_PILEUP_MAX];
        int pn = ft8_pileup_get_all(pile, FT8_PILEUP_MAX);
        const ft8_pileup_entry_t *pmatch = NULL;
        for (int i = 0; i < pn; i++)
            if (strcmp(pile[i].call, call) == 0) { pmatch = &pile[i]; break; }
        if (!pmatch) {
            // Genuinely gone from both lists - refusing is still right here,
            // not transmitting at a station with no trace of ever calling.
            web_result_set("%s is no longer in the decode list", call);
            return;
        }
        bool fd_mode = settings_get_fd_mode_active();   // narrow - see its own comment
        char rpt[8];
        const char *extra = NULL;
        if (!fd_mode) {
            ft8_qso_fmt_report(pmatch->snr_db, rpt, sizeof(rpt));
            extra = rpt;
        }
        if (!ft8_tx_build_request(FT8_TX_KIND_REPLY, pmatch->call, ft8_tx_pick_tone_hz(),
                                  pmatch->last_seen_utc, extra, &req, err, sizeof(err))) {
            web_result_set("%s", err[0] ? err : "Could not build the reply");
            return;
        }
        is_fresh_grid = false;   // report-first is never TX1
        ESP_LOGI(TAG, "web reply: %s via pileup fallback, report=%s",
                 call, extra ? extra : "(grid TX1, FD mode)");
    }

    /* The full auto-sequencer, because the operator is NOT in front of the
     * radio to click each exchange step - that was always the reason, and it
     * used to be applied only to a fresh CQ.
     *
     * ⛔ THAT TEST WAS THE WRONG ONE, and its own rationale said so. Randy
     * N4OPI, 2026-09-25: "If I am in an exchange and a different operator calls
     * me out of the blue (not responding to a CQ or previous call from me) I
     * can click on their call and the next exchange is sent, but it is forever
     * in manual QSO mode. Not auto QSO. Is this intentional behaviour?"
     *
     * It was intentional, and it was backwards. is_fresh_grid is false for ANY
     * message addressed to us carrying a payload - which is exactly the
     * unsolicited caller, the one case where an operator in another room most
     * wants the sequencer to take over. He then had to click every remaining
     * step of a QSO he did not start.
     *
     * What actually matters here is not "was it a CQ" but "is there an exchange
     * left to run". We are past the busy gate above, so the QSO machine is
     * IDLE/DONE/TIMEOUT and whatever we send now OPENS an exchange - except a
     * closing 73, where the contact is already over and a sequencer would have
     * nothing to sequence. So: everything but the closing message starts a QSO.
     *
     * ⭐ ft8_qso_start() is already built for entering mid-ladder and has been
     * since #234/#292: a REPLY carrying a report starts in WAIT_ROGER, and a
     * ROGER_RPT starts in WAIT_RR73, both with first_rpt seeded so RST_SENT
     * logs. Those branches exist precisely because the pileup path - a station
     * who called US - needs them. This just stops the web path from being the
     * one caller that never uses them.
     *
     * A closing 73 still takes the one-shot arm below, with the same manual-QSO
     * bookkeeping the modal's Transmit does (working-highlight, and
     * ft8_qso_notify_manual_final() seeding WAIT_DONE so it still logs to
     * ADIF).
     *
     * ⚠ Randy also offered "single click for next exchange, double click to
     * enter Auto QSO". Not taken: a double-click is an awkward gesture on a
     * touch browser page, and making the plain click do the right thing removes
     * the need for a second one. If anyone does want a single-message click
     * back, it is an "auto": false field on the reply command, not a rework. */
    if (req.kind != FT8_TX_KIND_73) {
        if (ft8_qso_start(&req, err, sizeof(err))) {
            /* Say Hound when it is one (#29 item 9, Dan AD8LV): the browser
             * has no confirm dialog to announce it, and the Fox/Hound rules
             * change where the R-report goes and drop the 73. */
            web_result_set("Working %s (auto QSO%s)", call,
                           ft8_qso_is_hound_active() ? ", as Hound" : "");
            ESP_LOGI(TAG, "web reply: auto QSO with %s (%s)", call,
                     is_fresh_grid ? "answered their CQ" : "they called us");
        } else {
            web_result_set("%s", err[0] ? err : "Pounce refused");
        }
        return;
    }
    if (ft8_tx_arm(&req, err, sizeof(err))) {
        if (req.target_call[0]) ft8_qso_note_manual_target(req.target_call);
        if (req.kind == FT8_TX_KIND_73)
            ft8_qso_notify_manual_final(req.target_call, req.extra_field);
        web_result_set("Armed: %s", req.display_text);
        ESP_LOGI(TAG, "web reply: armed '%s'", req.display_text);
    } else {
        web_result_set("%s", err[0] ? err : "Could not arm");
    }
}

/* Respawn watchdog pacing - see the note at the check itself for the 390-retry
 * incident these numbers exist to prevent. */
#define RESPAWN_FAST_TRIES 3
#define RESPAWN_FAST_MS    1000
#define RESPAWN_SLOW_MS    30000

static uint32_t s_respawn_next_ms = 0;
static int      s_respawn_tries   = 0;

/* Pending automatic re-calls (issue #27.1, Dan AD8LV). The radio can key for
 * these minutes after the last tap, so the glass must say so. Shown in the
 * override row's place: that row is only up during an exchange, and a
 * re-call only fires while the machine is idle or calling CQ. */
static void recall_cancel_tap_cb(lv_event_t *e)
{
    (void)e;
    int n = ft8_qso_recall_cancel(NULL);
    ESP_LOGI(TAG, "recall line tapped: %d pending re-call(s) cancelled", n);
    if (s_lbl_recall) lv_obj_add_flag(s_lbl_recall, LV_OBJ_FLAG_HIDDEN);
}

static void recall_line_sync(void)
{
    if (!s_lbl_recall) return;
    ft8_qso_recall_t rc[4];
    int n = ft8_qso_recall_list(rc, 4);
    bool ovr_up = s_btn_override_resend &&
                  !lv_obj_has_flag(s_btn_override_resend, LV_OBJ_FLAG_HIDDEN);
    if (n <= 0 || ovr_up) {
        if (!lv_obj_has_flag(s_lbl_recall, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(s_lbl_recall, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char b[160];
    int w = snprintf(b, sizeof b, "Re-call if free - tap to cancel\n");
    for (int i = 0; i < n && w > 0 && w < (int)sizeof b; i++)
        w += snprintf(b + w, sizeof b - (size_t)w, "%s%s %d:%02d", i ? "  " : "",
                      rc[i].call, rc[i].secs_left / 60, rc[i].secs_left % 60);
    if (strcmp(lv_label_get_text(s_lbl_recall), b) != 0) lv_label_set_text(s_lbl_recall, b);
    lv_obj_clear_flag(s_lbl_recall, LV_OBJ_FLAG_HIDDEN);
}

static void t_clock_cb(lv_timer_t *t)
{
    (void)t;
    recall_line_sync();

    /* The conversation ages every second (the AGE column) and gains a row
     * every slot, so 1 Hz is the right cadence - the 500 ms list refresh is
     * for the Stations table and does nothing here. */
    conv_repaint();
    /* The selection can be made from the BROWSER too, so the chip and the two
     * macro buttons are refreshed on the clock rather than only on a tap -
     * the same "one piece of state, both surfaces" rule as cq_parity. */
    js8_tx_bar_sync();

    /* ⭐ THE CQ BUTTON MUST SAY WHAT IT WILL TRANSMIT. Don WB0LQW, 2026-10-28:
     * with an activation running the button read "CQ WB0LQW" while the air
     * carried "CQ POTA WB0LQW". ft8_cq_get_active_text() has always folded the
     * forced modifier in - the label just was not rewritten afterwards. It is
     * refreshed on a preset save and on a Field Day toggle from the filter
     * modal, and an activation starts somewhere else entirely (Settings, on
     * the glass or over the web), so nothing told the button.
     *
     * He also wants it as the reminder that the activation is still running,
     * which is why this follows the LIVE state rather than being hooked to the
     * one modal that starts it.
     *
     * Polled here, not called from settings_set_activation(): that runs on the
     * HTTP task for a web change and must not touch an LVGL object. The guard
     * is two cheap mutex reads; the multi-kilobyte qmx_settings_t that
     * ft8_cq_get_active_text() puts on taskLVGL's ~8 KB stack is only paid on
     * a transition. Field Day is in the guard too - the filter modal is not
     * the only way it is set (webserver.c, config_io.c). */
    {
        static uint8_t s_cq_tag_act = 0xff;
        static uint8_t s_cq_tag_fd  = 0xff;
        /* Presets, selection and identity too: a web save, a config import or
         * a callsign change rewrites the text and nothing else told the
         * button (2026-11-27: it kept "CQ OZ1LAV/P" after the call went back). */
        static uint32_t s_cq_tag_gen = UINT32_MAX;
        uint8_t act = settings_get_activation_type();
        uint8_t fd  = settings_get_field_day_en() ? 1 : 0;
        uint32_t gen = settings_get_cq_label_gen();
        if (act != s_cq_tag_act || fd != s_cq_tag_fd || gen != s_cq_tag_gen) {
            s_cq_tag_act = act;
            s_cq_tag_fd  = fd;
            s_cq_tag_gen = gen;
            ft8_screen_view_refresh_cq_label();
        }
    }

    /* ⭐ SAY WHEN A FREE-TEXT RUN FINISHES. Ryan KK6DZB's complaint was that he
     * "could not tell if it had transmitted my full message yet": the TX line
     * simply vanished when the last frame landed, which reads exactly like a
     * run that died halfway.
     *
     * Watched as an EDGE here rather than announced from js8_ftx.c, because
     * the shared status line is overwritten by the decode loop within a second
     * (measured - see the note there). These two homes persist: a toast, and
     * the sticky web result that a completed QSO uses for the same reason.
     *
     * The total is remembered while the run is up, because js8_ftx zeroes the
     * run the moment it completes and there would be nothing left to count. */
    {
        static bool s_ftx_was_active;
        static int  s_ftx_last_total;
        int sent = 0, total = 0;
        bool now_active = js8_ftx_active(&sent, &total);
        if (now_active) s_ftx_last_total = total;
        if (s_ftx_was_active && !now_active && s_ftx_last_total > 0) {
            char b[48];
            snprintf(b, sizeof(b), "Free text sent - %d frame%s",
                     s_ftx_last_total, s_ftx_last_total == 1 ? "" : "s");
            ui_toast(b);
            web_result_set_sticky("%s", b);
            ESP_LOGI(TAG, "%s", b);
            s_ftx_last_total = 0;
        }
        s_ftx_was_active = now_active;
    }

    // Drain a web CQ request BEFORE the visibility gate below, so it is consumed
    // either way. If the FT8 view is not up there is nothing to run a CQ on, and a
    // request left pending would otherwise fire the moment the operator next
    // switched to FT8 - possibly minutes later, unasked.
    if (s_web_parity_pending != -2) {
        int p = s_web_parity_pending;
        s_web_parity_pending = -2;
        update_parity_btns();
        ESP_LOGI(TAG, "web set CQ parity: %s",
                 p < 0 ? "any" : p == 0 ? "EVEN only" : "ODD only");
    }

    /* ⛔ DRIVE THE FREE-TEXT RUN FROM HERE, on the LVGL task, because
     * ft8_tx_arm() blocks briefly and must never run on the HTTP task - the
     * same deferral every other TX path in this file uses. Cheap when no run
     * is active: one bool. */
    js8_ftx_tick();

    /* The macro buttons, drained on this task because both of them arm the
     * radio. Reuses the Tab5 button callbacks rather than copying what they
     * do - one implementation of "send the report", one of "send the grid",
     * whichever surface pressed it. */
    if (s_web_js8_macro >= 0) {
        int which = s_web_js8_macro;
        s_web_js8_macro = -1;
        if (!js8_mode_now()) {
            web_result_set("Not in JS8 mode");
        } else if (!js8_target_any()) {
            web_result_set("Click a station first");
        } else {
            /* ⛔ REPORT WHAT HAPPENED, not that it was asked for. The arm can
             * still be refused (busy, station aged out of the heard table, no
             * grid set) and the browser operator is the one person who cannot
             * see the radio - so the refusal is the message, verbatim. */
            char msg[80];
            bool ok = (which == 0) ? js8_send_snr(msg, sizeof(msg))
                                   : js8_send_grid(msg, sizeof(msg));
            web_result_set("%s%s", ok ? "" : "Refused: ", msg);
        }
    }

    /* The macro sheet's directives, drained here for the same reason: they
     * arm. The refusal is reported verbatim, because the browser operator is
     * the one person who cannot see the radio. */
    if (s_web_js8_cmd[0]) {
        char cmd[sizeof(s_web_js8_cmd)];
        snprintf(cmd, sizeof(cmd), "%s", s_web_js8_cmd);
        s_web_js8_cmd[0] = '\0';
        if (!js8_mode_now()) {
            web_result_set("Not in JS8 mode");
        } else {
            char msg[96];
            bool ok = js8_send_directive(cmd, msg, sizeof(msg));
            web_result_set("%s%s", ok ? "" : "Refused: ", msg);
        }
    }

    if (s_web_ftx_pending) {
        s_web_ftx_pending = false;
        char err[64];
        if (!js8_ftx_start(s_web_ftx_text, 0, err, sizeof(err))) {
            ESP_LOGW(TAG, "web free text refused: %s", err);
            snprintf(s_web_ftx_result, sizeof(s_web_ftx_result), "%s", err);
        } else {
            snprintf(s_web_ftx_result, sizeof(s_web_ftx_result), "sending");
        }
        s_web_ftx_text[0] = '\0';
    }

    /* The MODE label, repainted on the LVGL task - see
     * ft8_screen_view_refresh_mode_label(). It names a non-Normal JS8 submode,
     * which is the only thing on the screen that can explain why JS8 has
     * stopped decoding. */
    if (s_mode_label_dirty) {
        s_mode_label_dirty = false;
        mode_label_repaint();
    }

    if (s_web_js8_flush_pending) {
        s_web_js8_flush_pending = false;
        js8_chat_clear();
        conv_repaint();
        ESP_LOGI(TAG, "js8 conversation flushed by the browser");
    }

    if (s_web_cq_pending) {
        s_web_cq_pending = false;
        bool ft8_up = s_container && !lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN);
        if (ft8_up) {
            ESP_LOGI(TAG, "web requested CQ start");
            start_cq_run(false);
        } else {
            ESP_LOGW(TAG, "web CQ request ignored - not in FT8 mode");
        }
    }

    // Web reply request: consumed even when FT8 is not up, same reasoning as the
    // CQ flag - a stale TX request firing minutes later, unasked, is the one
    // failure mode this deferral must never have.
    if (s_web_preset_hz) {
        uint32_t hz  = s_web_preset_hz;
        ft8_op_mode_t mode = s_web_preset_mode;
        s_web_preset_hz = 0;                    // consume before acting
        if (hz == 1) {
            // Sentinel: keep the dial where it is. With the radio off or not yet
            // enumerated CAT answers 0, and this used to fall straight through
            // the `if (hz)` below - the request consumed, nothing done, no log
            // line, and an {"ok":true} already sent to the caller. That is the
            // silent-no-op shape CLAUDE.md warns about, and it cost a quarter of
            // an hour of "why is it still FT8?" on a bench with the radio off.
            // The stored FT8 frequency is the right fallback: it is what the FT8
            // screen would have tuned to anyway.
            hz = cat_get_frequency();
            if (!hz) {
                /* T89: this sub-mode's own slot, not one shared with FT8. */
                hz = settings_get_ftx_freq_hz((uint8_t)mode);
                ESP_LOGW(TAG, "API preset: no frequency from the radio - using the stored %lu Hz",
                         (unsigned long)hz);
            }
            // Landing on the right frequency for the protocol asked for. FT4 has
            // its own calling frequencies - 14.080 where FT8 uses 14.074 - and
            // switching protocol while staying put means calling FT4 on the FT8
            // watering hole, which is what "keep the dial where it is" quietly
            // did (operator, 2026-08-26: "ft4 require change in freq??"). The
            // Tab5's own Preset list has always set both together; this makes
            // the API agree with it. A band with no standard frequency for that
            // protocol keeps the current dial rather than jumping bands.
            uint32_t want = calling_freq_for(mode, hz);
            if (want && want != hz) {
                ESP_LOGW(TAG, "API preset: %s calling frequency on this band is %lu Hz",
                         ftx_protocol_name(mode_protocol(mode)), (unsigned long)want);
                hz = want;
            }
        }
        if (hz) {
            ESP_LOGW(TAG, "API: switching to %s on %lu Hz",
                     ftx_protocol_name(mode_protocol(mode)), (unsigned long)hz);
            apply_freq_preset(hz, mode, "api");
        } else {
            ESP_LOGE(TAG, "API preset ignored: no frequency from the radio and none stored");
        }
    }

    if (s_web_override_pending) {
        int what = s_web_override_pending;
        s_web_override_pending = 0;
        bool up = s_container && !lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN);
        char err[64] = "";
        if (!up) {
            web_result_set("Not in FT8 mode");
        } else if (what == 5) {
            /* Pause the next transmission from the browser (Randy N4OPI,
               2026-09-22: "I did not make it clear that I was referring to the
               Web UI... I almost never use the Tab5 interface directly. One of
               the greatest features I see in this app is the remote
               capability."). Same call the Tab5's own Pause button makes, so
               the two cannot drift apart. */
            if (ft8_qso_pause_next_tx(err, sizeof(err)))
                web_result_set("Next transmission paused");
            else
                web_result_set("%s", err[0] ? err : "Cannot pause now");
        } else if (what == 6) {
            /* Skip this exchange (Randy N4OPI, 2026-10-21). Cancel's
             * mechanics, minus the stand-down, plus the grey-list.
             *
             * ⛔ THE ONE LINE THAT MUST NOT BE COPIED FROM CANCEL IS
             * ft8_robot_stand_down(). That line is correct for Cancel - the
             * operator is stopping in order to do something else - and it is
             * precisely why Randy could not pass over a caller without leaving
             * Auto-answer mode. Skip means "not this station, carry on".
             *
             * The burst is stopped the same way Cancel stops it:
             * ft8_tx_disarm() only clears an ARMED request, so
             * ft8_tx_request_abort() is what actually breaks a live
             * symbol-send loop. Skipping while we are mid-transmission has to
             * stop transmitting, or the slot is wasted anyway. */
            ft8_tx_disarm();
            ft8_tx_request_abort();
            char who[FT8_CALL_MAX_LEN] = "";
            if (ft8_qso_skip_exchange(who, sizeof(who), err, sizeof(err))) {
                /* Same as Cancel: the unacknowledged-final watch has to end
                 * with the exchange, or the row stays up re-sending to a
                 * station we have just given up on. */
                ft8_qso_final_watch_clear();
                web_result_set("Skipped %s - still answering", who);
                ESP_LOGI(TAG, "web override: skip %s - auto-answer left ON", who);
            } else {
                web_result_set("%s", err[0] ? err : "Nothing to skip");
            }
        } else if (what == 4) {
            // Cancel: disarm whatever is queued AND end the exchange, which is
            // what the Tab5's tap-on-the-TX-indicator does. Randy's words were
            // "mid-QSO over-ride/cancel button".
            //
            // ⛔ THIS USED TO STOP ONLY AT THE NEXT SLOT BOUNDARY, NOT
            // IMMEDIATELY - Randy again, 2026-09-16, wanting it to work like the
            // Tab5's own tap "in case the operator has turned off the SWR
            // protection and needs to cancel quickly". ft8_tx_disarm() is a
            // no-op while a burst is ACTIVE (see its own comment) - it only
            // clears an ARMED request - so an in-progress transmission ran to
            // the end of the slot regardless of this handler firing. The Tab5's
            // own tap (tx_indicator_tap_cb, above) also calls
            // ft8_tx_request_abort(), which is what actually breaks the live
            // symbol-send loop mid-burst; the web path never did. Added here,
            // same as the Tab5 tap - safe to call whether or not a burst is
            // actually running (it is a plain flag ft8_tx_run() checks between
            // symbols, and is silently ignored if nothing is transmitting).
            ft8_robot_stand_down("you cancelled a transmission");
            ft8_tx_disarm();
            ft8_qso_abort();
            ft8_tx_request_abort();
            // Cancel is also the "or he aborts" half of Don WB0LQW's request:
            // it ends the unacknowledged-final watch as well as the exchange,
            // so the row comes down and the machine stops re-sending. Without
            // this, Cancel would clear the QSO and the row would stay up on
            // the watch that Cancel is supposed to have ended.
            ft8_qso_final_watch_clear();
            ft8_qso_resume_forget_all();    // or a re-call keys again (Randy, 12-03)
            // No confirmation text - operator, 2026-09-05: "do not show
            // anything - just go back to the initial view". Every other
            // override outcome is worth reading (Armed/Busy/refused); Cancel
            // is the one action whose whole point is to stop, immediately,
            // with nothing left to look at afterward.
            web_result_clear();
            ESP_LOGI(TAG, "web override: cancel - TX disarmed, QSO aborted");
        } else if (what == 1 &&
                   ft8_qso_get_state() != FT8_QSO_WAIT_RPT &&
                   ft8_qso_get_state() != FT8_QSO_WAIT_ROGER &&
                   ft8_qso_get_state() != FT8_QSO_WAIT_RR73 &&
                   ft8_qso_final_watch(NULL, 0, NULL, NULL)) {
            /* Re-send, with the exchange already closed, means the FINAL -
             * Don WB0LQW. ft8_qso_override_next() refuses outside the WAIT_*
             * states by design (it works on s_cur_req, which the final's own
             * arming has already cleared), so the two are different sends and
             * the button has to pick between them rather than retry one.
             *
             * ⚠ The state test, not the refusal: falling through on a failed
             * override would also re-send the final after "No current
             * message", which is a different fault with a different cause. */
            if (ft8_qso_final_resend_now(err, sizeof(err))) {
                web_result_set("Re-sending the final");
                ESP_LOGI(TAG, "web override: final re-sent by hand");
            } else {
                web_result_set("%s", err[0] ? err : "Could not re-send");
                ESP_LOGW(TAG, "web final re-send refused: %s", err);
            }
        } else {
            ft8_tx_kind_t k = (what == 2) ? FT8_TX_KIND_ROGER_RPT
                            : (what == 3) ? FT8_TX_KIND_73
                                          : FT8_TX_KIND_REPLY;
            if (ft8_qso_override_next(k, err, sizeof(err))) {
                web_result_set("Override armed");
                ESP_LOGI(TAG, "web override: kind=%d armed", (int)k);
            } else {
                web_result_set("%s", err[0] ? err : "Override refused");
                ESP_LOGW(TAG, "web override refused: %s", err);
            }
        }
    }

    if (s_web_reply_pending) {
        bool ft8_up = s_container && !lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN);
        if (ft8_up) {
            web_reply_drain();
        } else {
            s_web_reply_pending = false;
            s_web_reply_call[0] = '\0';
            /* Clear the queue clock with it. Leaving it set would hand the
             * NEXT pick a start time from minutes ago, so its very first
             * tick would read as already expired. */
            s_web_reply_queued_us = 0;
            web_result_set("Not in FT8 mode");
            ESP_LOGW(TAG, "web reply request ignored - not in FT8 mode");
        }
    }

    if (!s_container || lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN)) return;

    // The sticky QSO timeout clears itself after 20 s. THE ONLY caller: this
    // timer runs every second, so it gives the label's countdown a figure worth
    // printing, and it is the one place where the state is both visible and
    // blocking. It was also called from the decode task's advance() for a
    // browser-only case that cannot actually occur - see the note there.
    //
    // ⛔ BELOW THE VISIBILITY GUARD, with every other call into the engine.
    // Above it, this ran on the panadapter screen 3.5 s after boot and took a
    // mutex the FT8 engine creates lazily and had not created yet - an instant
    // boot loop, caught by the #117 crash record naming the task and the uptime.
    ft8_qso_timeout_expire_check();

    // Respawn watchdog: the FT8 view is visible (we're past the guard above),
    // but a lingering ft8_task from a fast Panadapter<->FT8 toggle can exit
    // on its own well after the toggle handler already decided "one's alive,
    // don't spawn a replacement" (see ft8_self_test()'s comment). Nothing else
    // ever notices that exit, so the view is left showing a stale status
    // forever with no task behind it. Checking here, once a second, closes
    // that gap regardless of the exact timing that caused it.
    //
    // BACKED OFF, because retrying once a second for ever is worse than not
    // retrying at all. Measured 2026-08-27 on a WSPR -> FT8 switch: ft8_task
    // could not get its capture scratch (WSPR still held 11.25 MB and frees on
    // its own next pass), exited, and this fired ~390 times - every one of
    // them failing to even create the task, because FT8's own entry had taken
    // ~34 KB of internal heap it never gave back. Internal free went 38 KB ->
    // 4 KB with a 0 KB largest block, which on this board is also the state
    // that breaks TLS, USB endpoint allocation and the SD mount. A watchdog
    // that degrades the device it is trying to rescue is not a watchdog.
    //
    // So: a few prompt retries for the ordinary lingering-task case this was
    // written for, then every 30 s, and the log line only on a change - the
    // repeat was 390 identical lines burying everything else in the capture.
    if (!ft8_task_is_alive()) {
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);

        if (now >= s_respawn_next_ms) {
            if (s_respawn_tries < RESPAWN_FAST_TRIES) {
                /* INFO, and worded as the routine event it is (#280).
                 *
                 * This fires on MOST FT8 entries and it is not a fault - it is
                 * this watchdog doing the job it was written for. Measured over
                 * 4 entry/exit cycles on 2026-09-01: teardown takes ~10 s (the
                 * decode task finishes its slot, then joins its worker), so
                 * re-entering FT8 inside that window finds the previous task
                 * still alive; ft8_self_test() correctly REFUSES, teardown
                 * completes ~250 ms later, and this picks it up ~1 s after that.
                 *
                 * The same run showed 4 monitor-pool builds for 4 entries, ZERO
                 * "rebuilt with no teardown", zero crashes, and PSRAM figures
                 * that repeated byte-identically every cycle - so there is no
                 * double spawn and no leak behind this line.
                 *
                 * It was ESP_LOGW reading "no ft8_task alive - respawning",
                 * which looks like a fault on every ordinary toggle and buries
                 * the back-off warning below that IS one.
                 *
                 * ⛔ Do NOT "fix" the underlying delay with a grace period here.
                 * CLAUDE.md records two attempts falsified on hardware for
                 * exactly that reasoning: timing changes the odds of a race, not
                 * the race. The ~1 s of delayed start is the price of a
                 * single-spawner design, and it is the right price. */
                ESP_LOGI(TAG, "t_clock_cb: previous FT8 session has finished "
                              "tearing down - starting the new one");
                s_respawn_next_ms = now + RESPAWN_FAST_MS;
            } else {
                if (s_respawn_tries == RESPAWN_FAST_TRIES)
                    ESP_LOGW(TAG, "t_clock_cb: ft8_task still will not start after %d tries"
                                  " - backing off to %d s (int free=%u KB)",
                             s_respawn_tries, RESPAWN_SLOW_MS / 1000,
                             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
                s_respawn_next_ms = now + RESPAWN_SLOW_MS;
            }
            s_respawn_tries++;
            ft8_self_test();
        }
    } else {
        /* Cleared by a task that is actually running, so the NEXT time one
         * dies it gets the prompt retries again rather than inheriting a
         * back-off earned by an unrelated failure. */
        s_respawn_tries = 0;
        s_respawn_next_ms = 0;
    }

    if (s_lbl_counts) {
        char last[12] = "--";
        const int lp = ft8_screen_get_last_period();
        if (lp >= 0) snprintf(last, sizeof last, "%d", lp);
        /* No "(90 s)" here: the pane is 288 px and there is no room for a
         * second line above the RR73 row. The web UI shows the age. */
        lv_label_set_text_fmt(s_lbl_counts, "Last cycle: %s   In list: %d",
                              last, s_list_count);
    }

    if (s_lbl_count) {
        // FT4's 7.5 s period isn't a whole number of seconds, so derive the
        // countdown from the millisecond remainder (same math as the fast bar
        // in t_slotbar_cb) rather than naively truncating period_ms/1000 -
        // that would lose the half-second and drift the displayed number off
        // the true grid over time. Rounded up to the nearest second for
        // display. Parity is on the active protocol's grid (see t_slotbar_cb).
        struct timeval tv_now;
        gettimeofday(&tv_now, NULL);
        int period_ms = ft8_op_mode_slot_ms();
        int64_t now_ms = (int64_t)tv_now.tv_sec * 1000 + tv_now.tv_usec / 1000;
        int remain_ms = period_ms - (int)(now_ms % period_ms);
        int remain = (remain_ms + 999) / 1000;
        if (remain < 0) remain = 0;          // clamp: bounds the snprintf width below
        if (remain > 15) remain = 15;
        bool is_even = ((now_ms / period_ms) % 2) == 0;
        char b[16];
        snprintf(b, sizeof(b), "%s  %d s", is_even ? "EVEN" : "ODD", remain);
        lv_label_set_text(s_lbl_count, b);
        // Steel blue for EVEN, warm orange for ODD - neither conflicts with the
        // TX-armed amber (0xFFA040) or any other colour already in this view.
        lv_color_t slot_color = is_even ? lv_color_hex(UI_COLOR_PRIMARY_BORDER) : lv_color_hex(0xE09040);
        lv_obj_set_style_text_color(s_lbl_count, slot_color, 0);
        // The bar's value AND colour are owned by t_slotbar_cb (fast tick) so
        // it glides smoothly and can show TX-red without this 1 Hz tick fighting it.
    }
    /* #302: the SAME grouped form as the top bar and the preset list.
       This used to print "14.074 MHz", where the dot is a decimal point
       and so is correct in either convention - which meant it did not
       change when the operator picked the other one, and sat next to a
       top bar that had. Consistency across the screen is the point of
       the setting, so it follows the style like everything else.
       Every 1 Hz, which also counts down the band-hop line. */
    preset_button_paint(cat_get_frequency());

    // ADIF-log/Pileup dual-purpose button: swap label + colour to make an
    // active pileup impossible to miss. adif_or_pileup_btn_cb() re-checks the
    // count itself at tap time, so this is purely cosmetic - it can never
    // cause a tap to open the wrong modal.
    if (s_btn_adif) {
        static bool s_was_pileup = false;
        bool has_pileup = ft8_pileup_count() > 0;
        lv_obj_t *lbl = lv_obj_get_child(s_btn_adif, 0);
        if (lbl) lv_label_set_text(lbl, has_pileup ? "Pileup" : "ADIF-log");
        lv_obj_set_style_bg_color(s_btn_adif,
            lv_color_hex(has_pileup ? UI_COLOR_PRIMARY : 0x163d5e), 0);
        // When the button first flips to "Pileup", teach the (otherwise
        // hidden) hold-for-log gesture once, so the ADIF log never feels lost.
        if (has_pileup && !s_was_pileup)
            ui_toast("Pileup active - hold this button for the ADIF log");
        s_was_pileup = has_pileup;
    }

    // TX tone button. Always shows a number: the session's live tone while a CQ
    // or QSO is running (valid between bursts too, unlike ft8_tx_get_tone_hz),
    // otherwise the stored preference - which is what the next CQ will use, or
    // scan outward from when hold is off. A permanently-populated control, so
    // "where am I transmitting" is answerable before pressing anything.
    //
    // Hold shows as an amber border (the picker's own "your tone" colour): with
    // hold on the number is a promise, with it off it's a starting point, and
    // that difference is worth seeing without opening the picker.
    if (s_btn_tx_tone && s_lbl_tx_tone) {
        int tone = ft8_qso_get_tx_tone_hz();
        if (tone <= 0) tone = ft8_tx_get_tone_hz();
        if (tone <= 0) tone = ft8_tx_get_tone_pref_hz();
        char tb[24];
        snprintf(tb, sizeof(tb), "TX %d Hz", tone);
        lv_label_set_text(s_lbl_tx_tone, tb);
        lv_obj_set_style_border_color(s_btn_tx_tone,
            lv_color_hex(ft8_tx_get_tone_hold() ? FT8_TONE_COL_PICK : UI_COLOR_PRIMARY), 0);
    }

    // Same cadence and the same underlying occupancy the button's number came
    // from, so the strip and the button can never show different pictures.
    // Reached only when the FT8 view is visible (guard at the top of this
    // callback), so the panadapter never pays for the occupancy snapshot.
    mini_paint();

    // Status / TX / QSO indicator — always visible.
    // Priority: ACTIVE (red) > ARMED (amber) > QSO state (cyan) > ft8_status (dim white).
    if (s_lbl_tx) {
        char tx_text[32];
        int  secs_until = 0;
        ft8_tx_state_t tx_st = ft8_tx_get_status(tx_text, sizeof(tx_text), &secs_until);
        ft8_qso_state_t qso_st = ft8_qso_get_state();
        // Re-armed for the next contact the moment this one stops being DONE,
        // so every completed QSO announces itself exactly once.
        if (qso_st != FT8_QSO_DONE)    s_web_done_said    = false;
        // A held QSO is logged or dropped up to a minute after DONE, often
        // while the next contact runs. Its outcome is a record the browser
        // must see once, so it goes to the sticky result on the edge.
        {
            static uint32_t s_hold_seq_seen;
            char hold_txt[64];
            uint32_t seq = ft8_qso_hold_event(hold_txt, sizeof(hold_txt));
            if (seq != s_hold_seq_seen) {
                s_hold_seq_seen = seq;
                if (hold_txt[0]) web_result_set_sticky("%s", hold_txt);
            }
        }
        if (qso_st != FT8_QSO_TIMEOUT) s_web_timeout_said = false;
        char b[128];

        // Live PWR/SWR cyan line is shown ONLY while ACTIVE; hide by default so
        // it vanishes the instant TX ends (QSO finish or cancel), by request.
        if (s_lbl_tx_pswr) lv_obj_add_flag(s_lbl_tx_pswr, LV_OBJ_FLAG_HIDDEN);

        // Clash: GRADED, and suppressed on screen mid-exchange (Gyula HA3HZ,
        // 2026-08-28). He reported both halves of the same fault: *"The freq busy
        // with red is also present when the other station is on the other side of
        // the earth and I can see his signal e.g. with -32"*, and then *"I jumped
        // to the red message and changed the frequency, while I shouldn't have
        // because the partner didn't see my signal and the QSO was broken."*
        //
        // Two separate problems, and the second is the one that cost him a
        // contact. During an exchange the tone is LOCKED to the partner by design
        // - relocate_cq_tone_if_clashing() only ever moves a CQ between cycles -
        // so a warning shown then cannot be acted on correctly. Showing an
        // alarm at the one moment when obeying it is wrong is a UI fault whatever
        // the detection says, so the SCREEN goes quiet in those states.
        //
        // ⛔ The LOG does not. #201 exists because "FREQ BUSY" was screen-only
        // and Roy KI0ER's 29 minutes of diagnostic log never contained the
        // string, so his report could not be investigated at all. Suppressing
        // the display must not re-create that: raw_lvl is logged unconditionally.
        const ft8_clash_t raw_lvl = (tx_st != FT8_TX_IDLE) ? ft8_tx_clash_level()
                                                           : FT8_CLASH_NONE;
        const bool in_exchange = (qso_st == FT8_QSO_WAIT_RPT  ||
                                  qso_st == FT8_QSO_WAIT_ROGER ||
                                  qso_st == FT8_QSO_WAIT_RR73 ||
                                  qso_st == FT8_QSO_WAIT_DONE);
        const ft8_clash_t clash_lvl = in_exchange ? FT8_CLASH_NONE : raw_lvl;
        bool clash = (clash_lvl != FT8_CLASH_NONE);

        // ⛔ LOG THE CLASH. "⚠ FREQ BUSY" was a screen-only state: Roy KI0ER
        // photographed it and sent 29 minutes of diagnostic log in which the
        // string does not appear once, so the report could not be investigated
        // from the log at all. A warning the operator can see and the log cannot
        // is a warning nobody can diagnose remotely.
        //
        // Change-detected because this timer runs at 1 Hz and the state persists
        // for a whole burst. Carries the occupancy picture with it, since the
        // question is always "busy according to what?" - n_stations == 0 means
        // the map is empty and the warning is about nothing.
        {
            static int s_clash_logged = -1;
            int now_lvl = (int)raw_lvl * 2 + (in_exchange ? 1 : 0);
            if (now_lvl != s_clash_logged) {
                s_clash_logged = now_lvl;
                int n_slots = 0, n_stations = 0;
                (void)ft8_tx_get_tone_occupancy(&n_slots, &n_stations);
                ESP_LOGI(TAG, "TX clash %s: tone=%d Hz, occupancy %d/%d slots busy "
                              "from %d station(s)%s",
                         raw_lvl == FT8_CLASH_STRONG ? "DETECTED (strong)"
                       : raw_lvl == FT8_CLASH_WEAK   ? "DETECTED (weak)"
                                                     : "cleared",
                         ft8_qso_get_tx_tone_hz(), n_slots, 52, n_stations,
                         (raw_lvl != FT8_CLASH_NONE && in_exchange)
                             ? " - not shown: mid-exchange, the tone is locked to the partner"
                             : "");
            }
        }

        // CQ auto-stop progress (Don WB0LQW): "call 2 of 4" while a limited
        // CQ run is armed/on-air, "call 2" when unlimited. The engine counts
        // COMPLETED bursts, so the one armed/on-air right now is (sent+1).
        char cq_line[24] = "";
        int  cq_sent = ft8_qso_get_cq_calls_sent();
        if (cq_sent >= 0 && tx_st != FT8_TX_IDLE) {
            SETTINGS_ON_HEAP(cqs);
            settings_load_all(cqs);
            if (cqs->cq_max_calls > 0)
                snprintf(cq_line, sizeof(cq_line), "\ncall %d of %d", cq_sent + 1, cqs->cq_max_calls);
            else
                snprintf(cq_line, sizeof(cq_line), "\ncall %d", cq_sent + 1);
        }

        // SWR protection latched - a fault line, above everything else. The
        // transmitter is refusing to key until the operator clears this, so it
        // has to say so plainly rather than looking like an idle status.
        float trip_swr = 0.0f;
        if (ft8_tx_swr_tripped(&trip_swr)) {
            snprintf(b, sizeof(b),
                     LV_SYMBOL_WARNING " SWR %.1f:1\nTX STOPPED\nCheck antenna\nTAP TO CLEAR",
                     (double)trip_swr);
            lv_label_set_text(s_lbl_tx, b);
            lv_obj_set_style_text_color(s_lbl_tx, lv_palette_main(LV_PALETTE_RED), 0);
        } else if (tx_st == FT8_TX_ACTIVE) {
            // Red: transmitting right now (tap to abort). Each logical chunk
            // gets its own explicit line - "TAP TO ABORT" is always the last
            // line on its own, never sharing a line (and so never an
            // auto-wrap break) with the message text above it. The message
            // itself is still free to wrap across multiple lines if it's too
            // long for the label width - only the boundary BETWEEN chunks is
            // fixed, not the wrapping within a chunk.
            // The audio tone is deliberately NOT repeated here: the "TX <n> Hz"
            // chip on the "Active: N" row above shows it at all times and is
            // also the control that moves it, so a copy on this line was pure
            // duplication - and it cost a whole line on a label that already
            // changes several times per slot, making the wrap harder to read.
            if (clash)
                snprintf(b, sizeof(b), "Transmitting:\n%s%s\nTAP TO ABORT\n" LV_SYMBOL_WARNING " FREQ BUSY", tx_text, cq_line);
            else
                snprintf(b, sizeof(b), "Transmitting:\n%s%s\nTAP TO ABORT", tx_text, cq_line);
            lv_label_set_text(s_lbl_tx, b);
            lv_obj_set_style_text_color(s_lbl_tx, lv_palette_main(LV_PALETTE_RED), 0);

            // Live PWR/SWR on a separate cyan label below. Populated by
            // ft8_tx.c's mid-burst async query (~2 s into the burst); before
            // that it carries the previous burst's reading, or nothing on the
            // very first burst. Aligned under s_lbl_tx each tick so it follows
            // the (variable-height) TRANSMITTING text.
            float pw = -1.0f, sw = -1.0f;
            (void)ft8_tx_get_last_power_swr(&pw, &sw);
            if (s_lbl_tx_pswr && pw >= 0.0f && sw >= 0.0f) {
                char pswr[40];
                snprintf(pswr, sizeof(pswr), "PWR %.1fW  SWR %.2f", (double)pw, (double)sw);
                lv_label_set_text(s_lbl_tx_pswr, pswr);
                lv_obj_align_to(s_lbl_tx_pswr, s_lbl_tx, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 4);
                lv_obj_clear_flag(s_lbl_tx_pswr, LV_OBJ_FLAG_HIDDEN);
            }

        } else if (tx_st == FT8_TX_ARMED) {
            // Amber (no clash) or red-orange (clash): burst scheduled (tap to cancel)
            // Parity of the slot we're about to fire on, for display only.
            // Computed with the same ms-precision/period-aware math as the
            // engine's own firing decision (ft8_tx.c) - the old whole-second
            // "/15" here had the same FT4 truncation bug as the parity check
            // that used to make CQ fire in TX-TX-RX-RX pairs instead of
            // alternating every slot, just for this cosmetic word instead of
            // the actual TX decision.
            struct timeval tv_armed;
            gettimeofday(&tv_armed, NULL);
            int64_t fire_ms = (int64_t)tv_armed.tv_sec * 1000 + tv_armed.tv_usec / 1000
                             + (int64_t)secs_until * 1000;
            bool tx_even = ((fire_ms / ft8_op_mode_slot_ms()) % 2) == 0;
            // Same one-chunk-per-line rule as the ACTIVE branch above -
            // "TAP TO CANCEL" is always its own trailing line. The tone is not
            // repeated here either (the "TX <n> Hz" chip owns it) - and this is
            // the state where it's still changeable, so the chip is where the
            // operator should be looking anyway.
            if (clash)
                snprintf(b, sizeof(b), "TX armed:\n%s%s\n%s slot, ~%ds\nTAP TO CANCEL\n" LV_SYMBOL_WARNING " FREQ BUSY%s",
                         tx_text, cq_line, tx_even ? "EVEN" : "ODD", secs_until,
                         (clash_lvl == FT8_CLASH_WEAK) ? " (weak)" : "");
            else
                snprintf(b, sizeof(b), "TX armed:\n%s%s\n%s slot, ~%ds\nTAP TO CANCEL",
                         tx_text, cq_line, tx_even ? "EVEN" : "ODD", secs_until);
            lv_label_set_text(s_lbl_tx, b);
            // Graded rather than binary: a loud neighbour still gets the
            // red-orange, a faint one stays close to the normal armed amber so
            // it reads as information instead of an instruction.
            lv_obj_set_style_text_color(s_lbl_tx,
                (clash_lvl == FT8_CLASH_STRONG) ? lv_color_hex(0xFF4010)
              : (clash_lvl == FT8_CLASH_WEAK)   ? lv_color_hex(0xFFC060)
                                                : lv_color_hex(0xFFA040), 0);

        } else if (qso_st == FT8_QSO_DONE) {
            // Bright green: QSO complete
            char target[FT8_CALL_MAX_LEN];
            ft8_qso_get_target(target, sizeof(target));
            // Tell the browser ONCE, on the edge. DONE is transient - the
            // machine returns to IDLE and takes the message with it, which is
            // fine on the Tab5 (you are sitting in front of it) and useless
            // from another room. The sticky copy survives that transition
            // because it is a record, not a mirror of the state.
            //
            // A QSO with no report from the partner is NOT complete in the log
            // sense: it is held for their report and may never be logged
            // (ft8_rcvd_hold.h). Say that, in amber, instead of "complete".
            bool held = ft8_qso_done_log_held();
            if (!s_web_done_said) {
                s_web_done_said = true;
                if (held) web_result_set_sticky("%s  QSO done - waiting for their report to log", target);
                else      web_result_set_sticky("%s  QSO complete", target);
            }
            if (held) snprintf(b, sizeof(b), "QSO %s: done\nno report yet - log held", target);
            else      snprintf(b, sizeof(b), "QSO %s: complete!", target);
            lv_label_set_text(s_lbl_tx, b);
            lv_obj_set_style_text_color(s_lbl_tx, held ? lv_color_hex(0xFFC060)
                                                       : lv_palette_main(LV_PALETTE_GREEN), 0);

        } else if (qso_st == FT8_QSO_TIMEOUT) {
            // Orange-red: QSO timed out. Tapping clears it - and so does time.
            //
            // ⭐ IT COUNTS ITSELF OUT (operator, 2026-09-02: "needs to disappear
            // automatically after 20sec if not cleared by tapping - it blocks
            // new processes"). The state is not IDLE, so while it stands the
            // automatic pickers start nothing - a notice that stops the station
            // working is worse than one nobody reads. The seconds are SHOWN
            // rather than left to surprise: a label that vanishes on its own
            // with no warning reads like a fault.
            char target[FT8_CALL_MAX_LEN];
            ft8_qso_get_target(target, sizeof(target));
            int left = ft8_qso_timeout_secs_left();
            if (left >= 0)
                snprintf(b, sizeof(b), "QSO %s: timeout\nTAP TO CLEAR  (%d s)",
                         target, left);
            else
                snprintf(b, sizeof(b), "QSO %s: timeout\nTAP TO CLEAR", target);
            lv_label_set_text(s_lbl_tx, b);
            lv_obj_set_style_text_color(s_lbl_tx, lv_color_hex(0xFF6020), 0);

            // Randy N4OPI, 2026-09-16: wants a browser watching from another
            // room to keep seeing the timeout, "like the 'QSO Completed'
            // notification behaviour" - which already solves exactly this via
            // web_r (see web_result_set_sticky's own comment above: the state
            // machine is not the right owner of a message that stands until
            // the operator reacts, because the same "it blocks new processes"
            // problem THAT quoted comment names is why this sticky state
            // auto-clears after 20s in the first place). Same treatment,
            // reported once per timeout the same way DONE is reported once
            // per QSO, right above.
            if (!s_web_timeout_said) {
                s_web_timeout_said = true;
                web_result_set_sticky("%s  QSO timeout", target);
            }

        } else if (qso_st == FT8_QSO_CQ || qso_st == FT8_QSO_WAIT_RPT ||
                   qso_st == FT8_QSO_WAIT_ROGER || qso_st == FT8_QSO_WAIT_RR73) {
            // A QSO/CQ session is alive but nothing is armed. Transient
            // between re-arms, but PERSISTENT in two cases: the busy-station
            // hold (partner working someone else - TX deliberately disarmed)
            // and the CQ auto-stop's final listening slot. Roy KI0ER (v1.3.4):
            // the hold used to render as plain dim status with no tap action,
            // locking the operator into the wait with no way to opt out and
            // pounce elsewhere. Same amber as ARMED: a committed session you
            // can still back out of.
            char status[96];
            ft8_status_get(status, sizeof(status));
            snprintf(b, sizeof(b), "%s\nTAP TO CANCEL", status[0] ? status : "QSO waiting");
            lv_label_set_text(s_lbl_tx, b);
            lv_obj_set_style_text_color(s_lbl_tx, lv_color_hex(0xFFA040), 0);

        } else {
            // Not transmitting and no QSO state to show: plain ft8_status
            // passthrough (RX state, decode count, etc.). The TX power/SWR is
            // shown ONLY on the live TRANSMITTING line above and is gone the
            // moment TX ends (QSO finish or cancel) - no lingering "Last TX"
            // readout, by request.
            char status[96];
            ft8_status_get(status, sizeof(status));

            lv_label_set_text(s_lbl_tx, status[0] ? status : "Idle");
            lv_obj_set_style_text_color(s_lbl_tx, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
        }
        lv_obj_clear_flag(s_lbl_tx, LV_OBJ_FLAG_HIDDEN);

        // Show manual override buttons only during active QSO exchange.
        if (s_btn_override_resend) {
            bool show = (qso_st == FT8_QSO_WAIT_RPT ||
                         qso_st == FT8_QSO_WAIT_ROGER ||
                         qso_st == FT8_QSO_WAIT_RR73);
            /* ⭐ AND WHILE THE FINAL IS STILL UNACKNOWLEDGED - Don WB0LQW's
             * request, applied on the Tab5 as well as in the browser. Both
             * surfaces hid this row on the same three-state test, so his
             * report was one defect in two places
             * ([[feedback_sweep_the_class_not_what_i_noticed]]); fixing only
             * the browser would have brought it back from the glass.
             *
             * ⚠ ONLY "Again" during the watch. RR73 and 73 go through
             * ft8_qso_override_next(), which refuses outside the WAIT_*
             * states - two buttons that look live and answer "No active QSO
             * exchange" are worse than two that are not there. */
            char     fw_call[FT8_CALL_MAX_LEN] = {0};
            bool     final_watch = !show &&
                                   ft8_qso_final_watch(fw_call, sizeof(fw_call), NULL, NULL);
            if (show) {
                // Update "Re-send" label to show what will actually be re-sent
                // e.g. "Re-send\nJO45" in WAIT_RPT, "Re-send\n-07" in WAIT_ROGER
                if (s_lbl_resend) {
                    char extra[16] = {0};
                    ft8_qso_get_cur_extra(extra, sizeof(extra));
                    // Font and width are set once at build time and must NOT be
                    // changed here - that is what shrank the other three
                    // buttons. See the button row's comment.
                    if (extra[0]) lv_label_set_text_fmt(s_lbl_resend, "Again\n%s", extra);
                    else          lv_label_set_text(s_lbl_resend, "Again");
                    lv_obj_center(s_lbl_resend);
                }
                lv_obj_clear_flag(s_btn_override_resend, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(s_btn_override_rr73,   LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(s_btn_override_73,      LV_OBJ_FLAG_HIDDEN);
            } else if (final_watch) {
                /* The contact is sent and logged; what is left is getting it
                 * acknowledged. The label says WHAT would go out again, the
                 * same way it does mid-exchange - the tracked final's own
                 * third field, so "Again RR73" and "Again 73" cannot be
                 * confused for each other. */
                if (s_lbl_resend) {
                    char extra[16] = {0};
                    ft8_qso_final_extra(extra, sizeof(extra));
                    if (extra[0]) lv_label_set_text_fmt(s_lbl_resend, "Again\n%s", extra);
                    else          lv_label_set_text(s_lbl_resend, "Again");
                    lv_obj_center(s_lbl_resend);
                }
                lv_obj_clear_flag(s_btn_override_resend, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(s_btn_override_rr73, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(s_btn_override_73,   LV_OBJ_FLAG_HIDDEN);
            } else {
                // Reset to the bare label so a stale report from the previous
                // exchange is not shown on the next open. Deliberately does NOT
                // touch the font: setting it to 24 here was how the old
                // too-wide label came back after every hide.
                if (s_lbl_resend) {
                    lv_label_set_text(s_lbl_resend, "Again");
                    lv_obj_center(s_lbl_resend);
                }
                lv_obj_add_flag(s_btn_override_resend, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(s_btn_override_rr73,   LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(s_btn_override_73,      LV_OBJ_FLAG_HIDDEN);
            }

            /* Pause has a WIDER condition than the other three, which is why it
             * is not in the block above: Re-send/RR73/73 only mean something
             * once there is a partner, but skipping one transmission to listen
             * is just as useful while calling CQ - and that is where Randy
             * N4OPI looked for it first. Matches
             * ft8_qso_pause_next_tx()'s own guard. */
            if (s_btn_override_pause) {
                if (show || qso_st == FT8_QSO_CQ)
                    lv_obj_clear_flag(s_btn_override_pause, LV_OBJ_FLAG_HIDDEN);
                else
                    lv_obj_add_flag(s_btn_override_pause, LV_OBJ_FLAG_HIDDEN);

                /* The WORD changes, not just the colour.
                 *
                 * A pause is invisible by nature - it is the ABSENCE of a
                 * transmission a slot or two later - so the button is the only
                 * confirmation before the skipped slot arrives. Colour alone was
                 * not enough: dark gold against bright gold on a 76 px button is
                 * easy to miss, and the operator could not tell when it had gone
                 * back to normal either.
                 *
                 * Text also goes BLACK while armed. White on that yellow was
                 * unreadable - it is a light background, and the label is the
                 * thing that has to be legible precisely when it matters. */
                const bool pause_armed = ft8_qso_pause_pending();
                lv_obj_set_style_bg_color(s_btn_override_pause,
                                          lv_color_hex(pause_armed ? 0xffc02a : 0x8b6914), 0);
                if (s_lbl_pause) {
                    /* ⭐ TRANSPORT ICONS (operator, 2026-09-22: "why don't we
                     * use the Play/Pause icons we all know from recorders and
                     * players?"). They say what the NEXT press does, which is
                     * the convention every player already taught everyone:
                     *   not paused -> a PAUSE glyph, pressing it pauses
                     *   paused     -> a PLAY glyph, pressing it resumes
                     * The word stays alongside because this button also has to
                     * read as a state, not only as an action - a pause is the
                     * ABSENCE of a transmission a slot later, so the button is
                     * the only confirmation before the skipped slot arrives. */
                    /* ⭐ ICON ONLY, AND BIG (operator, 2026-09-22: "should
                     * ONLY have the play/pause icon - no text - and enlarge the
                     * icon so it is very visible"). The glyph says what the
                     * NEXT press does, the convention every player already
                     * taught everyone:
                     *   not paused -> PAUSE glyph, pressing it pauses
                     *   paused     -> PLAY glyph on bright gold, it resumes
                     * ⚠ This is the ONE button in the row with a different font
                     * - deliberate, asked for, and not to be "made consistent"
                     * with its three neighbours later. Shrinking the other
                     * three to match one button has already been a mistake on
                     * this row once (the Re-send -13 episode, 2026-09-21). */
                    lv_label_set_text(s_lbl_pause, pause_armed
                                      ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
                    lv_obj_set_style_text_color(s_lbl_pause,
                                                lv_color_hex(pause_armed ? 0x000000 : 0xffffff), 0);
                }
            }
        }
    }

    // Rebuild the decode list every second so stations that have gone stale
    // (not re-decoded within FT8_ROW_STALE_SEC) leave the view even when the
    // band is quiet and no fresh decode is triggering a refresh on its own.
    s_refresh_pending = true;
}

// Repaint the mini occupancy strip. Called once a second from t_clock_cb.
//
// Only cells whose colour CLASS changed are touched: an lv_obj_set_style call
// invalidates the object, and 52 unconditional invalidations per second in the
// pane that shares core 0 with the decode pipeline is a cost worth not paying
// for a picture that changes at most once per slot.
enum { MINI_C_NONE = 0, MINI_C_UNKNOWN, MINI_C_FREE, MINI_C_BUSY, MINI_C_MINE, MINI_C_PARTNER };

static void mini_paint(void)
{
    if (!s_mini_strip || s_mini_n_slots <= 0) return;

    int n_slots = 0, n_stations = 0;
    uint64_t occ_e = 0, occ_o = 0;
    ft8_tx_get_tone_occupancy_split(&occ_e, &occ_o, &n_slots, &n_stations);
    if (n_slots > s_mini_n_slots) n_slots = s_mini_n_slots;

    // Our own tone: live value while running, otherwise the preference - the
    // same expression the TX tone button shows, so button and strip agree.
    int mine = ft8_qso_get_tx_tone_hz();
    if (mine <= 0) mine = ft8_tx_get_tone_hz();
    if (mine <= 0) mine = ft8_tx_get_tone_pref_hz();
    int mine_slot = (mine > 0)
        ? (mine - FT8_TX_TONE_MIN_HZ) / FT8_TX_TONE_STEP_HZ : -1;

    int partner_hz = 0, partner_slot = -1;
    if (ft8_qso_get_priority_freq(&partner_hz) && partner_hz > 0)
        partner_slot = (partner_hz - FT8_TX_TONE_MIN_HZ) / FT8_TX_TONE_STEP_HZ;

    // Which ROW carries our white marker: our TX window when it is knowable,
    // both rows when it is not (nothing armed, TXCQ ANY) - the tone is the same
    // either way, only the window is undecided. The partner, when there is one,
    // transmits in the OPPOSITE window to ours by construction.
    bool our_even = false;
    bool parity_known = ft8_tx_get_parity_lock(&our_even);

    // A window we did not LISTEN to has no picture, and must not be painted as
    // though every tone in it were free - which is what happened while
    // transmitting, since our own window decodes nothing and every cell fell
    // through to FREE. Roy KI0ER: "it turns the strip all green", and green is
    // the one reading that will send you onto an occupied frequency.
    //
    // Stale = we have not received that window for STALE_WINDOWS of its own
    // occurrences. A given parity comes round every SECOND slot, hence the x2:
    // with FT8's 15 s slots this is 2 x 30 s = 60 s. One missed or aborted
    // capture therefore does not flicker the strip, while a run of transmit
    // cycles greys it within about four slots - close to the "about 3 cycles"
    // Roy KI0ER described it going stale after.
    //
    // Grey is his own preferred option, and it matches the not-heard-yet state
    // at FT8 start rather than inventing a third colour for "probably still
    // true".
    const int STALE_WINDOWS = 2;
    int64_t now_utc = (int64_t)time(NULL);
    int slot_s = ft8_op_mode_slot_ms() / 1000;
    if (slot_s <= 0) slot_s = 15;

    for (int row = 0; row < 2; row++) {
        bool row_even        = (row == 0);
        lv_obj_t **cells     = row_even ? s_mini_cells_e : s_mini_cells_o;
        uint8_t   *prev      = row_even ? s_mini_prev_e  : s_mini_prev_o;
        uint64_t   occ       = row_even ? occ_e : occ_o;
        bool mine_here    = !parity_known || (row_even == our_even);
        bool partner_here = parity_known && (row_even != our_even) && partner_slot >= 0;

        int64_t last_rx = ft8_last_rx_utc_for_parity(row_even);
        bool row_stale  = (last_rx <= 0) ||
                          ((now_utc - last_rx) > (int64_t)STALE_WINDOWS * slot_s * 2);

        // "No RX while TX'ing" note: only when THIS row is the window we are
        // actually using (parity locked AND it matches, not the "could be
        // either" case mine_here also covers) and a QSO or TX is genuinely
        // running - never at FT8 start or on a dead band, where row_stale is
        // true for an unrelated reason (Don WB0LQW asked what the grey meant).
        bool our_tx_window = parity_known && (row_even == our_even);
        bool qso_or_tx_active = (ft8_qso_get_state() != FT8_QSO_IDLE) ||
                                (ft8_tx_get_status(NULL, 0, NULL) != FT8_TX_IDLE);
        bool show_tx_note = row_stale && our_tx_window && qso_or_tx_active &&
                             n_stations > 0;
        lv_obj_t *notebox = row_even ? s_mini_note_e : s_mini_note_o;
        bool     *shown   = row_even ? &s_mini_note_shown_e : &s_mini_note_shown_o;
        if (notebox && show_tx_note != *shown) {
            if (show_tx_note) lv_obj_clear_flag(notebox, LV_OBJ_FLAG_HIDDEN);
            else              lv_obj_add_flag(notebox, LV_OBJ_FLAG_HIDDEN);
            *shown = show_tx_note;
        }

        for (int i = 0; i < n_slots; i++) {
            if (!cells[i]) continue;
            uint8_t cls;
            uint32_t col;
            if (mine_here && i == mine_slot)         { cls = MINI_C_MINE;    col = FT8_TONE_COL_PICK; }
            else if (partner_here && i == partner_slot) { cls = MINI_C_PARTNER; col = FT8_TONE_COL_PARTNER; }
            else if (n_stations == 0 || row_stale)   { cls = MINI_C_UNKNOWN; col = FT8_TONE_COL_UNKNOWN; }
            else if ((occ >> i) & 1ULL)              { cls = MINI_C_BUSY;    col = FT8_TONE_COL_BUSY; }
            else                                     { cls = MINI_C_FREE;    col = FT8_TONE_COL_FREE; }
            if (cls == prev[i]) continue;
            prev[i] = cls;
            lv_obj_set_style_bg_color(cells[i], lv_color_hex(col), 0);
        }
    }
}

// Sync the parity button's label and fill to the ft8_cq_parity setting. The two locked
// choices keep the colours they had as separate buttons (steel blue EVEN, warm
// orange ODD - the same pair the slot countdown and the per-row E/O indicator
// use), and "any" is the neutral dim grey, so the fill alone says which of the
// three is in force.
static void update_parity_btns(void)
{
    if (!s_btn_parity || !s_lbl_parity) return;
    const int p = settings_get_ft8_cq_parity();
    lv_label_set_text(s_lbl_parity,
        p == 0 ? "TXCQ EVEN" : p == 1 ? "TXCQ ODD" : "TXCQ ANY");
    lv_obj_set_style_bg_color(s_btn_parity,
        p == 0 ? lv_color_hex(UI_COLOR_PRIMARY_BORDER)   // steel blue = EVEN
      : p == 1 ? lv_color_hex(0xE09040)                  // warm orange = ODD
                         : lv_color_hex(0x303044), 0);             // dim grey = any
}

/* Set the TXCQ period from the Tab5 (button or hop picker): save, repaint. */
static void cq_parity_apply(int p)
{
    settings_set_ft8_cq_parity(p);
    update_parity_btns();
    ESP_LOGI(TAG, "CQ parity pref: %s",
             p < 0 ? "any" : p == 0 ? "EVEN only" : "ODD only");
}

static void parity_btn_cb(lv_event_t *e)
{
    (void)e;
    // ANY -> EVEN -> ODD -> ANY. Deliberately in that order so the neutral
    // state is one tap away from either lock, and three taps always return
    // to where you started.
    int p = settings_get_ft8_cq_parity();
    cq_parity_apply((p < 0) ? 0 : (p == 0) ? 1 : -1);
}

// v0.12.0: "Call CQ" - auto-selects the nearest clear 50-Hz audio slot to
// 1500 Hz (scanning the current heard-station table via ft8_find_clear_tone_hz),
// then opens the same confirmation modal a reply uses. parity/last_utc are
// irrelevant for CQ (fires on the very next slot boundary).
// Forward declaration — defined later in this file

static void filter_btn_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Filter button tapped");
    ft8_filter_modal_show();  // opens the exclude-prefix + future filters modal
}

/* ⭐ The JS8 composer. JS8 free-text transmit worked for a whole release with
 * no way to reach it but POST /api/cmd - "how can users be happy for an api?"
 * This is the button. JS8 only: js8_tabs_apply() hides it in FT8 and FT4,
 * where there is no free text to send. */
/* ⭐ THE TYPE BOX DECIDES WHERE YOU TYPE - T14.
 *
 * With a physical keyboard the field is typed into IN PLACE: the panel was
 * sized for the on-screen keyboard staying down, and neither a BLE nor the
 * snap-on keyboard raises it.
 *
 * Without one the on-screen keyboard would be 280 px over the bottom 45% of
 * the screen - covering this very field at y 554 - so the tap opens the MODAL
 * composer instead, which sits at y 70..410 clear of it. That is why the modal
 * survived T14 rather than being deleted with its button.
 *
 * ⛔ ASKED PER TAP, NEVER CACHED. A keyboard can be clicked on or walk out
 * of range between one message and the next, and ui_phys_kbd_active() reads
 * both links live. Caching it at build time would have been wrong on the
 * second message.
 *
 * ⛔ CLICKED, NOT FOCUSED. LVGL sends FOCUSED only when an object GAINS
 * focus, so tapping the same field twice in a row sends one event - the same
 * trap ui_osk_show()'s own comment records against six modals. */
static void type_ta_cb(lv_event_t *e)
{
    (void)e;
    if (ui_phys_kbd_active()) return;   /* type here; the field has focus */
    if (s_type_ta) lv_obj_clear_state(s_type_ta, LV_STATE_FOCUSED);
    js8_text_modal_show();
}

/* Send what is in the type box. Same entry point the modal uses, so there is
 * one encode-and-arm path and not two. */
static void type_send_cb(lv_event_t *e)
{
    (void)e;
    if (!s_type_ta) return;
    const char *txt = lv_textarea_get_text(s_type_ta);
    if (!txt || !txt[0]) return;
    ft8_screen_view_request_freetext(txt);
    ESP_LOGI(TAG, "free text queued from the type box (%d chars)", (int)strlen(txt));
    lv_textarea_set_text(s_type_ta, "");
}

/* The on-screen keyboard's tick, for the no-physical-keyboard case where the
 * modal is not in play but a BLE keyboard arrived mid-entry. */
static void type_ta_ready_cb(lv_event_t *e)
{
    (void)e;
    type_send_cb(NULL);
}

static void tx_tone_btn_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "TX tone chip tapped");
    ft8_tone_modal_show();
}

static void override_resend_cb(lv_event_t *e)
{
    (void)e;
    char err[64];
    /* Outside an exchange this button is only visible while a final is
     * unacknowledged (see the visibility block), and there it re-sends THAT
     * - Don WB0LQW. Same split as the browser's Re-send, decided on the state
     * rather than on an override refusal. */
    ft8_qso_state_t st = ft8_qso_get_state();
    if (st != FT8_QSO_WAIT_RPT && st != FT8_QSO_WAIT_ROGER &&
        st != FT8_QSO_WAIT_RR73 && ft8_qso_final_watch(NULL, 0, NULL, NULL)) {
        if (!ft8_qso_final_resend_now(err, sizeof(err))) {
            ft8_status_set("%s", err);
            ESP_LOGW(TAG, "final re-send failed: %s", err);
        }
        return;
    }
    if (!ft8_qso_override_next(FT8_TX_KIND_REPLY, err, sizeof(err)))
        ESP_LOGW(TAG, "Re-send override failed: %s", err);
}

static void override_rr73_cb(lv_event_t *e)
{
    (void)e;
    char err[64];
    if (!ft8_qso_override_next(FT8_TX_KIND_ROGER_RPT, err, sizeof(err)))
        ESP_LOGW(TAG, "RR73 override failed: %s", err);
}

static void override_73_cb(lv_event_t *e)
{
    (void)e;
    char err[64];
    if (!ft8_qso_override_next(FT8_TX_KIND_73, err, sizeof(err)))
        ESP_LOGW(TAG, "73 override failed: %s", err);
}

static void override_pause_cb(lv_event_t *e)
{
    (void)e;
    char err[64];
    if (!ft8_qso_pause_next_tx(err, sizeof(err))) {
        // Put the reason where the operator is already looking. A button that
        // refuses silently is indistinguishable from one that does nothing,
        // which is how this feature was first reported.
        ft8_status_set("%s", err);
        ESP_LOGW(TAG, "Pause override failed: %s", err);
    }
}

// Start a fresh CQ run. Shared by the Call CQ button and the web interface's
// restart button, so the two can never drift apart - notably over the TX-hold tone
// choice and the EVEN/ODD parity selection, which live in this file.
//
// `interactive` is false for the web path: it must not pop the identity modal on a
// screen nobody is looking at. It reports through the log instead.
static void start_cq_run(bool interactive)
{
    ft8_tx_request_t req;
    char err[64];
    // TX hold on -> exactly the tone the chip is showing. Off -> the nearest
    // clear 50 Hz slot to it, which with the default preference is the nearest
    // clear slot to 1500 Hz, i.e. unchanged behaviour.
    int cq_freq_hz = ft8_tx_pick_tone_hz();

    // Transmit the user's selected CQ preset (defaults to "CQ <call> <grid>").
    char cq_text[28];
    ft8_cq_get_active_text(cq_text, sizeof(cq_text));
    if (ft8_tx_build_request_text(cq_text, cq_freq_hz, &req, err, sizeof(err))) {
        /* While hopping with the CQ split on, ft8_qso_start_cq() overrides
         * this with the split's period (ft8_hop_cq_plan). */
        const int cq_par = settings_get_ft8_cq_parity();
        if (cq_par >= 0) {
            req.use_parity     = true;
            req.want_even_slot = (cq_par == 0);
        }
        char qso_err[64];
        if (!ft8_qso_start_cq(&req, qso_err, sizeof(qso_err))) {
            ESP_LOGW(TAG, "CQ start failed: %s", qso_err);
            if (interactive && (strstr(qso_err, "callsign") || strstr(qso_err, "Set your")))
                identity_config_modal_show();
            else if (!interactive)
                ui_toast(qso_err);
        }
    } else {
        ESP_LOGW(TAG, "build_request(CQ '%s') failed: %s", cq_text, err);
        // Show what actually went wrong. This branch used to pop the identity
        // modal for ANY encode failure, which told Don WB0LQW to fix a callsign
        // that was perfectly fine while the real fault was in the message - and
        // sent him looking in the wrong place for a day. Only offer the identity
        // editor when the error is genuinely about identity.
        if (strstr(err, "callsign") || strstr(err, "Set your") || strstr(err, "grid")) {
            if (interactive) identity_config_modal_show();
            else             ui_toast("Set your callsign and grid first");
        } else {
            ui_toast(err);
        }
    }
}

// Web-interface request to (re)start CQ - Dennis WN4FLA asked for it so a timed-out
// CQ run can be restarted without walking back to the Tab5.
//
// Only sets a flag: this is called on the HTTP server task, while ft8_qso_start_cq()
// belongs to the LVGL task (see CLAUDE.md's QSO state-machine call sites). The 1 Hz
// clock timer drains it. Same deferral pattern as the CAT poll task's pending
// writes, and a second of latency is nothing against a 15 s slot. The flag itself is
// declared up beside t_clock_cb, which consumes it.
void ft8_screen_view_request_cq(void)
{
    s_web_cq_pending = true;
}

/* The browser's Flush - same effect as the Tab5 tab bar's own, and no
 * confirmation for the same reason: js8_chat is a DISPLAY store, the QSOs are
 * in ADIF. See the note on tab_flush_cb(). */
void ft8_screen_view_request_js8_flush(void)
{
    s_web_js8_flush_pending = true;
}

/* JS8 free text from the browser. Only records the request - the 1 Hz LVGL
 * timer starts it, because js8_ftx_start() encodes and arms, and neither
 * belongs on the HTTP task. */
void ft8_screen_view_request_freetext(const char *text)
{
    if (!text) return;
    snprintf(s_web_ftx_text, sizeof(s_web_ftx_text), "%s", text);
    s_web_ftx_result[0] = '\0';
    s_web_ftx_pending = true;
}

void ft8_screen_view_request_js8_macro(int which)
{
    if (which != 0 && which != 1) return;
    s_web_js8_macro = which;
}

/* ⛔ ONLY RECORDS IT. js8_send_directive() arms, and arming must not happen
 * on the HTTP task - the same deferral every other TX path in this file uses.
 * The command is NOT validated here: js8_cmd_from_text() is the authority on
 * what is sendable, and a second opinion on this task would be a copy of its
 * table. An unknown word comes back as a refusal from the encoder, which is
 * the message the browser should show anyway. */
void ft8_screen_view_request_js8_directive(const char *cmd_text)
{
    if (!cmd_text || !cmd_text[0]) return;
    snprintf(s_web_js8_cmd, sizeof(s_web_js8_cmd), "%s", cmd_text);
}

/* What became of it, for /api/status. "" until the timer has acted. */
void ft8_screen_view_freetext_result(char *out, size_t out_len)
{
    if (!out || !out_len) return;
    snprintf(out, out_len, "%s", s_web_ftx_result);
}

// -1 = any, 0 = EVEN only, 1 = ODD only. Applied by the 1 Hz timer so the Tab5
// button and the browser can never disagree - there is one piece of state, not
// a copy per surface.
void ft8_screen_view_set_cq_parity(int parity)
{
    int p = (parity == 0 || parity == 1) ? parity : -1;
    settings_set_ft8_cq_parity(p);
    s_web_parity_pending = p;
}

int ft8_screen_view_get_cq_parity(void) { return settings_get_ft8_cq_parity(); }

static void cq_btn_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Call CQ tapped");
    start_cq_run(true);
}

// Long-press "Call CQ" -> open the CQ preset editor.
static void cq_btn_long_press_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Call CQ long-pressed -> CQ preset editor");
    ft8_cq_modal_show();
}

// Dual-purpose button: shows "ADIF-log" normally, swaps to "Pileup" whenever
// ft8_pileup_count() > 0 (see t_clock_cb's 1 Hz label/colour refresh below) -
// dispatches by the SAME check at tap time rather than trusting the label
// text, so a pileup that clears in the instant between the last refresh and
// this tap still opens the right one.
static void adif_or_pileup_btn_cb(lv_event_t *e)
{
    (void)e;
    if (ft8_pileup_count() > 0) {
        ESP_LOGI(TAG, "Pileup/ADIF-log button short-tapped -> pileup viewer");
        ft8_pileup_modal_show();
    } else {
        ESP_LOGI(TAG, "Pileup/ADIF-log button short-tapped -> ADIF log viewer");
        adif_view_modal_show();
    }
}

// Long-press ALWAYS opens the ADIF log, even while the button is showing
// "Pileup". Without this a non-empty pile-up hid the on-device log entirely
// (Roy KI0ER: "kept seeing Pileup, could not get back to ADIF-log") - the
// short-press dispatches to whatever is timely, the hold is the guaranteed
// path to the log.
static void adif_long_press_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Pileup/ADIF-log button long-pressed -> ADIF log viewer (always)");
    adif_view_modal_show();
}

// Update the Call CQ button label to show the currently-selected CQ message.
// Public so the preset modal can call it after a save.
/* #302: relabel the Preset button after the frequency punctuation changes.
   The label is otherwise only rewritten on the 1 Hz tick and on a preset
   change, so without this the operator sees the top bar switch and this
   button lag behind until something else happens. */
void ft8_screen_view_refresh_preset(void)
{
    preset_button_paint(cat_get_frequency());
}

/* THE ONE WRITER of the Preset button. There were three copies of the
 * "Preset: %s" line (the 1 Hz tick, this refresh, apply_freq_preset); band
 * hopping changes what the button says, and three copies would have shown
 * two different buttons depending on which wrote last.
 *
 * Not hopping: "Preset: 14.074.000", one line, as before.
 * Hopping (two or more of the radio's bands ticked): the band name replaces
 * "Preset:", like the WSPR page's dial button, and a second, smaller line
 * says where it goes next or why it is not hopping now. */
static band_hop_btns_t s_hop_btns;

static void hop_hold_cb(lv_event_t *e)
{
    (void)e;
    ft8_hop_state_t hs;
    ft8_hop_get_state(&hs);
    ft8_hop_set_hold(!hs.held);
    preset_button_paint(cat_get_frequency());
}

static void hop_next_cb(lv_event_t *e)
{
    (void)e;
    ft8_hop_request_next();
    preset_button_paint(cat_get_frequency());
}

/* The list's height with the strip taken off while it shows. JS8 lays its own
 * panes out in js8_tabs_apply() and never hops. */
static int hop_strip_px(void)
{
    return (s_hop_btns.hold && !lv_obj_has_flag(s_hop_btns.hold, LV_OBJ_FLAG_HIDDEN))
           ? BAND_HOP_STRIP_H : 0;
}

static void preset_button_paint(uint32_t hz)
{
    if (!s_btn_freq || !hz) return;
    lv_obj_t *lbl = lv_obj_get_child(s_btn_freq, 0);
    if (!lbl) return;

    ft8_hop_state_t hs;
    ft8_hop_get_state(&hs);

    const ft8_op_mode_t om = ft8_op_mode_get();
    const bool js8 = om != FT8_OP_MODE_FT8 && om != FT8_OP_MODE_FT4;
    if (band_hop_btns_paint(&s_hop_btns, hs.hopping && !js8, hs.held, hs.next_pending)
        && s_list && !js8)
        lv_obj_set_height(s_list, MID_H - 30 - hop_strip_px());

    char fs[20], b[48];
    format_freq_hz(hz, g_freq_style, fs, sizeof(fs));

    static int s_painted_hop = -1;   /* layout last applied: -1 unset, 0 one line, 1 two */
    const int want = hs.hopping ? 1 : 0;
    if (want != s_painted_hop) {
        s_painted_hop = want;
        lv_obj_set_style_pad_ver(s_btn_freq, want ? 3 : 8, 0);
        lv_obj_set_style_text_font(lbl, want ? &lv_font_montserrat_24 : &lv_font_montserrat_28, 0);
        if (want) lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, 0);
        else      lv_obj_center(lbl);
        if (s_lbl_hop_line) {
            if (want) lv_obj_clear_flag(s_lbl_hop_line, LV_OBJ_FLAG_HIDDEN);
            else      lv_obj_add_flag(s_lbl_hop_line, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (!hs.hopping) {
        snprintf(b, sizeof(b), "Preset: %s", fs);
        lv_label_set_text(lbl, b);
        return;
    }
    char bn[6];
    band_label(hz, bn, sizeof bn);
    snprintf(b, sizeof(b), "%s  %s", bn[0] ? bn : "--", fs);
    lv_label_set_text(lbl, b);

    if (!s_lbl_hop_line) return;
    char h[64];
    lv_color_t c;
    if (hs.blocked) {
        snprintf(h, sizeof h, "Hop paused: %s", hs.blocked);
        c = lv_color_hex(0xFFA040);                 /* amber: the TX-armed colour family */
    } else if (hs.next_pending && hs.next_band[0]) {
        snprintf(h, sizeof h, "Hop: to %sm at next slot", hs.next_band);
        c = lv_color_hex(0xA0E0A0);
    } else if (hs.held) {
        snprintf(h, sizeof h, "Hop held on this band");
        c = lv_color_hex(0xFFA040);
    } else if (hs.next_band[0] && hs.secs_to_hop >= 0) {
        if (hs.cq_period >= 0 && ft8_qso_get_state() == FT8_QSO_CQ)
            snprintf(h, sizeof h, "Next %sm in %d:%02d, CQ %s"   /* 272 px at 18 pt: kept short */, hs.next_band,
                     hs.secs_to_hop / 60, hs.secs_to_hop % 60,
                     hs.cq_period == 0 ? "EVEN" : "ODD");
        else
            snprintf(h, sizeof h, "Hop: next %sm in %d:%02d", hs.next_band,
                     hs.secs_to_hop / 60, hs.secs_to_hop % 60);
        c = lv_color_hex(0xA0E0A0);                 /* the drawer's section green */
    } else {
        snprintf(h, sizeof h, "Hop: %s", hs.bands);
        c = lv_color_hex(0xA0E0A0);
    }
    lv_label_set_text(s_lbl_hop_line, h);
    lv_obj_set_style_text_color(s_lbl_hop_line, c, 0);
}

void ft8_screen_view_refresh_cq_label(void)
{
    if (!s_cq_lbl) return;
    char txt[28];
    ft8_cq_get_active_text(txt, sizeof(txt));
    lv_label_set_text(s_cq_lbl, txt);
}

// v0.12.0: tap the TX state indicator to back out - cancels an ARMED
// request before it fires, or asks an in-flight ACTIVE burst to wind down
// early (clean TA0;/RX; tail; radio never left keyed up). No-op if IDLE
// (the label is hidden then anyway, so this shouldn't normally fire).
static void tx_indicator_tap_cb(lv_event_t *e)
{
    (void)e;
    char text[32];
    ft8_tx_state_t  tx_st  = ft8_tx_get_status(text, sizeof(text), NULL);
    ft8_qso_state_t qso_st = ft8_qso_get_state();

    // SWR protection outranks everything: while latched no TX can be armed at
    // all, so every other branch below is unreachable anyway. Clearing it also
    // ends whatever session was interrupted - the QSO cannot be resumed into a
    // known-bad antenna, and the operator has just been told to go check it.
    if (ft8_tx_swr_tripped(NULL)) {
        ESP_LOGI(TAG, "SWR trip indicator tapped - clearing latch");
        ft8_tx_clear_swr_trip();
        ft8_qso_abort();
        return;
    }

    // Cancelling a transmission STOPS THE AUTOMATICS TOO. The operator is
    // cancelling in order to do something else - check an antenna, change a
    // tuner, close the station down - and auto-answer re-arming a cycle later is
    // exactly the thing they were preventing. Roy KI0ER is caught by this
    // repeatedly: "It would be bad if I halted a TX to check my antenna, and
    // detached it, and the QMX started transmitting."
    //
    // Being surprised by the radio NOT transmitting is recoverable in one tap.
    // Being surprised by it transmitting is not.
    if (tx_st == FT8_TX_ACTIVE) {
        ESP_LOGI(TAG, "TX indicator tapped ACTIVE — requesting abort");
        ft8_robot_stand_down("you cancelled a transmission");
        ft8_qso_abort();          // also aborts the auto-pounce QSO if one is running
        ft8_qso_resume_forget_all();
        ft8_tx_request_abort();
    } else if (tx_st == FT8_TX_ARMED) {
        ESP_LOGI(TAG, "TX indicator tapped ARMED — disarming");
        ft8_robot_stand_down("you cancelled a transmission");
        ft8_qso_abort();
        ft8_qso_resume_forget_all();
        ft8_tx_disarm();
    } else if (qso_st == FT8_QSO_TIMEOUT) {
        ESP_LOGI(TAG, "QSO timeout indicator tapped — clearing");
        ft8_qso_abort();          // resets to IDLE
    } else if (qso_st == FT8_QSO_CQ || qso_st == FT8_QSO_WAIT_RPT ||
               qso_st == FT8_QSO_WAIT_ROGER || qso_st == FT8_QSO_WAIT_RR73) {
        // TX idle but a session is alive - the busy-station hold (Roy KI0ER:
        // this used to be an inescapable wait) or the CQ auto-stop's final
        // listening slot. Abort frees the operator to pounce elsewhere; a
        // mid-exchange abort is resumable (resume_record_save in abort).
        // WAIT_DONE is deliberately NOT here: the final has already fired and
        // the machine is about to log the completed QSO - an abort in that
        // window would throw the log entry away.
        ESP_LOGI(TAG, "QSO indicator tapped while TX idle — aborting session");
        ft8_qso_abort();
    } else if (ft8_qso_final_watch(NULL, 0, NULL, NULL)) {
        /* Nothing is armed and no session is alive, but a finished contact is
         * still waiting to be acknowledged and this row is up because of it
         * (Don WB0LQW). A tap here is "that one is over" - it is the Tab5's
         * half of the browser Cancel, and it stops the machine's own re-sends
         * as well as taking the row down. The QSO is already logged; nothing
         * is thrown away. */
        ESP_LOGI(TAG, "TX indicator tapped while waiting for an acknowledgement — dropping the watch");
        ft8_qso_final_watch_clear();
    }
}

// ---- FT8 frequency preset popup -----------------------------------------
// Tapping the dial-frequency label opens a dropdown of conventional FT8 dial
// frequencies for each band the QMX supports (from cat_get_band_list()).
typedef struct {
    const char *band;     // matches cat_band_entry_t.name, e.g. "40"
    uint32_t    freq_hz;  // conventional FT8 dial frequency
} ft8_band_freq_t;

static const ft8_band_freq_t FT8_BAND_FREQS[] = {
    { "160", 1840000  },
    { "80",  3573000  },
    { "60",  5357000  },
    { "40",  7074000  },
    { "30",  10136000 },
    { "20",  14074000 },
    { "17",  18100000 },
    { "15",  21074000 },
    { "12",  24915000 },
    { "10",  28074000 },
    { "6",   50313000 },
};
#define N_FT8_BAND_FREQS (sizeof(FT8_BAND_FREQS) / sizeof(FT8_BAND_FREQS[0]))

// Conventional FT4 dial frequencies (USB). FT4 shares the QMX's USB/DiGi data
// mode with FT8 (only the slot timing/protocol differ), so picking one of
// these sets the dial + flips the Tab5 to FT4 but sends NO CAT mode change.
// 160 m and 60 m have no standard FT4 frequency and are omitted. Note 40 m is
// 7047.5 kHz - the value is exact; only the "MHz.kkk" preset label rounds it.
// Wrapped in FT4_MODE_DISABLED (ft8_test.h) along with its only use site
// below - kept, not deleted, pending a final decision on FT4's fate.
#if !FT4_MODE_DISABLED
static const ft8_band_freq_t FT4_BAND_FREQS[] = {
    { "80",  3575000  },
    { "40",  7047500  },
    { "30",  10140000 },
    { "20",  14080000 },
    { "17",  18104000 },
    { "15",  21140000 },
    { "12",  24919000 },
    { "10",  28180000 },
    { "6",   50318000 },
};
#define N_FT4_BAND_FREQS (sizeof(FT4_BAND_FREQS) / sizeof(FT4_BAND_FREQS[0]))
#endif

/* JS8Call's own default dial frequencies (USB), JS8Call 2.3.1. Same radio data
 * mode as FT8 and FT4, so picking one sends no CAT mode change either.
 *
 * ⚠ TWO OF THESE ARE ALSO FT4 FREQUENCIES: 17 m 18.104 and 6 m 50.318 are
 * shared exactly. That breaks the rule the browser's preset control relied on -
 * "work out the mode from the frequency chosen, they share none" - so the mode
 * is now sent explicitly instead of inferred. Nothing may go back to inferring
 * it from the dial. */
static const ft8_band_freq_t JS8_BAND_FREQS[] = {
    { "160", 1842000  },
    { "80",  3578000  },
    { "40",  7078000  },
    { "30",  10130000 },
    { "20",  14078000 },
    { "17",  18104000 },
    { "15",  21078000 },
    { "12",  24922000 },
    { "10",  28078000 },
    { "6",   50318000 },
};
#define N_JS8_BAND_FREQS (sizeof(JS8_BAND_FREQS) / sizeof(JS8_BAND_FREQS[0]))

/* One table per sub-mode, asked for by sub-mode. Replaces the `bool ft4` that
 * ran through this file: a bool cannot hold three modes, and every place it was
 * read put JS8 on the FT8 branch. */
static const ft8_band_freq_t *band_freqs_for(ft8_op_mode_t mode, int *out_n)
{
    switch (mode) {
#if !FT4_MODE_DISABLED
    case FT8_OP_MODE_FT4: *out_n = (int)N_FT4_BAND_FREQS; return FT4_BAND_FREQS;
#endif
    case FT8_OP_MODE_JS8: *out_n = (int)N_JS8_BAND_FREQS; return JS8_BAND_FREQS;
    default:              *out_n = (int)N_FT8_BAND_FREQS; return FT8_BAND_FREQS;
    }
}

/* One accessor over both tables, so the web dropdown is built from the very
 * numbers the Tab5 tunes to. ft8_preset_t is layout-identical to
 * ft8_band_freq_t on purpose - the cast keeps the tables where they are and
 * avoids a second list to forget to update. */
_Static_assert(sizeof(ft8_preset_t) == sizeof(ft8_band_freq_t) &&
               offsetof(ft8_preset_t, band)    == offsetof(ft8_band_freq_t, band) &&
               offsetof(ft8_preset_t, freq_hz) == offsetof(ft8_band_freq_t, freq_hz),
               "ft8_preset_t must stay layout-identical to ft8_band_freq_t - the "
               "accessor below casts between them so the web and the Tab5 read ONE table");

const ft8_preset_t *ft8_preset_list(ft8_op_mode_t mode, int *out_count)
{
    /* One table, chosen by sub-mode - band_freqs_for() is the same selector the
     * Tab5's own columns use, so the browser and the glass cannot disagree.
     *
     * ⚠ THIS FUNCTION USED TO SELECT WITH ITS OWN #if AND GOT IT WRONG:
     * `#ifndef FT4_MODE_DISABLED` instead of `#if !`. The symbol is DEFINED AS 0
     * when FT4 is enabled, so the FT4 branch was compiled out of every build and
     * /api/status?presets=1 served the FT8 frequencies under "ft4_presets". It
     * was invisible on the Tab5, whose picker reads the tables directly, and
     * showed up only in the browser - and it broke mode switching there too,
     * because the page then decided FT8 vs FT4 from which list the frequency
     * was in and always got FT4 (Randy N4OPI: "only frequency change - window
     * stay on mode FT4 both places").
     *
     * ⛔ The page no longer infers the mode from the frequency at all - JS8
     * shares 17 m 18.104 and 6 m 50.318 with FT4 - so that inference must not
     * come back. The mode travels with the request. */
    int n = 0;
    const ft8_band_freq_t *t = band_freqs_for(mode, &n);
    if (out_count) *out_count = n;
    return (const ft8_preset_t *)t;
}

// FT4_ACCENT_HEX / JS8_ACCENT_HEX moved to ft8_screen_view.h on 2026-10-24:
// the left drawer's MODE buttons in ui.c must be the SAME colour as this
// page, and a second copy of the number in another file is the drift this
// project keeps paying for. The reasoning went with them.
/* The accent is a MARKER colour - a tab border, a mode word on black - and at
 * full saturation it is wrong as a 288x60 fill: white text on it is hard to
 * read and it is the loudest thing on the screen. Same hue, saturation 52%
 * instead of 75%, which puts white text at about 5.7:1 - the same contrast the
 * green Call CQ button above it already has. The accent stays on the border,
 * so the button is still recognisably the JS8 colour. */
#define JS8_BTN_HEX    0x8A4FA3

// The accent and the label for a sub-mode, in ONE place each. The colour and
// the text used to be written as a ternary at every site, which is how a third
// mode ends up looking like FT8 in some of them.
static uint32_t mode_accent_hex(ft8_op_mode_t mode)
{
    switch (mode) {
    case FT8_OP_MODE_FT4: return FT4_ACCENT_HEX;
    case FT8_OP_MODE_JS8: return JS8_ACCENT_HEX;
    default:              return UI_COLOR_ACCENT_GOLD;
    }
}

/* ⛔ IN JS8 THIS LABEL ALWAYS NAMES THE SPEED, Normal included. The submode
 * is a different physical layer - slot period, symbol rate, tone spacing, sync
 * arrays - so a station on Turbo decodes NOTHING from the Normal stations
 * everyone else runs, and it is persisted in NVS, so it survives a reboot and
 * a power cycle. This label said "MODE: JS8" whatever was set.
 *
 * Ryan KK6DZB, 2026-10-14, after the webUI submode picker shipped: "I could
 * hear activity but no more decodes... Rebooted tab5 and qmx. STILL NO MORE
 * DECODES... FT8 still works." He had also asked, in the same message, where
 * the speed control was on the Tab5 - so he had no way to see what was set or
 * to put it back.
 *
 * ⚠ THE FIRST CUT SHOWED THE SPEED ONLY WHEN IT WAS NOT NORMAL, which still
 * leaves an operator unable to confirm the speed is right - absence of a word
 * is not a reading. The operator asked for it on every submode.
 *
 * ⭐ WIDTHS ARE MEASURED, from lv_font_montserrat_48.c's own adv_w table
 * against the 288 px of left-pane content (LEFT_W 320 less 2x16 padding):
 *
 *     MODE: JS8   267.1 px      JS8 TURBO   275.9 px
 *     MODE: FT8   271.4 px      JS8 SLOW    251.0 px
 *     JS8 NORM    258.3 px      JS8 FAST    221.9 px
 *     JS8 NORMAL  321.9 px  <-- DOES NOT FIT, hence NORM
 *
 * ⛔ An earlier version of this comment claimed the submode text is "never
 * longer than MODE: JS8". It is not: JS8 TURBO is 9 px wider. Both fit, so
 * nothing broke, but the claim was a guess and this table is not.
 *
 * ftx_protocol_label(), not ftx_protocol_name(): the latter must keep saying
 * plain "JS8" because it is the ADIF mode and the PSK Reporter mode. See the
 * note on both in ft8/constants.c. */
static const char *mode_label(ft8_op_mode_t mode)
{
    static char buf[24];
    switch (mode) {
    case FT8_OP_MODE_FT4: return "MODE: FT4";
    case FT8_OP_MODE_JS8: {
        const ftx_protocol_t p = ft8_op_mode_protocol_for(mode);
        snprintf(buf, sizeof buf, "JS8 %s",
                 p == FTX_PROTOCOL_JS8_FAST  ? "FAST"  :
                 p == FTX_PROTOCOL_JS8_TURBO ? "TURBO" :
                 p == FTX_PROTOCOL_JS8_SLOW  ? "SLOW"  : "NORM");
        return buf;
    }
    default:              return "MODE: FT8";
    }
}

/* Re-read the mode label. The submode is settable from the drawer AND from
 * /api/cmd, neither of which goes through the preset path that used to be the
 * only thing that repainted this label.
 *
 * ⛔ THE API CALLER IS THE HTTP TASK, SO THIS ONLY RAISES A FLAG. LVGL is
 * not thread-safe and every other web-initiated screen change in this file
 * defers the same way - s_web_cq_pending, s_web_ftx_pending. The repaint
 * happens in the 1 Hz tick below. */
/* ⭐ THE MODE LABEL IS THE SUBMODE CONTROL, in JS8 only.
 *
 * Ryan KK6DZB asked where the speed setting was on the Tab5 in the same
 * message that reported JS8 decoding nothing. It was in the settings drawer
 * and nowhere else, and he never found it.
 *
 * It goes on the label rather than in the JS8 tab row because the tab row is
 * FULL: Conversation 8..200, Flush 208..400, Stations 408..600, the target
 * chip 608..744, SNR 752..844, GRID 852..944 of RIGHT_W = 960. Nothing there
 * could be shrunk without making the three tabs narrower than their text.
 *
 * The label is also the right place on its own merits: it is what NAMES the
 * submode ("JS8 TURBO"), so the thing that tells an operator something is set
 * is the thing they tap to change it.
 *
 * ⛔ THE TAP CANNOT LAND ON THE LABEL ITSELF. ui_init()'s top-bar hit
 * zones are direct children of the screen spanning its full 200 px top, and
 * s_lbl_mode sits at screen y 68..120 inside s_container - LVGL hit-tests a
 * parent's direct children in reverse creation order, so those zones win over
 * the whole s_container branch however it is foregrounded internally. The
 * real target is s_lbl_mode_hit below, a screen-level sibling, exactly the
 * arrangement s_btn_freq_hit already uses for the frequency button. */
static lv_obj_t *s_lbl_mode_hit = NULL;   /* screen-level click target */
static lv_obj_t *s_submode_popup = NULL;

static void submode_popup_close(void)
{
    if (s_submode_popup) { lv_obj_del(s_submode_popup); s_submode_popup = NULL; }
}

static void submode_overlay_cb(lv_event_t *e) { (void)e; submode_popup_close(); }

static void submode_pick_cb(lv_event_t *e)
{
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);
    submode_popup_close();

    /* The refusal rule and the value list are js8_submode_set()'s - see
     * js8_submode.h. A control that silently did nothing would read as
     * broken, so the reason is shown. */
    const char *why = NULL;
    if (!js8_submode_set(js8_submode_value(idx), &why))
        ui_toast(why ? why : "JS8 submode not changed");
}

static void submode_popup_open(lv_event_t *e)
{
    (void)e;
    if (ft8_op_mode_get() != FT8_OP_MODE_JS8) return;   /* JS8 only */
    submode_popup_close();

    const int n = js8_submode_count();
    const int btn_h = 64, panel_w = 300;

    lv_obj_t *ov = lv_obj_create(lv_layer_top());
    lv_obj_set_size(ov, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(ov, 0, 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ov, 0, 0);
    lv_obj_clear_flag(ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ov, submode_overlay_cb, LV_EVENT_CLICKED, NULL);
    s_submode_popup = ov;

    lv_obj_t *panel = lv_obj_create(ov);
    lv_obj_set_size(panel, panel_w, n * btn_h + 4);
    lv_obj_set_pos(panel, 16, MID_Y + 60);
    lv_obj_set_style_pad_all(panel, 0, 0);
    lv_obj_set_style_pad_row(panel, 0, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(JS8_ACCENT_HEX), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 8, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    const int cur = js8_submode_index_of(settings_get_js8_submode());
    for (int i = 0; i < n; i++) {
        lv_obj_t *btn = lv_btn_create(panel);
        lv_obj_set_size(btn, panel_w - 4, btn_h - 2);
        lv_obj_set_pos(btn, 0, i * btn_h);
        lv_obj_set_style_radius(btn, 0, 0);
        lv_obj_set_style_border_width(btn, 0, 0);
        /* The one in force is filled, the rest are flat - the same way this
         * screen marks a selected tab. */
        lv_obj_set_style_bg_color(btn,
            lv_color_hex(i == cur ? JS8_ACCENT_HEX : UI_COLOR_SURFACE), 0);
        lv_obj_add_event_cb(btn, submode_pick_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
        lv_obj_t *l = lv_label_create(btn);
        lv_label_set_text(l, js8_submode_label(i));
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l,
            lv_color_hex(i == cur ? 0x000000 : 0xFFFFFF), 0);
        lv_obj_center(l);
    }
}

static void mode_label_repaint(void)        /* LVGL task only */
{
    if (!s_lbl_mode) return;
    const ft8_op_mode_t now = ft8_op_mode_get();
    lv_label_set_text(s_lbl_mode, mode_label(now));
    lv_obj_set_style_text_color(s_lbl_mode,
                                lv_color_hex(mode_accent_hex(now)), 0);

    /* The label is only a control in JS8, so the hit target follows the mode
     * as well as the screen. It is foregrounded every time it is shown, for
     * the same reason s_btn_freq_hit is: it has to out-rank the top-bar hit
     * zones, which are created after this object. A submode popup left open
     * when the mode changes under it would offer to set a submode that no
     * longer applies. */
    if (s_lbl_mode_hit) {
        if (s_active && now == FT8_OP_MODE_JS8) {
            lv_obj_clear_flag(s_lbl_mode_hit, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_lbl_mode_hit);
        } else {
            lv_obj_add_flag(s_lbl_mode_hit, LV_OBJ_FLAG_HIDDEN);
            submode_popup_close();
        }
    }
}

void ft8_screen_view_refresh_mode_label(void)
{
    s_mode_label_dirty = true;
}

static lv_obj_t *s_ft8_freq_popup = NULL;

static void preset_rows_reset(void);

static void ft8_freq_popup_close(void)
{
    /* ⛔ CLEAR THE ROW REGISTRY FIRST. It holds pointers into the popup, and
     * the gesture handler hit-tests them by coordinate - a stale entry after
     * the objects are deleted is a use-after-free on the next press. */
    preset_rows_reset();
    if (s_ft8_freq_popup) { lv_obj_delete(s_ft8_freq_popup); s_ft8_freq_popup = NULL; }
}

// Apply a tapped preset: retune the radio, set the FT8/FT4 sub-mode, and
// update the two on-screen labels. FT4 and FT8 use the SAME radio data mode
// (USB/DiGi), so this never sends a CAT mode change - only the Tab5-side
// op-mode flag and the "MODE:" label move. (The 7.5 s FT4 slot engine is a
// pending follow-up; for now FT4 retunes + relabels but still decodes/TXes on
// FT8 timing - see ft8_op_mode_set() and the TODO in ft8_test.c.)
// `src` names the caller in the log, and it is not decoration (#269, Markus
// DL8MBY). His diag log showed the Tab5 retuning his radio back to the previous
// band 11.5 s after he changed it, and the write could be pinned to THIS
// function - it is the only path that retunes, clears the decode list and
// persists the frequency together - but not to which of its three call sites,
// so the next question could not be answered from the log he had already sent.
static void apply_freq_preset(uint32_t freq_hz, ft8_op_mode_t mode, const char *src)
{
    ESP_LOGW(TAG, "freq preset: %lu Hz %s (from %s)",
             (unsigned long)freq_hz, ftx_protocol_name(mode_protocol(mode)), src ? src : "?");
    ft8_freq_popup_close();

    /* Did this preset actually move anything? Read BEFORE the retune below.
     *
     * Compared against the RADIO rather than a stored copy on purpose:
     * settings_load_all() puts a multi-kilobyte qmx_settings_t on the caller's
     * stack, this runs on taskLVGL (~8 KB), and ft8_robot_stand_down() below
     * already puts one there - see the task-stack rule in CLAUDE.md. */
    const uint32_t dial_hz = cat_get_frequency();
    const ft8_op_mode_t was_mode = ft8_op_mode_get();
    const bool     moved   = (dial_hz && dial_hz != freq_hz) || (mode != was_mode);

    // Force bypasses the 200 ms rate-limiter so a deliberate preset tap always
    // goes through even if the sticky-settings restore just fired a freq write.
    if (cat_set_frequency_forced(freq_hz) != ESP_OK) return;

    /* ⭐ A PRESET CHANGE ENDS THE QSO, for the same reason a band button does
     * (Randy N4OPI, 2026-08-31) - see ft8_band_change_stand_down().
     *
     * A CROSS-BAND preset tap was already covered, but only indirectly and only
     * later: topbar_reconcile_cb() notices the band the CAT poll reports has
     * changed and stands down from there, up to a poll interval afterwards.
     * What that can never see is a move WITHIN one band - FT8 14.074 -> FT4
     * 14.080 - because the band string does not change. The QSO then survives a
     * change of PROTOCOL and goes on sending its next message in FT4 at a
     * partner who is listening on FT8.
     *
     * Done here as well so this path is self-sufficient rather than relying on
     * a side effect of the poll observing our own retune. Both are safe
     * together: ft8_robot_stand_down() early-returns when auto-answer is
     * already off, so there is no second toast, and the QSO abort is a no-op
     * once IDLE.
     *
     * Gated on something having actually changed - re-tapping the preset you
     * are already on must not kill a contact in progress. */
    if (moved) ft8_band_change_stand_down("preset changed");

    // Persist the chosen frequency so it survives a reboot and the page never
    // opens on the panadapter's inherited (non-digital) VFO. (The sub-mode
    // itself is already persisted via ft8_op_mode_set() below.)
    //
    // T89: INTO THE SUB-MODE'S OWN SLOT. FT8, FT4 and JS8 have different
    // calling frequencies on every band, so one shared slot meant a trip
    // through JS8 overwrote where FT8 was left. `mode` is the one being
    // applied - deliberately not ft8_op_mode_get(), which is not set until
    // ft8_op_mode_set() on the next line.
    //
    // ⚠ Measured on the bench, v1.21.0-48-g12b30359, with this line still
    // writing the FT8 slot: entering FT4 set ft8_freq_hz to 14080000 and
    // entering JS8 set it to 14078000. The end state looked right only
    // because each entry re-applies that mode's calling frequency; an FT8
    // dial parked off the calling frequency was lost by the round trip.
    settings_set_ftx_freq_hz((uint8_t)mode, freq_hz);

    ft8_op_mode_set(mode);
    /* ⛔ THE DRAWER HAS TO BE TOLD. FT8, FT4 and JS8 share one ui_mode_t, so
     * nothing in the mode plumbing notices this change - and DRAWER_SEC_JS8SUB
     * is shown for JS8 alone. Without this the submode picker appears only
     * after some OTHER thing re-lays the drawer (a Basic/Advanced toggle, a
     * page change), which reads as a control that is sometimes missing. */
    ui_drawer_relayout();
    // Re-assert the breathing red simulation border from the setting. It does
    // NOT depend on the sub-mode: this comment used to say "FT4 TX is always
    // forced through the simulation interlock (see ft8_tx.c's FT4 SAFETY note)"
    // and neither the interlock nor the note exists - see ui.c. The call stays
    // because a preset tap repaints a good deal of the screen and the border
    // has to be re-foregrounded over it.
    ui_refresh_sim_mode_indicator();
    ft8_screen_clear();  // flush stale decodes from previous mode/band
    /* Read back from the engine rather than from `mode`: ft8_op_mode_set() is
     * allowed to REFUSE (an unimplemented protocol), and a label that showed
     * what was asked for rather than what took effect is exactly the "screen
     * says JS8 while FT8 goes out" failure that refusal exists to prevent.
     * mode_label_repaint() does that read itself, and also shows or hides the
     * submode hit target - which is why this is a call and not two lines. */
    mode_label_repaint();
    /* The sub-mode decides whether the right pane has tabs at all, and whether
     * TXCQ parity is shown. Called here rather than from the refresh timer so
     * the screen changes with the mode, not up to half a second later. */
    js8_tabs_apply();

    // Optimistically update both labels without waiting for the FA poll.
    ui_update_frequency(freq_hz);               // top-bar "Freq:" label
    preset_button_paint(freq_hz);               /* #302 - see preset_button_paint */
}

static void ft8_freq_preset_cb(lv_event_t *e)
{
    apply_freq_preset((uint32_t)(uintptr_t)lv_event_get_user_data(e),
                      FT8_OP_MODE_FT8, "ft8 preset row");
}

static void js8_freq_preset_cb(lv_event_t *e)
{
    apply_freq_preset((uint32_t)(uintptr_t)lv_event_get_user_data(e),
                      FT8_OP_MODE_JS8, "js8 preset row");
}

#if !FT4_MODE_DISABLED
// The calling frequency for `ft4` on whatever band `near_hz` is in, or 0 if
// this protocol has no standard frequency there (FT4 has none on 160 m or
// 60 m). Nearest-entry rather than a band-label lookup: the tables are MHz
// apart, so nearest is unambiguous, and the 5 % guard is what stops a band
// without an entry silently jumping to the next band up.
static uint32_t calling_freq_for(ft8_op_mode_t mode, uint32_t near_hz)
{
    int n = 0;
    const ft8_band_freq_t *tbl = band_freqs_for(mode, &n);
    if (!near_hz) return 0;
    uint32_t best = 0, best_d = 0xFFFFFFFFu;
    for (int i = 0; i < n; i++) {
        uint32_t f = tbl[i].freq_hz;
        uint32_t d = (f > near_hz) ? (f - near_hz) : (near_hz - f);
        if (d < best_d) { best_d = d; best = f; }
    }
    if (!best) return 0;
    return (best_d * 20 < near_hz) ? best : 0;   // within 5 % = same band
}

static void ft4_freq_preset_cb(lv_event_t *e)
{
    apply_freq_preset((uint32_t)(uintptr_t)lv_event_get_user_data(e),
                      FT8_OP_MODE_FT4, "ft4 preset row");
}
#endif

static void ft8_freq_overlay_cb(lv_event_t *e)
{
    (void)e;
    ft8_freq_popup_close();
}

static void ft8_freq_label_clicked_cb(lv_event_t *e);

// Build one preset column (FT8 or FT4) into the overlay `ov` at screen x
// `panel_x`, top-aligned at `top_y`. Renders only the bands that appear in the
// live CAT band list AND have a known dial frequency in `table`, sizing the
// panel to fit them without scrolling. `row_cb` (ft8_/ft4_freq_preset_cb) is
// invoked with the chosen dial frequency on tap. Returns the panel height, or
// 0 if no rows matched (nothing drawn).
/* ===== press, slide, release in the frequency preset columns ==========
 *
 * Operator, 2026-10-09: "tap and hold to highlight item in column then move up
 * and down to pick the right item".
 *
 * ⭐ THE SAME GESTURE THE DECODE LIST ALREADY HAS, and deliberately the same
 * constants (ROW_PREVIEW_MS, ROW_HOLD_SELECT_MS, ROW_SCROLL_CANCEL_PX). Two
 * lists on one screen that both respond to press-and-slide must not disagree
 * about how long a hold is.
 *
 * A quick tap still tunes immediately. That path is what everyone has been
 * using and the hold is an addition, not a replacement.
 *
 * ⚠ THE HIT TEST IS BY COORDINATE ACROSS ALL THREE COLUMNS, not within the
 * column the press started in. He asked for up and down, and this does that;
 * it also means a finger that drifts sideways lands on the row it is over
 * rather than losing the highlight, and sliding into the next column works.
 * LVGL keeps sending PRESSING to the object that was first pressed, which is
 * what makes a global hit test possible at all. */
#define PRESET_MAX_ROWS 48

static struct {
    lv_obj_t     *btn;
    lv_obj_t     *lbl;
    uint32_t      hz;
    ft8_op_mode_t mode;
    bool          active;      /* the gold "band the radio is on" styling */
} s_preset_rows[PRESET_MAX_ROWS];
static int        s_preset_n;
static int        s_preset_hover = -1;
static uint32_t   s_preset_press_ms;
static lv_point_t s_preset_press_pt;
static bool       s_preset_sel_mode;
static bool       s_preset_scrolled;

static void preset_rows_reset(void)
{
    memset(s_preset_rows, 0, sizeof(s_preset_rows));
    s_preset_n = 0;
    s_preset_hover = -1;
    s_preset_sel_mode = false;
    s_preset_scrolled = false;
}

/* Restore a row to the colours build_preset_column gave it. */
static void preset_row_style(int i, bool hover, bool preview)
{
    if (i < 0 || i >= s_preset_n || !s_preset_rows[i].btn) return;
    uint32_t bg, fg;
    if (hover) {
        bg = UI_COLOR_PRIMARY;  fg = 0xFFFFFF;
    } else if (preview) {
        bg = 0x203040;          fg = 0xFFFFFF;
    } else if (s_preset_rows[i].active) {
        bg = 0x2A2A00;          fg = UI_COLOR_ACCENT_GOLD;
    } else {
        bg = UI_COLOR_SURFACE;  fg = UI_COLOR_TEXT_SECONDARY;
    }
    lv_obj_set_style_bg_color(s_preset_rows[i].btn, lv_color_hex(bg), 0);
    if (s_preset_rows[i].lbl)
        lv_obj_set_style_text_color(s_preset_rows[i].lbl, lv_color_hex(fg), 0);
}

static void preset_set_hover(int idx, bool preview)
{
    if (idx == s_preset_hover) return;
    preset_row_style(s_preset_hover, false, false);
    s_preset_hover = idx;
    preset_row_style(s_preset_hover, !preview, preview);
}

static int preset_row_at(lv_point_t pt)
{
    for (int i = 0; i < s_preset_n; i++) {
        if (!s_preset_rows[i].btn) continue;
        lv_area_t a;
        lv_obj_get_coords(s_preset_rows[i].btn, &a);
        if (pt.x >= a.x1 && pt.x <= a.x2 && pt.y >= a.y1 && pt.y <= a.y2) return i;
    }
    return -1;
}

static void preset_fire(int idx)
{
    if (idx < 0 || idx >= s_preset_n) return;
    apply_freq_preset(s_preset_rows[idx].hz, s_preset_rows[idx].mode,
                      "preset row");
}

static void preset_row_touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t pt = s_preset_press_pt;
    if (indev) lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        s_preset_press_ms = lv_tick_get();
        s_preset_press_pt = pt;
        s_preset_sel_mode = false;
        s_preset_scrolled = false;
        preset_set_hover(-1, false);

    } else if (code == LV_EVENT_PRESSING) {
        if (!s_preset_sel_mode && !s_preset_scrolled) {
            int32_t dx = pt.x - s_preset_press_pt.x;
            int32_t dy = pt.y - s_preset_press_pt.y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            /* ⚠ Only a move before the hold gate counts as a scroll. After the
             * gate the whole point is that the finger moves. */
            if (dx > ROW_SCROLL_CANCEL_PX || dy > ROW_SCROLL_CANCEL_PX) {
                s_preset_scrolled = true;
                preset_set_hover(-1, false);
            }
        }
        if (s_preset_scrolled) return;

        uint32_t held = lv_tick_get() - s_preset_press_ms;
        if (held >= ROW_HOLD_SELECT_MS) {
            s_preset_sel_mode = true;
            preset_set_hover(preset_row_at(pt), false);
        } else if (held >= ROW_PREVIEW_MS) {
            preset_set_hover(preset_row_at(pt), true);
        }

    } else if (code == LV_EVENT_RELEASED) {
        int fire = s_preset_sel_mode ? s_preset_hover : preset_row_at(pt);
        bool scrolled = s_preset_scrolled;
        preset_set_hover(-1, false);
        s_preset_sel_mode = false;
        s_preset_scrolled = false;
        /* A drag that never reached the hold gate was a scroll, not a choice:
         * it must not tune the radio on the way past. */
        if (!scrolled) preset_fire(fire);

    } else if (code == LV_EVENT_PRESS_LOST) {
        preset_set_hover(-1, false);
        s_preset_sel_mode = false;
        s_preset_scrolled = false;
    }
}

static int build_preset_column(lv_obj_t *ov, int panel_x, int top_y,
                               const char *header_txt, uint32_t header_bg,
                               const ft8_band_freq_t *table, size_t table_n,
                               const cat_band_entry_t *bands, int band_count,
                               uint32_t cur_hz, lv_event_cb_t row_cb,
                               ft8_op_mode_t col_mode)
{
    // A row is "selected" only in the column matching the current sub-mode -
    // so the gold highlight appears once across ALL columns, on the band the
    // radio is actually on in the active mode.
    //
    // ⚠ This was `is_ft4_col == (mode == FT4)`, an equality between two bools.
    // With three columns that reads TRUE for the FT8 column whenever the mode
    // is JS8, so the highlight would have appeared in the wrong column.
    bool col_is_active_mode = (col_mode == ft8_op_mode_get());
    // Pre-count the rows that will actually be drawn (CAT reports bands we have
    // no dial freq for; those are skipped) so the panel is sized exactly and
    // doesn't force a needless scroll.
    int visible_count = 0;
    for (int i = 0; i < band_count; i++) {
        for (size_t j = 0; j < table_n; j++) {
            if (strcmp(bands[i].name, table[j].band) == 0) { visible_count++; break; }
        }
    }
    if (visible_count == 0) return 0;

    int panel_w = 240;
    int header_h = 40;
    int avail_h = MID_H - 16;  // small top/bottom breathing margin
    int btn_h = (avail_h - header_h) / visible_count;
    if (btn_h > 64) btn_h = 64;  // don't grow absurdly tall for very few rows
    if (btn_h < 40) btn_h = 40;  // floor for a usable touch target
    int panel_h = visible_count * btn_h + header_h;
    bool needs_scroll = panel_h > avail_h;  // safety net only, shouldn't trigger normally
    if (needs_scroll) panel_h = avail_h;

    lv_obj_t *panel = lv_obj_create(ov);
    lv_obj_set_size(panel, panel_w, panel_h);
    lv_obj_set_pos(panel, panel_x, top_y);
    lv_obj_set_style_bg_color(panel, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_pad_all(panel, 0, 0);
    lv_obj_set_style_radius(panel, 6, 0);
    lv_obj_set_style_min_height(panel, 0, 0);
    lv_obj_set_style_min_width(panel, 0, 0);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(panel, 0, 0);
    lv_obj_set_style_pad_column(panel, 0, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *header = lv_obj_create(panel);
    lv_obj_set_size(header, panel_w, header_h);
    lv_obj_set_style_bg_color(header, lv_color_hex(header_bg), 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_all(header, 4, 0);

    lv_obj_t *header_lbl = lv_label_create(header);
    lv_label_set_text(header_lbl, header_txt);
    lv_obj_set_style_text_font(header_lbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(header_lbl, lv_color_hex(0x000000), 0);
    lv_obj_center(header_lbl);

    if (needs_scroll) {
        lv_obj_add_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    } else {
        lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    }

    for (int i = 0; i < band_count; i++) {
        // Find the dial frequency for this band in this column's table.
        uint32_t dial_hz = 0;
        for (size_t j = 0; j < table_n; j++) {
            if (strcmp(bands[i].name, table[j].band) == 0) {
                dial_hz = table[j].freq_hz;
                break;
            }
        }
        if (dial_hz == 0) continue;  // band not in this column's table

        bool active = col_is_active_mode &&
                      (cur_hz >= bands[i].center_hz - 1000000 &&
                       cur_hz <= bands[i].center_hz + 1000000);
        lv_obj_t *btn = lv_obj_create(panel);
        lv_obj_set_size(btn, panel_w, btn_h);
        lv_obj_set_style_min_height(btn, 0, 0);
        lv_obj_set_style_min_width(btn, 0, 0);
        lv_obj_set_style_max_height(btn, btn_h, 0);
        lv_obj_set_style_bg_color(btn, active ? lv_color_hex(0x2A2A00) : lv_color_hex(UI_COLOR_SURFACE), 0);
        lv_obj_set_style_border_width(btn, 0, 0);
        lv_obj_set_style_radius(btn, 0, 0);
        lv_obj_set_style_pad_all(btn, 0, 0);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        /* ⛔ NOT LV_EVENT_CLICKED ANY MORE. The whole gesture - preview, hold,
         * slide, release - is driven from the raw press events, and a CLICKED
         * handler alongside them would fire a SECOND time on every tap and
         * tune twice. `row_cb` is unused now; the action comes from the row
         * registry via apply_freq_preset(). */
        lv_obj_add_event_cb(btn, preset_row_touch_cb, LV_EVENT_PRESSED,    NULL);
        lv_obj_add_event_cb(btn, preset_row_touch_cb, LV_EVENT_PRESSING,   NULL);
        lv_obj_add_event_cb(btn, preset_row_touch_cb, LV_EVENT_RELEASED,   NULL);
        lv_obj_add_event_cb(btn, preset_row_touch_cb, LV_EVENT_PRESS_LOST, NULL);
        (void)row_cb;

        char bstr[24];
        char fstr[16];
        format_freq_mhz_khz((uint32_t)dial_hz, g_freq_style, fstr, sizeof(fstr));
        snprintf(bstr, sizeof(bstr), "%sm  %s", bands[i].name, fstr);
        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, bstr);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(lbl, active ? lv_color_hex(UI_COLOR_ACCENT_GOLD) : lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
        lv_obj_center(lbl);

        /* The registry the gesture resolves against. It holds the label too,
         * because highlighting a row has to put its colours back afterwards
         * and only this loop knows what they were. */
        if (s_preset_n < PRESET_MAX_ROWS) {
            s_preset_rows[s_preset_n].btn    = btn;
            s_preset_rows[s_preset_n].lbl    = lbl;
            s_preset_rows[s_preset_n].hz     = dial_hz;
            s_preset_rows[s_preset_n].mode   = col_mode;
            s_preset_rows[s_preset_n].active = active;
            s_preset_n++;
        }
    }
    return panel_h;
}

static void ft8_freq_popup_open(void)
{
    if (s_ft8_freq_popup) { ft8_freq_popup_close(); return; }

    int band_count = 0;
    const cat_band_entry_t *bands = cat_get_band_list(&band_count);
    if (band_count == 0) {
        ESP_LOGW(TAG, "FT8 freq dropdown: no bands available (band_count=0)");
        return;
    }

    lv_obj_t *ov = lv_obj_create(lv_layer_top());
    lv_obj_set_size(ov, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(ov, 0, 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ov, 0, 0);
    lv_obj_clear_flag(ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ov, ft8_freq_overlay_cb, LV_EVENT_CLICKED, NULL);
    s_ft8_freq_popup = ov;

    uint32_t cur_hz = cat_get_frequency();
    const int top_y  = MID_Y + 8;          // all columns top-aligned
    const int col_w  = 240;
    const int col_gap = 20;

    /* \u2b50 ONE COLUMN - THE SUB-MODE YOU ARE ACTUALLY IN.
     *
     * This drew all three at once (FT8 gold, FT4 cyan, JS8 magenta) because
     * the popup was the ONLY way to reach FT4 and JS8: there was no other
     * door, so every door had to be on display. Since 2026-10-24 the Tab5's
     * left drawer and the browser's Radio menu both enter FT8/FT4/JS8
     * directly, so the popup no longer has to carry mode SELECTION as well as
     * frequency selection. Operator, in the message that asked for the
     * drawer: "we no longer need to see all three Preset columns at once -
     * but only the one relevant to the actual choice(!)".
     *
     * \u2b50 And this is what makes per-mode presets possible at all. With three
     * columns up at once, a "current preset" had no single meaning; with one,
     * the page knows which mode's list it is showing and a persistent
     * per-mode preset becomes a thing that can exist. NOT built here.
     *
     * All three share the QMX's USB/DiGi data mode, so a tap sends no CAT
     * mode change - only the dial and the Tab5-side sub-mode move. */
    int total = 0;
    int col = 0;
    const ft8_op_mode_t cur_mode = ft8_op_mode_get();

    /* Rebuilt from scratch every time the columns are, so the registry cannot
     * carry rows from a previous popup. */
    preset_rows_reset();

    if (cur_mode == FT8_OP_MODE_FT8) {
        total += build_preset_column(ov, LEFT_W + col * (col_w + col_gap), top_y,
                                     "FT8", 0xFFDD00,
                                     FT8_BAND_FREQS, N_FT8_BAND_FREQS,
                                     bands, band_count, cur_hz, ft8_freq_preset_cb,
                                     FT8_OP_MODE_FT8);
        col++;
    }
    // FT4 soft-disabled (see FT4_MODE_DISABLED in ft8_test.h) - skip building
    // the column entirely so it's invisible, not just inert; ft8_op_mode_set()
    // would coerce a tap to FT8 anyway, but a visible-but-nonfunctional
    // column would look broken rather than "never there".
#if !FT4_MODE_DISABLED
    if (cur_mode == FT8_OP_MODE_FT4) {
        total += build_preset_column(ov, LEFT_W + col * (col_w + col_gap), top_y,
                                     "FT4", FT4_ACCENT_HEX,
                                     FT4_BAND_FREQS, N_FT4_BAND_FREQS,
                                     bands, band_count, cur_hz, ft4_freq_preset_cb,
                                     FT8_OP_MODE_FT4);
        col++;
    }
#endif
    /* The JS8 column is built only when the protocol is actually implemented,
     * for the same reason FT4's is skipped when disabled: ft8_op_mode_set()
     * refuses an unimplemented mode, and a column whose rows silently did
     * nothing would read as broken rather than as absent. */
    if (cur_mode == FT8_OP_MODE_JS8 &&
        ftx_protocol_is_implemented(FTX_PROTOCOL_JS8)) {
        total += build_preset_column(ov, LEFT_W + col * (col_w + col_gap), top_y,
                                     "JS8", JS8_ACCENT_HEX,
                                     JS8_BAND_FREQS, N_JS8_BAND_FREQS,
                                     bands, band_count, cur_hz, js8_freq_preset_cb,
                                     FT8_OP_MODE_JS8);
        col++;
    }

    if (total == 0) {
        ESP_LOGW(TAG, "FT8 freq dropdown: no bands with a known calling frequency");
        ft8_freq_popup_close();
    }
}

static void ft8_freq_label_clicked_cb(lv_event_t *e)
{
    (void)e;
    ft8_freq_popup_open();
}

// ---------------- public API ----------------

/* ===================== the JS8 screen's two panes ======================
 *
 * In JS8 the right pane carries a tab bar: Stations (the table this file has
 * always drawn) and Conversation (js8_page.c's grid, fed by js8_chat.c).
 *
 * ⛔ IN FT8 AND FT4 NOTHING CHANGES. The tab bar is built but hidden, and the
 * column header and list sit at the same y they always did. JS8 is the only
 * mode that moves them down by TABBAR_H. A tab bar nobody can use would cost
 * every FT8 operator 44 px for nothing.
 *
 * ⭐ Conversation is the DEFAULT in JS8. It is the only view that can show
 * free text at all, it fills in time order rather than as a per-station
 * aggregate so it shows the band is alive sooner, and it is where the compose
 * line goes when free-text TX (J8) lands. Stations is one tap away.
 */
#define TABBAR_H   44
#define CONV_CELL_W 15      /* qmx_mono_25 advance - must match js8_page.h's
                             * column count against RIGHT_W, see below */
#define CONV_ROW_H  27
#define CONV_HDR_H  30      /* same as the Stations column header */

/* ===== T14: the three-pane JS8 panel - Ryan KK6DZB, 2026-10-13 =============
 *
 * Stations, the conversation and a type box, ALL THREE AT ONCE, on his
 * reasoning that "there is plenty of room in the UI window". The Free text
 * button and its two tabs are gone: the type box replaces the modal as the
 * surface, and the modal survives only as the no-physical-keyboard fallback.
 *
 * ⛔ THE BUDGET IS EXACT AND THERE IS NO REFLOW. 580 px below the tab bar:
 *
 *      stations      30 + 5 x 36  = 210
 *      conversation  30 + 10 x 27 = 300
 *      type box                     64
 *                                  ---
 *                                  574, with 6 px spare
 *
 * ⭐ ONE LAYOUT, NEVER TWO (operator, 2026-10-30). The on-screen keyboard is
 * 280 px bottom-aligned, so while it is up the pane has 336 px, not 580 - and
 * a layout that resizes under the operator is worse than one that does not.
 * So the three panes are sized for the keyboard being DOWN and never move:
 * with a physical keyboard (BLE or snap-on) the type box is typed into in
 * place, and without one it opens the modal composer, which clears the
 * keyboard itself. ui_phys_kbd_active() is the predicate - see T131, which
 * had to be fixed first because the gate could not see the snap-on keyboard.
 *
 * ⛔ A SIDE-BY-SIDE SPLIT IS RULED OUT BY ARITHMETIC, not by taste:
 * CONV_CELL_W 15 x JS8_PAGE_COLS 64 = 960 = RIGHT_W exactly, so the
 * conversation already uses every pixel of width at qmx_mono_25. Splitting
 * horizontally costs columns or font size, and on this panel the font does
 * not shrink. Vertical stacking is the only layout that fits. */
#define JS8_STN_H       (30 + 5 * ROW_H)                        /* 210 */
#define JS8_CONV_ROWS   10
#define JS8_CONV_H      (CONV_HDR_H + JS8_CONV_ROWS * CONV_ROW_H)  /* 300 */
#define JS8_TYPE_H      64
#define JS8_STN_Y       TABBAR_H                                /* 44  */
#define JS8_CONV_Y      (JS8_STN_Y + JS8_STN_H)                 /* 254 */
#define JS8_TYPE_Y      (JS8_CONV_Y + JS8_CONV_H)               /* 554 */

_Static_assert(JS8_TYPE_Y + JS8_TYPE_H <= MID_H,
               "T14: the three JS8 panes do not fit the middle band");
_Static_assert(JS8_CONV_ROWS <= JS8_PAGE_ROWS,
               "T14: more conversation rows drawn than js8_page renders");

LV_FONT_DECLARE(qmx_mono_25);

static lv_obj_t *s_col_hdr;              /* the Stations column header       */
static lv_obj_t *s_tabbar;
static lv_obj_t *s_tab_btn_flush;   /* clears the conversation store - an ACTION, not a tab */
static lv_obj_t *s_conv_pane;
static lv_obj_t *s_conv_rows[JS8_PAGE_ROWS];
static lv_obj_t *s_conv_hits[JS8_PAGE_ROWS];

/* s_type_bar / s_type_ta are declared at the top of the file, beside the other
 * button objects, because their callbacks sit up there too. */

/* PSRAM, for the same reason the GPS page's scratch is there: this is ~11 kB
 * and internal .bss comes out of the DMA pool (#65, and the SD mount failure
 * of 2026-10-08). Allocated on the first JS8 repaint, never freed - the screen
 * itself is permanent, unlike a modal. */
typedef struct {
    js8_chat_msg_t msgs[JS8_CHAT_MAX_MSGS];
    char           lines[JS8_PAGE_ROWS][JS8_PAGE_COLS + 1];
    int            row_msg[JS8_PAGE_ROWS];
    /* What each label currently shows. ⛔ WITHOUT THIS THE PAGE CHURNS THE
     * INTERNAL HEAP: lv_label_set_text() frees and reallocates the label's own
     * text buffer every call, and this repaints 20 rows a second whether or
     * not anything changed. 64-byte buffers cycling at 20 Hz fragment exactly
     * the pool the DMA allocations come from. */
    char           shown[JS8_PAGE_ROWS][JS8_PAGE_COLS + 1];
} conv_scratch_t;
static conv_scratch_t *s_conv;

static bool js8_mode_now(void) { return ft8_op_mode_get() == FT8_OP_MODE_JS8; }

/* Tapping a conversation row targets THAT station.
 *
 * ⭐ It resolves to the Stations row with the same callsign and activates it,
 * rather than duplicating row_activate_ex(). That function does more than open
 * a modal - it checks the grey list, finds the station in the heard table,
 * picks a reply tone and honours Fox/Hound - and a second copy of that would
 * drift. The Stations rows are built and refreshed whichever tab is showing,
 * so they are there to be found.
 *
 * A row with no sender cannot be targeted: a JS8 data frame carries no
 * callsign, so a free-text run nothing identified has nobody to reply to. */
static void conv_row_clicked_cb(lv_event_t *e)
{
    if (!s_conv || !s_rows) return;
    int row = (int)(intptr_t)lv_event_get_user_data(e);
    if (row < 0 || row >= JS8_PAGE_ROWS) return;
    int mi = s_conv->row_msg[row];
    if (mi < 0 || mi >= JS8_CHAT_MAX_MSGS) return;
    const char *call = s_conv->msgs[mi].sender;
    if (!call || !call[0]) {
        ui_toast("No callsign on that message");
        return;
    }
    for (int i = 0; i < MAX_ROWS; i++) {
        if (!s_rows[i].row || !s_rows[i].l_call) continue;
        if (lv_obj_has_flag(s_rows[i].row, LV_OBJ_FLAG_HIDDEN)) continue;
        const char *rc = lv_label_get_text(s_rows[i].l_call);
        if (rc && strcmp(rc, call) == 0) { row_activate(i); return; }
    }
    ui_toast("Station no longer heard");
}

/* ===================================================================
   THE JS8 TX BAR - the selected station, and the two macro sends

   ⛔ THESE BUTTONS EXIST BECAUSE THE TAP NO LONGER TRANSMITS. Ryan KK6DZB,
   after a real QSO on v1.18.0: "we need a button that will send the SNR and a
   button to send GRID as macros". A tap selects (js8_target.h); nothing goes
   on the air until one of these is pressed.

   They live in the JS8 tab bar, which is 960 px wide with its three tabs
   ending at 600 - so the chip and both buttons fit in the free 344 px without
   taking a single row from the conversation grid, which has 10 px of slack in
   580 and could not have given one up.
   =================================================================== */

static lv_obj_t *s_js8_chip;       /* who is selected; tap to clear */
static lv_obj_t *s_js8_chip_lbl;
static lv_obj_t *s_btn_js8_snr;
static lv_obj_t *s_btn_js8_grid;

/* Grey a macro button out when there is nobody to send it to. Disabled state
 * AND opacity: LV_STATE_DISABLED alone still looks pressable on this theme. */
static void js8_macro_btn_enable(lv_obj_t *b, bool on)
{
    if (!b) return;
    if (on) {
        lv_obj_clear_state(b, LV_STATE_DISABLED);
        lv_obj_set_style_opa(b, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_state(b, LV_STATE_DISABLED);
        lv_obj_set_style_opa(b, LV_OPA_40, 0);
    }
}

static void js8_tx_bar_sync(void)
{
    if (!s_js8_chip_lbl) return;
    char call[FT8_CALL_MAX_LEN];
    js8_target_get(call, sizeof(call));
    char b[32];
    /* ⚠ "tap a call" AND NOT "tap a station", MEASURED ON THE GLASS: the
     * chip is 136 px between the Stations tab (ends at 600) and SNR (starts at
     * 752), and at font 20 the longer wording rendered as "> tap a stat...".
     * A callsign is at most 15 characters but a real one is 4-6, so the
     * selected form fits with room to spare. */
    /* A station that sent SNR? and has had no answer (Gyula HA3HZ). It shows
     * in the chip only when nothing is SELECTED: the selection is what the
     * operator last said they are doing, and a prompt must not look as though
     * it had replaced it.
     *
     * ⚠ The same 136 px between the Stations tab and the SNR button.
     * Measured, tools/measure_label.py at font 20: "? HA3HZ" is 88.5 px
     * against "> HA3HZ" at 88.7 and "tap a call" at 91.0 - the new wording is
     * the narrowest of the three, so it cannot clip where they do not. */
    char asked[FT8_CALL_MAX_LEN] = {0};
    if (!call[0]) js8_request_get(asked, sizeof(asked), NULL, NULL);

    if (call[0])       snprintf(b, sizeof(b), "> %s", call);
    else if (asked[0]) snprintf(b, sizeof(b), "? %s", asked);
    else               snprintf(b, sizeof(b), "tap a call");
    if (strcmp(lv_label_get_text(s_js8_chip_lbl), b) != 0)
        lv_label_set_text(s_js8_chip_lbl, b);
    /* SNR is live for a station that ASKED as well as one that is selected -
     * js8_send_snr() falls back to the asker for exactly this press. GRID is
     * not: nobody asked for a locator, and offering it here would put a
     * second unprompted message in front of a one-press button. */
    js8_macro_btn_enable(s_btn_js8_snr,  call[0] != '\0' || asked[0] != '\0');
    js8_macro_btn_enable(s_btn_js8_grid, call[0] != '\0');
}

/* Arm ONE message, the way the TX modal's Transmit button does - never
 * ft8_qso_start(), which would hand the exchange to the auto-sequencer and put
 * back exactly the behaviour these buttons replace. */
static bool js8_arm_one(ft8_tx_request_t *req, char *err, size_t err_len)
{
    char busy_target[24];
    if (ft8_qso_is_busy(busy_target, sizeof(busy_target))) {
        if (busy_target[0]) snprintf(err, err_len, "Busy: working %s", busy_target);
        else                snprintf(err, err_len, "Busy: calling CQ");
        return false;
    }
    if (!ft8_tx_arm(req, err, err_len)) return false;
    if (req->target_call[0]) ft8_qso_note_manual_target(req->target_call);
    return true;
}

/* SNR: the JS8-native signal report, built by the same code the FT8 ladder
 * uses - ft8_qso_build_manual_reply() takes the JS8 branch at ft8_qso.c:510
 * and formats the report through js8_fmt_report(), whose -30..+31 range is
 * wider than FT8's. So this is the proven path, moved from the tap to a
 * button, not a second copy of it. */
static bool js8_send_snr(char *out, size_t out_len)
{
    char call[FT8_CALL_MAX_LEN];
    js8_target_get(call, sizeof(call));
    /* ⭐ WITH NOBODY SELECTED, ANSWER WHOEVER ASKED. A station that sent the
     * directed SNR? is asking this exact question, and making the operator
     * find and tap them first is the gap Gyula HA3HZ's report left open. One
     * press, and it is still a press - nothing here transmits on its own.
     *
     * ⚠ A SELECTION WINS. If the operator has picked somebody, that is who
     * they mean; a request arriving from a third station must not redirect a
     * report at the moment the button goes down. */
    if (!call[0]) js8_request_get(call, sizeof(call), NULL, NULL);
    if (!call[0]) { snprintf(out, out_len, "Tap a station first"); return false; }

    ft8_call_t *snap = table_snapshot();
    if (!snap) { snprintf(out, out_len, "Internal: no snapshot buffer"); return false; }
    int n = 0;
    ft8_screen_get_all(snap, FT8_CALL_TABLE_SIZE, &n);
    const ft8_call_t *match = NULL;
    for (int i = 0; i < n; i++)
        if (strcmp(snap[i].call, call) == 0) { match = &snap[i]; break; }
    if (!match) { snprintf(out, out_len, "%s no longer heard", call); return false; }

    ft8_tx_request_t req;
    char err[64];
    if (!ft8_qso_build_manual_reply(match, ft8_tx_pick_tone_hz(), &req, NULL,
                                    err, sizeof(err))) {
        snprintf(out, out_len, "%s", err[0] ? err : "Could not build the report");
        return false;
    }
    if (!js8_arm_one(&req, err, sizeof(err))) {
        snprintf(out, out_len, "%s", err);
        ESP_LOGW(TAG, "JS8 SNR macro refused: %s", err);
        return false;
    }
    /* Answered. Drop the note so the prompt does not keep asking for a report
     * that is now on its way - the operator would read it as the press having
     * failed. */
    {
        char asked[FT8_CALL_MAX_LEN];
        if (js8_request_get(asked, sizeof(asked), NULL, NULL) &&
            strcasecmp(asked, req.target_call) == 0)
            js8_request_clear();
    }
    snprintf(out, out_len, "Armed: %s", req.display_text);
    ESP_LOGI(TAG, "JS8 SNR macro armed: '%s'", req.display_text);
    return true;
}

static void js8_snr_btn_cb(lv_event_t *e)
{
    (void)e;
    char msg[80];
    js8_send_snr(msg, sizeof(msg));
    ui_toast(msg);
}

/* GRID goes out as FREE TEXT, and that is a protocol fact rather than a
 * shortcut.
 *
 * ⛔ A Directed frame has no locator field: js8_text_to_frame() refuses a
 * grid `rest` outright (js8_text.c, "No JS8 Directed form"), because inventing
 * a frame for it would key the radio with something no JS8Call station
 * answers. JS8_CMD_GRID exists in the vocabulary (js8_message.h) but neither
 * direction is implemented at the text seam, and implementing it blind is the
 * one thing this project will not do - only a real JS8Call station settles
 * what it should look like.
 *
 * The free-text path, by contrast, HAS been read by a real JS8Call (J8, proven
 * on air 2026-10-10), and "THEM US GRID" is the shape Ryan asked for anyway.
 *
 * ⚠ FOUR characters. A six-character locator cost a station its whole JS8
 * CQ once already - 517acc69. */
static bool js8_send_grid(char *out, size_t out_len)
{
    char call[FT8_CALL_MAX_LEN];
    js8_target_get(call, sizeof(call));
    if (!call[0]) { snprintf(out, out_len, "Tap a station first"); return false; }

    SETTINGS_ON_HEAP(cfg);
    settings_load_all(cfg);
    if (!cfg->my_callsign[0] || !cfg->my_grid[0]) {
        snprintf(out, out_len, "Set your callsign and grid first");
        return false;
    }
    char msg[64];
    snprintf(msg, sizeof(msg), "%s %s %.4s", call, cfg->my_callsign, cfg->my_grid);

    char err[64];
    if (!js8_ftx_start(msg, 0, err, sizeof(err))) {
        snprintf(out, out_len, "%s", err[0] ? err : "Could not send the grid");
        ESP_LOGW(TAG, "JS8 GRID macro refused: %s", err);
        return false;
    }
    snprintf(out, out_len, "Sending: %s", msg);
    ESP_LOGI(TAG, "JS8 GRID macro: '%s'", msg);
    return true;
}

/* ⭐ EVERY OTHER DIRECTIVE - GRID? INFO? STATUS? HEARING? HW CPY? QSL AGN?
 * YES NO 73 RR73. One worker, called by the macro sheet on the Tab5 and by
 * /api/cmd from the browser, so a refusal reads the same on both.
 *
 * ⛔ THE DIRECTIVE IS A STRING, NOT AN INDEX. js8_text_to_frame() parses the
 * line, and js8_cmd_from_text() accepts ONLY the spelling js8_cmd_text()
 * hands out. Passing the word through means this function needs no copy of
 * the command table and cannot disagree with it - and "RR73", which is cmd 21
 * reached through its own branch rather than through the lookup, needs no
 * special case here either.
 *
 * ⛔ A SELECTION IS REQUIRED, with no fallback to whoever asked. js8_send_snr()
 * has that fallback because an incoming "SNR?" names the exact question being
 * answered; "INFO?" or "73" to a station the operator never picked would be a
 * transmission they did not aim. The sheet only opens on a selected row, so
 * this refusal should be unreachable from the Tab5 - it is here for the API.
 *
 * The round-trip guard inside ft8_tx_build_request_text() is what finally
 * decides: if the line would go out as something else, nothing is keyed. */
static bool js8_send_directive(const char *cmd_text, char *out, size_t out_len)
{
    if (!cmd_text || !cmd_text[0]) { snprintf(out, out_len, "No directive"); return false; }

    char call[FT8_CALL_MAX_LEN];
    js8_target_get(call, sizeof(call));
    if (!call[0]) { snprintf(out, out_len, "Tap a station first"); return false; }

    /* ⛔ THE SMALL ACCESSOR, NOT settings_load_all(). This function runs on
     * taskLVGL, whose stack is small, and it already holds an
     * ft8_tx_request_t below. The first cut loaded a whole qmx_settings_t -
     * 3636 bytes, measured - and held both at once: that peak is unique to
     * this function (js8_send_grid has the settings and no request,
     * js8_send_snr has the request and no settings), and it took the board
     * down with a stack protection fault in taskLVGL the first time a
     * directive was sent from the sheet, 2026-10-31. The task-stack rule in
     * CLAUDE.md says exactly this; I broke it in a new function on the same
     * day I fixed the same mistake in js8_sim.c. */
    char my_call[FT8_CALL_MAX_LEN];
    settings_get_my_callsign(my_call, sizeof(my_call));
    if (!my_call[0]) {
        snprintf(out, out_len, "Set your callsign first");
        return false;
    }

    /* ⛔ LENGTH IS CHECKED HERE, NOT LEFT TO snprintf. display_text is 32
     * bytes and two 11-character compound calls plus "QUERY MSGS" is 34, so a
     * silent truncation is reachable. A truncated directive would still be
     * refused one layer down by the round-trip guard, but the operator would
     * read "would go out as ..." instead of being told the names are too long
     * to carry the command. */
    char line[48];
    int n = snprintf(line, sizeof(line), "%s %s %s", call, my_call, cmd_text);
    if (n < 0 || (size_t)n >= sizeof(((ft8_tx_request_t *)0)->display_text)) {
        snprintf(out, out_len, "'%s' is too long for %s", cmd_text, call);
        return false;
    }

    ft8_tx_request_t req;
    char err[64];
    if (!ft8_tx_build_request_text(line, ft8_tx_pick_tone_hz(), &req, err, sizeof(err))) {
        snprintf(out, out_len, "%s", err[0] ? err : "Could not build that directive");
        ESP_LOGW(TAG, "JS8 directive refused: '%s' (%s)", line, err);
        return false;
    }
    if (!js8_arm_one(&req, err, sizeof(err))) {
        snprintf(out, out_len, "%s", err);
        ESP_LOGW(TAG, "JS8 directive '%s' not armed: %s", line, err);
        return false;
    }
    snprintf(out, out_len, "Armed: %s", line);
    ESP_LOGI(TAG, "JS8 directive armed: '%s'", line);
    return true;
}

/* The macro sheet's buttons land here. Public so js8_macro_modal.c can press
 * them without a second copy of the compose-and-arm rules. */
bool ft8_screen_view_js8_directive(const char *cmd_text, char *out, size_t out_len)
{
    return js8_send_directive(cmd_text, out, out_len);
}

static void js8_grid_btn_cb(lv_event_t *e)
{
    (void)e;
    char msg[80];
    if (!js8_send_grid(msg, sizeof(msg))) {
        /* The one refusal with somewhere to go: no callsign or grid set yet
         * means the identity modal, the same as a failed manual reply. */
        SETTINGS_ON_HEAP(cfg);
        settings_load_all(cfg);
        if (!cfg->my_callsign[0] || !cfg->my_grid[0]) {
            ui_toast(msg);
            identity_config_modal_show();
            return;
        }
    }
    ui_toast(msg);
}

/* Tapping the chip clears the selection, which also unfilters the pane. The
 * only way back to the whole conversation, so it is not optional. */
static void js8_chip_cb(lv_event_t *e)
{
    (void)e;
    if (!js8_target_any()) return;
    js8_target_set(NULL);
    ui_toast("Showing all stations");
    conv_repaint();
    js8_tx_bar_sync();
}

static void conv_repaint(void)
{
    if (!s_conv_pane || !js8_mode_now()) return;
    /* Nothing to repaint behind another screen. The clock timer runs whether
     * or not the FT8 screen is up, and 21 label writes a second into hidden
     * objects is work for no reader. */
    if (!s_container || lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN)) return;
    if (!s_conv) {
        s_conv = heap_caps_calloc(1, sizeof(*s_conv), MALLOC_CAP_SPIRAM);
        if (!s_conv) {
            ESP_LOGE(TAG, "no PSRAM for the JS8 conversation scratch (%u B)",
                     (unsigned)sizeof(*s_conv));
            return;
        }
    }
    /* ⭐ FILTERED TO THE SELECTED STATION, which is what Ryan KK6DZB asked
     * for in as many words: "anytime you click on a call sign in the
     * conversation mode it clears the conversations out and becomes a directed
     * message to the call sign you clicked on. Nothing else in the
     * conversation window."
     *
     * ⛔ THE FILTER IS IN js8_chat_copy() AND NOT HERE, because /api/js8
     * draws this same pane for the browser and the first cut filtered only
     * this one. Measured on the bench: the glass filtered, the web did not. */
    char sel[FT8_CALL_MAX_LEN];
    js8_target_get(sel, sizeof(sel));
    int have = js8_chat_copy(sel, s_conv->msgs, JS8_CHAT_MAX_MSGS);

    js8_page_render(s_conv->msgs, have, (int64_t)time(NULL),
                    s_conv->lines, s_conv->row_msg);

    /* ⛔ ONLY THE ROWS THAT FIT - T14. js8_page_render fills all
     * JS8_PAGE_ROWS and newest is at the TOP, so the first JS8_CONV_ROWS are
     * the newest ones and the rest are simply not drawn. The labels past that
     * are never created, so there is nothing to hide. */
    for (int r = 0; r < JS8_CONV_ROWS; r++) {
        if (s_conv_rows[r] && strcmp(s_conv->shown[r], s_conv->lines[r]) != 0) {
            lv_label_set_text(s_conv_rows[r], s_conv->lines[r]);
            memcpy(s_conv->shown[r], s_conv->lines[r], JS8_PAGE_COLS + 1);
        }
        if (s_conv_hits[r]) {
            /* Only a row that belongs to a message is tappable, so a tap on
             * empty space below the list does nothing rather than targeting
             * whatever was last there. */
            if (s_conv->row_msg[r] >= 0)
                lv_obj_add_flag(s_conv_hits[r], LV_OBJ_FLAG_CLICKABLE);
            else
                lv_obj_clear_flag(s_conv_hits[r], LV_OBJ_FLAG_CLICKABLE);
        }
    }
}

/* Show the right things for the mode and the chosen tab, and put the column
 * header and the list at the y the mode calls for. Safe before the widgets
 * exist, so it can be called from the sub-mode hook at any time. */
static void js8_tabs_apply(void)
{
    const bool js8 = js8_mode_now();
    const int  top = js8 ? TABBAR_H : 0;

    /* ⛔ THE STATUS LINE STAYS AT 393 IN BOTH MODES - do not re-add a shift.
     *
     * The history, because it was wrong twice. The Free text button was first
     * created at (0,393), the status line's own position; being created later
     * it drew ON TOP of "RX: N decoded" and the text showed through its edges.
     * c84c1150 fixed that by pushing the STATUS LINE down to 461 in JS8, which
     * stopped the overlap but left the text with 461..509 (two wrapped lines
     * at font 24) against an override row starting at 540 - so it was squeezed
     * exactly when TX made it worth reading. Operator, 2026-10-11.
     *
     * The button moved to the TXCQ parity cell instead (see its creation), so
     * 393 is clear in JS8 too and the status line keeps its whole slot. */
    /* In FT8/FT4 the two counts own the 393 line and the status sits below. */
    if (s_lbl_tx) lv_obj_set_pos(s_lbl_tx, 0, js8 ? 393 : 421);
    if (s_lbl_counts) {
        if (js8) lv_obj_add_flag(s_lbl_counts, LV_OBJ_FLAG_HIDDEN);
        else     lv_obj_clear_flag(s_lbl_counts, LV_OBJ_FLAG_HIDDEN);
    }

    if (s_tabbar) {
        if (js8) lv_obj_clear_flag(s_tabbar, LV_OBJ_FLAG_HIDDEN);
        else     lv_obj_add_flag(s_tabbar, LV_OBJ_FLAG_HIDDEN);
    }
    /* ⭐ T14: IN JS8 ALL THREE PANES ARE UP AT ONCE. There is no longer a
     * chosen tab - the Stations table keeps its header and simply gets a
     * shorter slot, the conversation sits under it, and the type box under
     * that. FT8 and FT4 are untouched: top is 0, the list owns the whole
     * band, and the other two are hidden. */
    if (s_col_hdr) {
        lv_obj_set_pos(s_col_hdr, 0, top);
        lv_obj_clear_flag(s_col_hdr, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_list) {
        lv_obj_set_pos(s_list, 0, top + 30);
        lv_obj_set_size(s_list, RIGHT_W,
                        js8 ? (JS8_STN_H - 30) : (MID_H - top - 30 - hop_strip_px()));
    }
    if (s_conv_pane) {
        if (js8) lv_obj_clear_flag(s_conv_pane, LV_OBJ_FLAG_HIDDEN);
        else     lv_obj_add_flag(s_conv_pane, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_type_bar) {
        if (js8) lv_obj_clear_flag(s_type_bar, LV_OBJ_FLAG_HIDDEN);
        else     lv_obj_add_flag(s_type_bar, LV_OBJ_FLAG_HIDDEN);
    }
    /* TXCQ parity is an FT8 convention. MEASURED 2026-10-09 over 118 KiwiSDR
     * slots: JS8 traffic splits evenly across even and odd slots (5/5 on
     * 7.078, 6/7 on 14.078) and one station transmitted in both parities
     * inside a single QSO, so there is no even/odd calling convention to
     * choose. The button would do nothing a JS8 operator wants. */
    if (s_btn_parity) {
        if (js8) lv_obj_add_flag(s_btn_parity, LV_OBJ_FLAG_HIDDEN);
        else     lv_obj_clear_flag(s_btn_parity, LV_OBJ_FLAG_HIDDEN);
    }
    if (js8) conv_repaint();
}

void ft8_screen_view_js8_tabs_refresh(void) { js8_tabs_apply(); }

/* ⛔ FLUSH EMPTIES THE CONVERSATION STORE, and it was deliberately NOT a
 * tab even while there were tabs: it performs an action and then looks exactly
 * as it did. T14 removed the Conversation and Stations tabs beside it - all
 * three panes are up at once now - so Flush is the only button left in that
 * row, and the distinction has outlived the thing it was drawn against.
 *
 * ⚠ NO CONFIRMATION, because the operator asked for a button that removes
 * the list. The cost of a mis-tap is the conversation history, which is a
 * display store rather than the log: js8_chat is what the page shows, the QSOs
 * are in ADIF. Worth revisiting if a mis-tap ever actually costs him something.
 */
static void tab_flush_cb(lv_event_t *e)
{
    (void)e;
    js8_chat_clear();
    conv_repaint();
    ESP_LOGI(TAG, "js8 conversation flushed by the operator");
}

static void build_js8_tabs(void)
{
    s_tabbar = lv_obj_create(s_right_pane);
    lv_obj_remove_style_all(s_tabbar);
    lv_obj_set_size(s_tabbar, RIGHT_W, TABBAR_H);
    lv_obj_set_pos(s_tabbar, 0, 0);
    lv_obj_clear_flag(s_tabbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_tabbar, LV_OBJ_FLAG_HIDDEN);

    /* ⛔ FLUSH IS ALL THAT IS LEFT OF THE TAB ROW - T14.
     *
     * It was Conversation | Flush | Stations on a 192 + 8 pitch, 8..600. Both
     * tabs went when all three panes came up at once, and Flush moved to the
     * front of the row rather than keeping the middle slot of a row that no
     * longer has ends. The loop is kept rather than unrolled because the chip
     * and the two macro buttons below still depend on this styling. */
    struct { lv_obj_t **out; const char *text; int x; lv_event_cb_t cb; } tabs[1] = {
        { &s_tab_btn_flush,    "Flush",        8,   tab_flush_cb    },
    };
    for (int i = 0; i < 1; i++) {
        lv_obj_t *b = lv_btn_create(s_tabbar);
        lv_obj_set_size(b, 192, 40);
        lv_obj_set_pos(b, tabs[i].x, 2);
        lv_obj_set_style_radius(b, 6, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_add_event_cb(b, tabs[i].cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, tabs[i].text);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
        lv_obj_center(l);
        *tabs[i].out = b;
    }
    /* The TX bar - see "THE JS8 TX BAR" above for why it goes here. The three
     * tabs end at 600; this uses 608..944 of the 960 and takes nothing from
     * the conversation grid. Children of s_tabbar, so they appear and vanish
     * with it and js8_tabs_apply needs no extra case.
     *
     * ⚠ T14 WIDENED THE CHIP to 208..744. Dropping the two tabs freed
     * 400 px in this row, and the chip is where it does the most good: at
     * 136 px the target text was clipped to "> tap a stat..." on the glass
     * (2026-10-13) and had to be shortened to fit. The LABEL's width has to
     * move with the object or it stays clipped at the old 136. */
    {
        s_js8_chip = lv_obj_create(s_tabbar);
        lv_obj_remove_style_all(s_js8_chip);
        lv_obj_set_size(s_js8_chip, 536, 40);
        lv_obj_set_pos(s_js8_chip, 208, 2);
        lv_obj_clear_flag(s_js8_chip, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_js8_chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_js8_chip, js8_chip_cb, LV_EVENT_CLICKED, NULL);
        s_js8_chip_lbl = lv_label_create(s_js8_chip);
        lv_label_set_long_mode(s_js8_chip_lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(s_js8_chip_lbl, 536);
        lv_obj_set_style_text_font(s_js8_chip_lbl, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(s_js8_chip_lbl, lv_color_hex(JS8_ACCENT_HEX), 0);
        lv_label_set_text(s_js8_chip_lbl, "> tap a station");
        lv_obj_center(s_js8_chip_lbl);

        struct { lv_obj_t **out; const char *text; int x; lv_event_cb_t cb; } mac[2] = {
            { &s_btn_js8_snr,  "SNR",  752, js8_snr_btn_cb  },
            { &s_btn_js8_grid, "GRID", 852, js8_grid_btn_cb },
        };
        for (int i = 0; i < 2; i++) {
            lv_obj_t *b = lv_btn_create(s_tabbar);
            lv_obj_set_size(b, 92, 40);
            lv_obj_set_pos(b, mac[i].x, 2);
            lv_obj_set_style_radius(b, 6, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_bg_color(b, lv_color_hex(JS8_BTN_HEX), 0);
            lv_obj_set_style_border_color(b, lv_color_hex(JS8_ACCENT_HEX), 0);
            lv_obj_set_style_pad_hor(b, 0, 0);
            lv_obj_add_event_cb(b, mac[i].cb, LV_EVENT_CLICKED, NULL);
            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, mac[i].text);
            lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
            lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_width(l, 92);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_center(l);
            *mac[i].out = b;
        }
        js8_tx_bar_sync();      /* greyed out until a station is tapped */
    }

    /* Set once. Flush was always painted outside tab_paint(), which coloured
     * the two tabs by which one was showing; T14 deleted both, so this is
     * simply the only button in the row and nothing else ever touches it. */
    if (s_tab_btn_flush) {
        lv_obj_set_style_bg_color(s_tab_btn_flush, lv_color_hex(0x14181c), 0);
        lv_obj_set_style_border_color(s_tab_btn_flush, lv_color_hex(0x303840), 0);
    }

    /* T14: the conversation is the MIDDLE pane now - under the Stations table,
     * above the type box - and it is sized to the rows it draws rather than to
     * whatever was left of the band. */
    s_conv_pane = lv_obj_create(s_right_pane);
    lv_obj_remove_style_all(s_conv_pane);
    lv_obj_set_size(s_conv_pane, RIGHT_W, JS8_CONV_H);
    lv_obj_set_pos(s_conv_pane, 0, JS8_CONV_Y);
    lv_obj_set_style_bg_color(s_conv_pane, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_conv_pane, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_conv_pane, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_conv_pane, LV_OBJ_FLAG_HIDDEN);

    /* The conversation's own column header, drawn HERE and not by js8_page.c.
     * Without it the bare offset in the second column names nothing - seen on
     * the glass 2026-10-09, next to a Stations table that has always had one.
     * It is furniture, so it stays out of the layout module exactly as the
     * heading did. Positions come from the same column constants the grid
     * uses, so the two cannot drift apart. */
    {
        lv_obj_t *ch = lv_obj_create(s_conv_pane);
        lv_obj_set_size(ch, RIGHT_W, CONV_HDR_H);
        lv_obj_set_pos(ch, 0, 0);
        lv_obj_add_style(ch, &s_style_header, 0);
        lv_obj_clear_flag(ch, LV_OBJ_FLAG_SCROLLABLE);
        /* ⛔ BAND HAS A HEADING TOO. The column shipped without one, so the
         * band sat under the Hz heading and read as part of the offset -
         * operator, 2026-10-11, from the glass.
         *
         * A title is centred over its column's own width, which is why the
         * widths are here rather than just the start columns.
         *
         * ⚠ CENTRED ONLY WHERE THE DATA FILLS THE CELL. AGE, Hz and BAND are
         * fixed-width fields that nearly fill theirs, so a centred title sits
         * over its own numbers. CALL and MESSAGE hold variable-length text
         * LEFT-ALIGNED in a wide cell - 9 and 37 columns - so a centred title
         * floats away from the first character it names: "CALL" sat well to
         * the right of M9LOV on the glass, 2026-10-11. Both stay left. */
        struct { const char *t; int col; int w; bool centre; } ct[5] = {
            { "AGE",     JS8_PAGE_COL_AGE,    JS8_PAGE_W_AGE,    true  },
            { "Hz",      JS8_PAGE_COL_HZ,     JS8_PAGE_W_HZ,     true  },
            { "BAND",    JS8_PAGE_COL_BAND,   JS8_PAGE_W_BAND,   true  },
            { "CALL",    JS8_PAGE_COL_SENDER, JS8_PAGE_W_SENDER, false },
            { "MESSAGE", JS8_PAGE_COL_TEXT,   JS8_PAGE_W_TEXT,   false },
        };
        for (int i = 0; i < 5; i++) {
            lv_obj_t *l = lv_label_create(ch);
            lv_obj_add_style(l, &s_style_header_label, 0);
            lv_label_set_text(l, ct[i].t);
            lv_obj_set_x(l, 6 + ct[i].col * CONV_CELL_W);
            if (ct[i].centre) {
                /* The cell is the column's width in grid cells; centring the
                 * TEXT inside a label of exactly that width puts the title
                 * over the characters it names, whatever its own length.
                 * "BAND" is 4 and its column is 4, so it fills it exactly. */
                lv_obj_set_width(l, ct[i].w * CONV_CELL_W);
                lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
            }
        }
    }

    /* ⛔ ONLY THE ROWS THAT FIT ARE CREATED - T14. The arrays stay
     * JS8_PAGE_ROWS long so js8_page_render's output still indexes 1:1, but
     * the labels past JS8_CONV_ROWS are never made: an object at y 300 in a
     * 300 px pane is invisible work, and leaving it allocated would have put
     * ten labels and ten hit targets in the repaint path for no reader. */
    for (int r = 0; r < JS8_CONV_ROWS; r++) {
        s_conv_rows[r] = lv_label_create(s_conv_pane);
        lv_obj_set_style_text_font(s_conv_rows[r], &qmx_mono_25, 0);
        lv_obj_set_style_text_color(s_conv_rows[r], lv_color_hex(0xD8D8D8), 0);
        lv_label_set_long_mode(s_conv_rows[r], LV_LABEL_LONG_CLIP);
        lv_obj_set_width(s_conv_rows[r], JS8_PAGE_COLS * CONV_CELL_W);
        lv_obj_set_pos(s_conv_rows[r], 6, CONV_HDR_H + r * CONV_ROW_H);
        lv_label_set_text(s_conv_rows[r], "");

        /* A transparent target over the whole row, because the label is
         * clipped to its text and a tap to the right of a short message would
         * otherwise miss. */
        s_conv_hits[r] = lv_obj_create(s_conv_pane);
        lv_obj_remove_style_all(s_conv_hits[r]);
        lv_obj_set_size(s_conv_hits[r], RIGHT_W, CONV_ROW_H);
        lv_obj_set_pos(s_conv_hits[r], 0, CONV_HDR_H + r * CONV_ROW_H);
        lv_obj_set_style_bg_opa(s_conv_hits[r], LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(s_conv_hits[r], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(s_conv_hits[r], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_conv_hits[r], conv_row_clicked_cb,
                            LV_EVENT_CLICKED, (void *)(intptr_t)r);
    }

    /* ===== the type box - the third pane, and the reason the modal's button
     * is gone. Ryan KK6DZB asked for "a type box" in the panel itself, with
     * the web UI as the model; the web has had exactly this inside its own
     * conversation pane since the composer shipped.
     *
     * ⛔ 64 px IS A TOUCH TARGET, NOT A TEXT HEIGHT. The field and the Send
     * button are both 48 high inside it with 8 px of air above and below; the
     * tab bar's own buttons are 40, and this one has to be hit with a thumb
     * while the other hand is on a key. */
    s_type_bar = lv_obj_create(s_right_pane);
    lv_obj_remove_style_all(s_type_bar);
    lv_obj_set_size(s_type_bar, RIGHT_W, JS8_TYPE_H);
    lv_obj_set_pos(s_type_bar, 0, JS8_TYPE_Y);
    lv_obj_set_style_bg_color(s_type_bar, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_type_bar, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_type_bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_type_bar, LV_OBJ_FLAG_HIDDEN);   /* js8_tabs_apply decides */

    s_type_ta = lv_textarea_create(s_type_bar);
    lv_textarea_set_one_line(s_type_ta, true);
    lv_textarea_set_max_length(s_type_ta, 160);
    lv_textarea_set_placeholder_text(s_type_ta, "Free text to send...");
    lv_obj_set_size(s_type_ta, 740, 48);
    lv_obj_set_pos(s_type_ta, 8, 8);
    lv_obj_set_style_text_font(s_type_ta, &lv_font_montserrat_24, 0);
    /* ⭐ Registers the textarea with the physical-keyboard bridge, which is
     * what makes a BLE or snap-on keystroke land here. Same call every other
     * field in the project uses - see ui_theme_style_textarea(). */
    ui_theme_style_textarea(s_type_ta);
    /* ⛔ CLICKED, not FOCUSED - see type_ta_cb()'s own comment for why. */
    lv_obj_add_event_cb(s_type_ta, type_ta_cb,       LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_type_ta, type_ta_ready_cb, LV_EVENT_READY,   NULL);

    {
        lv_obj_t *b = lv_btn_create(s_type_bar);
        lv_obj_set_size(b, 196, 48);
        lv_obj_set_pos(b, 756, 8);
        lv_obj_set_style_radius(b, 6, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(JS8_BTN_HEX), 0);
        lv_obj_set_style_border_color(b, lv_color_hex(JS8_ACCENT_HEX), 0);
        lv_obj_set_style_pad_hor(b, 0, 0);
        lv_obj_add_event_cb(b, type_send_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, "Send");
        lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_width(l, 196);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
}

void ft8_screen_view_init(lv_obj_t *parent)
{
    styles_init();

    s_container = lv_obj_create(parent);
    lv_obj_set_size(s_container, MID_W, MID_H);
    lv_obj_set_pos(s_container, 0, MID_Y);
    lv_obj_set_style_bg_color(s_container, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(s_container, 0, 0);
    lv_obj_set_style_radius(s_container, 0, 0);
    lv_obj_set_style_pad_all(s_container, 0, 0);
    lv_obj_clear_flag(s_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_container, LV_OBJ_FLAG_HIDDEN);

    // Thin separator where the FT8 view meets the bottom bar - the same
    // 1 px grey the panadapter draws between the frequency-axis band and the
    // waterfall (RGB565 0x4208 there = 0x404040 here). Bottom edge of the
    // container, so it spans both panes and stays put in FT4 too. Created
    // here but FOREGROUNDED at the end of init: LVGL paints children in
    // creation order and both panes are full-height, so they cover it.
    lv_obj_t *sep = lv_obj_create(s_container);
    lv_obj_remove_style_all(sep);
    lv_obj_set_size(sep, MID_W, 1);
    lv_obj_set_pos(sep, 0, MID_H - 1);
    lv_obj_set_style_bg_color(sep, lv_color_hex(0x404040), 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    lv_obj_clear_flag(sep, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sep, LV_OBJ_FLAG_CLICKABLE);

    s_left_pane = lv_obj_create(s_container);
    lv_obj_set_size(s_left_pane, LEFT_W, MID_H);
    lv_obj_set_pos(s_left_pane, 0, 0);
    lv_obj_set_style_bg_color(s_left_pane, lv_color_hex(0x101018), 0);
    lv_obj_set_style_border_width(s_left_pane, 0, 0);
    lv_obj_set_style_radius(s_left_pane, 0, 0);
    lv_obj_set_style_pad_top(s_left_pane, 8, 0);     // #4: 50% less space over MODE: FT8
    lv_obj_set_style_pad_bottom(s_left_pane, 16, 0);
    lv_obj_set_style_pad_left(s_left_pane, 16, 0);
    lv_obj_set_style_pad_right(s_left_pane, 16, 0);
    lv_obj_clear_flag(s_left_pane, LV_OBJ_FLAG_SCROLLABLE);

    s_lbl_mode = lv_label_create(s_left_pane);
    // Reflect the current FT8/FT4 sub-mode flag (not always FT8) so the label
    // stays truthful if the screen is rebuilt while FT4 is selected.
    const ft8_op_mode_t init_mode = ft8_op_mode_get();
    lv_label_set_text(s_lbl_mode, mode_label(init_mode));
    lv_obj_set_style_text_color(s_lbl_mode, lv_color_hex(mode_accent_hex(init_mode)), 0);
    lv_obj_set_style_text_font(s_lbl_mode, &lv_font_montserrat_48, 0);
    lv_obj_set_pos(s_lbl_mode, 0, 0);

    // s_btn_freq is purely visual (background/border/label). It is NOT a
    // click target: it's nested under s_container/s_left_pane, while
    // ui_init()'s top-bar Band/Mode/BW/Freq/Zoom hit-zones (hit_zones[] in
    // ui.c) are direct children of the screen, created AFTER this and each
    // explicitly lv_obj_move_foreground()'d. LVGL hit-tests direct children
    // of a common parent in reverse creation order before ever descending
    // into a sibling's subtree, so those screen-level hit-zones win every
    // tap here regardless of any move_foreground() applied *inside*
    // s_left_pane - moving s_btn_freq forward only reorders it among its
    // own siblings, it can never out-rank a sibling of s_container itself.
    // The real click target is s_btn_freq_hit below, a separate object
    // created directly on `parent` (the screen) so it competes at the same
    // tree level as those hit-zones and can be foregrounded over them.
    s_btn_freq = lv_btn_create(s_left_pane);
    lv_obj_set_size(s_btn_freq, 288, 60);
    lv_obj_set_pos(s_btn_freq, 0, 55);
    lv_obj_set_style_bg_color(s_btn_freq, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_border_width(s_btn_freq, 1, 0);
    lv_obj_set_style_border_color(s_btn_freq, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_radius(s_btn_freq, 8, 0);
    lv_obj_set_style_pad_all(s_btn_freq, 8, 0);
    lv_obj_clear_flag(s_btn_freq, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *freq_lbl = lv_label_create(s_btn_freq);
    lv_label_set_text(freq_lbl, "Preset: ---.---.---");
    lv_obj_set_style_text_color(freq_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(freq_lbl, &lv_font_montserrat_28, 0);
    lv_obj_center(freq_lbl);

    /* Band hopping's second line (child 1 - child 0 stays the main label,
     * which three older lookups address by index). Hidden until hopping is
     * on; preset_button_paint() owns it. 272 px = the button's content
     * width; a long reason is cut with "..." rather than wrapping. */
    s_lbl_hop_line = lv_label_create(s_btn_freq);
    lv_label_set_text(s_lbl_hop_line, "");
    lv_obj_set_width(s_lbl_hop_line, 272);
    lv_label_set_long_mode(s_lbl_hop_line, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_lbl_hop_line, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_lbl_hop_line, &lv_font_montserrat_18, 0);
    lv_obj_align(s_lbl_hop_line, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_flag(s_lbl_hop_line, LV_OBJ_FLAG_HIDDEN);

    // Screen-level hit target, sized/positioned to exactly cover s_btn_freq's
    // own screen rect: s_left_pane sits at screen (0, MID_Y) with pad_top=8/
    // pad_left=16, s_btn_freq is offset (0,55) within that padded content
    // box, so its screen rect is x:16..321, y:(MID_Y+8+55)..(+60) = +63..+123
    // i.e. y:(MID_Y+63)..(MID_Y+123). Kept in sync manually with the
    // s_btn_freq geometry above - if that ever moves, update this too.
    s_btn_freq_hit = lv_obj_create(parent);
    lv_obj_set_size(s_btn_freq_hit, 288, 60);
    lv_obj_set_pos(s_btn_freq_hit, 16, MID_Y + 63);
    lv_obj_set_style_bg_opa(s_btn_freq_hit, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_btn_freq_hit, 0, 0);
    lv_obj_clear_flag(s_btn_freq_hit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_btn_freq_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_btn_freq_hit, LV_OBJ_FLAG_HIDDEN);  // shown only while FT8 is active
    lv_obj_add_event_cb(s_btn_freq_hit, ft8_freq_label_clicked_cb, LV_EVENT_CLICKED, NULL);

    /* The MODE label's own screen-level click target - the JS8 submode
     * picker. Same arrangement and the same reason as s_btn_freq_hit above.
     * s_left_pane sits at screen (0, MID_Y) with pad_top 8 / pad_left 16 and
     * s_lbl_mode is at (0,0) inside that padded box, so the label starts at
     * screen (16, MID_Y+8). The height stops at MID_Y+60 so it stays clear of
     * s_btn_freq_hit, which begins at MID_Y+63. Kept in sync by hand with the
     * s_lbl_mode geometry below - if that moves, move this.
     *
     * Hidden here and shown only by mode_label_repaint(), which is the one
     * place that knows whether the sub-mode is JS8. */
    s_lbl_mode_hit = lv_obj_create(parent);
    lv_obj_set_size(s_lbl_mode_hit, 288, 52);
    lv_obj_set_pos(s_lbl_mode_hit, 16, MID_Y + 8);
    lv_obj_set_style_bg_opa(s_lbl_mode_hit, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_lbl_mode_hit, 0, 0);
    lv_obj_clear_flag(s_lbl_mode_hit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_lbl_mode_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_lbl_mode_hit, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_lbl_mode_hit, submode_popup_open, LV_EVENT_CLICKED, NULL);

    // UTC clock removed — it's in the center bottom bar already

    s_lbl_count = lv_label_create(s_left_pane);
    lv_label_set_text(s_lbl_count, "Slot: -- s");
    lv_obj_set_style_text_color(s_lbl_count, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(s_lbl_count, &lv_font_montserrat_24, 0);
    lv_obj_set_pos(s_lbl_count, 0, 120);  // #2: 50% less space under Preset label

    // Tiny countdown bar to the right of "EVEN/ODD  N s", counting down
    // from full (start of slot) to empty (end of slot). Range is in ms so the
    // fast t_slotbar_cb tick can glide it smoothly; colour set in t_clock_cb.
    s_bar_slot = lv_bar_create(s_left_pane);
    lv_obj_set_size(s_bar_slot, 140, 8);
    lv_obj_set_pos(s_bar_slot, 140, 131);
    lv_obj_set_style_radius(s_bar_slot, 2, 0);
    lv_obj_set_style_bg_color(s_bar_slot, lv_color_hex(0x303044), 0);
    lv_obj_set_style_border_width(s_bar_slot, 0, 0);
    lv_bar_set_range(s_bar_slot, 0, 15000);
    lv_bar_set_value(s_bar_slot, 15000, LV_ANIM_OFF);

    // Mini occupancy strip, directly under the slot countdown (see the
    // s_mini_strip declaration for why it's here). 52 cells across the full
    // 288 px pane width works out at 5-6 px each: too fine to touch, which is
    // fine - it's a picture, and the tone picker below is where you act on it.
    // Cell edges are computed by proportion (i*W/N) rather than a fixed width,
    // so the row fills the pane exactly with no ragged right end.
    {
        const int n_max = (FT8_TX_TONE_MAX_HZ - FT8_TX_TONE_MIN_HZ) / FT8_TX_TONE_STEP_HZ;
        s_mini_n_slots = (n_max > MINI_SLOTS_MAX) ? MINI_SLOTS_MAX : n_max;

        s_mini_strip = lv_obj_create(s_left_pane);
        lv_obj_set_size(s_mini_strip, MINI_STRIP_W, MINI_STRIP_H);
        lv_obj_set_pos(s_mini_strip, 0, 149);   // 5 px clear of the countdown bar above
        lv_obj_set_style_bg_color(s_mini_strip, lv_color_hex(0x11141a), 0);
        lv_obj_set_style_bg_opa(s_mini_strip, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(s_mini_strip, lv_color_hex(0x555555), 0);
        lv_obj_set_style_border_width(s_mini_strip, 1, 0);
        lv_obj_set_style_radius(s_mini_strip, 2, 0);
        lv_obj_set_style_pad_all(s_mini_strip, 0, 0);
        lv_obj_clear_flag(s_mini_strip, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(s_mini_strip, LV_OBJ_FLAG_CLICKABLE);

        // Two rows in the same 26 px: EVEN on top, ODD below, a 2 px seam
        // between. 16 px of the width goes to the E/O letters on the right so a
        // glance says which row is which - the colours already match the slot
        // countdown and the per-row E/O column (steel blue / warm orange).
        const int lbl_w   = 24;
        const int cells_w = MINI_STRIP_W - lbl_w;
        const int row_h   = (MINI_STRIP_H - 2) / 2 - 2;   // 10 px each
        for (int row = 0; row < 2; row++) {
            int y = 2 + row * (row_h + 2);
            lv_obj_t **cells = row ? s_mini_cells_o : s_mini_cells_e;
            uint8_t   *prev  = row ? s_mini_prev_o  : s_mini_prev_e;
            for (int i = 0; i < s_mini_n_slots; i++) {
                int x0 = (i * cells_w) / s_mini_n_slots;
                int x1 = ((i + 1) * cells_w) / s_mini_n_slots;
                lv_obj_t *c = lv_obj_create(s_mini_strip);
                lv_obj_set_size(c, (x1 - x0) - 1, row_h);
                lv_obj_set_pos(c, x0, y);
                lv_obj_set_style_bg_color(c, lv_color_hex(FT8_TONE_COL_UNKNOWN), 0);
                lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(c, 0, 0);
                lv_obj_set_style_radius(c, 1, 0);
                lv_obj_set_style_pad_all(c, 0, 0);
                lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
                cells[i] = c;
                prev[i]  = MINI_C_UNKNOWN;
            }
            // The letter lives in a row-sized box and is CENTRED in it, rather
            // than positioned by hand: a 20 px font has a ~25 px line box, so a
            // hand-placed label would hang into the row below (or off the
            // bottom of the strip). Centring puts the cap height inside the row
            // and the box clips the rest.
            lv_obj_t *tagbox = lv_obj_create(s_mini_strip);
            lv_obj_set_size(tagbox, lbl_w, row_h);
            lv_obj_set_pos(tagbox, cells_w, y);
            lv_obj_set_style_bg_opa(tagbox, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(tagbox, 0, 0);
            lv_obj_set_style_pad_all(tagbox, 0, 0);
            lv_obj_clear_flag(tagbox, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(tagbox, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t *tag = lv_label_create(tagbox);
            lv_obj_set_style_text_font(tag, &lv_font_montserrat_20, 0);
            lv_obj_set_style_text_color(tag,
                lv_color_hex(row ? 0xFFA040 : 0x8AB4F8), 0);   // ODD orange / EVEN blue
            lv_obj_clear_flag(tag, LV_OBJ_FLAG_CLICKABLE);
            lv_label_set_text(tag, row ? "O" : "E");
            lv_obj_center(tag);

            // "No RX while TX'ing" overlay, on top of the cells (created after
            // them, so it paints last) - hidden until mini_paint() has a reason
            // to show it. Boxed and centred the same way the E/O tag is, so a
            // 14 px font sits mid-row instead of hanging off its top edge.
            lv_obj_t *notebox = lv_obj_create(s_mini_strip);
            lv_obj_set_size(notebox, cells_w, row_h);
            lv_obj_set_pos(notebox, 0, y);
            lv_obj_set_style_bg_opa(notebox, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(notebox, 0, 0);
            lv_obj_set_style_pad_all(notebox, 0, 0);
            lv_obj_clear_flag(notebox, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(notebox, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_flag(notebox, LV_OBJ_FLAG_HIDDEN);
            lv_obj_t *note = lv_label_create(notebox);
            lv_obj_set_style_text_font(note, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_color(note, lv_color_hex(0xcccccc), 0);
            lv_obj_clear_flag(note, LV_OBJ_FLAG_CLICKABLE);
            lv_label_set_text(note, "No RX while TX'ing");
            lv_obj_center(note);
            if (row) s_mini_note_o = notebox; else s_mini_note_e = notebox;
        }
    }

    // TX row below the mini strip: [TXCQ <parity>] [TX <n> Hz].
    // Left cell cycles the CQ slot-parity preference (see update_parity_btns);
    // right cell shows the TX tone and opens the picker. The tone used to be a
    // half-height chip sharing the "Active: N" line further down, and was hidden
    // whenever nothing was running - which made the number you transmit on
    // invisible exactly when you were choosing it. Up here it is a permanent
    // control in the grid, next to the other thing that decides how a CQ goes
    // out (operator, 2026-07-29).
    s_btn_parity = lv_btn_create(s_left_pane);
    lv_obj_set_size(s_btn_parity, 140, 52);
    lv_obj_set_pos(s_btn_parity, 0, 197);
    lv_obj_set_style_bg_color(s_btn_parity, lv_color_hex(0x303044), 0);
    lv_obj_set_style_border_width(s_btn_parity, 0, 0);
    lv_obj_set_style_radius(s_btn_parity, 8, 0);
    lv_obj_set_style_pad_all(s_btn_parity, 0, 0);
    lv_obj_add_event_cb(s_btn_parity, parity_btn_cb, LV_EVENT_CLICKED, NULL);
    s_lbl_parity = lv_label_create(s_btn_parity);
    lv_label_set_text(s_lbl_parity, "TXCQ ANY");
    lv_obj_set_style_text_color(s_lbl_parity, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(s_lbl_parity, &lv_font_montserrat_20, 0);
    lv_obj_center(s_lbl_parity);

    update_parity_btns();  // sync label+colour to the saved setting

    // TX tone. Border (not fill) carries the hold state - see t_clock_cb - so
    // the fill stays distinct from the parity button's three meaningful fills.
    s_btn_tx_tone = lv_btn_create(s_left_pane);
    lv_obj_set_size(s_btn_tx_tone, 140, 52);
    lv_obj_set_pos(s_btn_tx_tone, 148, 197);
    lv_obj_set_style_bg_color(s_btn_tx_tone, lv_color_hex(0x263040), 0);
    lv_obj_set_style_border_color(s_btn_tx_tone, lv_color_hex(UI_COLOR_PRIMARY), 0);
    lv_obj_set_style_border_width(s_btn_tx_tone, 2, 0);
    lv_obj_set_style_radius(s_btn_tx_tone, 8, 0);
    lv_obj_set_style_pad_all(s_btn_tx_tone, 0, 0);
    lv_obj_add_event_cb(s_btn_tx_tone, tx_tone_btn_cb, LV_EVENT_CLICKED, NULL);
    s_lbl_tx_tone = lv_label_create(s_btn_tx_tone);
    lv_label_set_text(s_lbl_tx_tone, "TX -- Hz");
    lv_obj_set_style_text_color(s_lbl_tx_tone, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(s_lbl_tx_tone, &lv_font_montserrat_20, 0);
    lv_obj_center(s_lbl_tx_tone);

    // Filter / ADIF-log — side by side, each half the old full-width Filter
    // button (140 px, 8 px gap). ADIF-log was a long-press on "Active: N"
    // (field feedback: hard to land a long-press reliably) - a dedicated
    // button is a much easier target. Same white text as Filter; ADIF-log
    // gets a darker blue fill to read as the secondary of the pair.
    s_btn_filter = lv_btn_create(s_left_pane);
    lv_obj_set_size(s_btn_filter, 140, 60);
    lv_obj_set_pos(s_btn_filter, 0, 257);  // 8 px below the TX row (uniform grid gap)
    lv_obj_set_style_bg_color(s_btn_filter, lv_color_hex(UI_COLOR_PRIMARY), 0);  // pale blue
    lv_obj_set_style_border_color(s_btn_filter, lv_color_hex(UI_COLOR_PRIMARY_BORDER), 0);
    lv_obj_set_style_border_width(s_btn_filter, 2, 0);
    lv_obj_set_style_radius(s_btn_filter, 8, 0);
    lv_obj_add_event_cb(s_btn_filter, filter_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *filter_lbl = lv_label_create(s_btn_filter);
    // Was "Filter" - Roy KI0ER pointed out the modal it opens holds real
    // behaviour toggles (auto-work pileup, grey-listing) that aren't
    // filters at all, and that an active-vs-inactive colour idea (Dirk
    // DK7CVD's suggestion) wouldn't help anyway since most operators
    // running FT8 seriously have at least one setting on permanently - the
    // button would just always read as "active" and signal nothing. The
    // name was simply inaccurate; fixing that is the real improvement.
    lv_label_set_text(filter_lbl, "Options");
    lv_obj_set_style_text_color(filter_lbl, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(filter_lbl, &lv_font_montserrat_24, 0);
    lv_obj_center(filter_lbl);

    s_btn_adif = lv_btn_create(s_left_pane);
    lv_obj_set_size(s_btn_adif, 140, 60);
    lv_obj_set_pos(s_btn_adif, 148, 257);
    lv_obj_set_style_bg_color(s_btn_adif, lv_color_hex(0x163d5e), 0);  // darker blue
    lv_obj_set_style_border_color(s_btn_adif, lv_color_hex(UI_COLOR_PRIMARY_BORDER), 0);
    lv_obj_set_style_border_width(s_btn_adif, 2, 0);
    lv_obj_set_style_radius(s_btn_adif, 8, 0);
    // SHORT_CLICKED (not CLICKED) so a long-press doesn't also fire the short
    // action; long-press is the always-available ADIF-log path (see cbs above).
    lv_obj_add_event_cb(s_btn_adif, adif_or_pileup_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(s_btn_adif, adif_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_t *adif_lbl = lv_label_create(s_btn_adif);
    lv_label_set_text(adif_lbl, "ADIF-log");
    lv_obj_set_style_text_color(adif_lbl, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(adif_lbl, &lv_font_montserrat_24, 0);
    lv_obj_center(adif_lbl);

    // "ME:xxxx" label removed — callsign/grid now shown compactly under MODE

    // v0.12.0: "Call CQ" - opens the TX confirmation modal pre-filled with
    // a CQ message at the conventional default audio tone. Coloured the
    // same green as the modal's "Transmit" / identity modal's "Save"
    // buttons - this app's established "primary action" colour - tying
    // the two steps of the flow together visually.
    s_btn_cq = lv_btn_create(s_left_pane);
    lv_obj_set_size(s_btn_cq, 288, 60);
    lv_obj_set_pos(s_btn_cq, 0, 325);
    lv_obj_set_style_bg_color(s_btn_cq, lv_color_hex(0x2e8b3a), 0);
    lv_obj_set_style_border_color(s_btn_cq, lv_color_hex(0x4caf50), 0);
    lv_obj_set_style_border_width(s_btn_cq, 2, 0);
    lv_obj_set_style_radius(s_btn_cq, 8, 0);
    // Short tap = transmit the selected preset; long-press = edit presets.
    // SHORT_CLICKED (not CLICKED) so a long-press doesn't also fire a TX.
    lv_obj_add_event_cb(s_btn_cq, cq_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(s_btn_cq, cq_btn_long_press_cb, LV_EVENT_LONG_PRESSED, NULL);
    s_cq_lbl = lv_label_create(s_btn_cq);
    lv_label_set_long_mode(s_cq_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_cq_lbl, 270);
    lv_obj_set_style_text_align(s_cq_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_cq_lbl, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(s_cq_lbl, &lv_font_montserrat_24, 0);
    lv_obj_center(s_cq_lbl);
    ft8_screen_view_refresh_cq_label();  // show the active CQ message

    /* ⛔ THE "Free text" BUTTON WAS HERE AND IS GONE - T14.
     *
     * 140x52 at (0,197) in the left pane, opening the modal composer. Ryan
     * KK6DZB asked for it to go when the type box arrived, and he was right:
     * a button that opens a box to type in is one step more than a box to
     * type in. The modal it opened is still built - see type_ta_cb() for the
     * one case that still needs it.
     *
     * ⚠ ITS CELL IS FREE AGAIN. (0,197) 140x52 is the TXCQ parity button's
     * slot, which is hidden in JS8, so the cell is empty in JS8 and occupied
     * in FT8/FT4 exactly as it was before the button existed. */


    // "Active: N" removed (operator, 2026-07-29: not useful information) - the
    // status text below moved up into the line it occupied, which is the label
    // that actually needs the room, since it wraps and changes several times a
    // slot.

    // TX state indicator - hidden while idle; amber/armed or red/active,
    // tap to cancel/abort. See t_clock_cb (1 Hz refresh: state, colour,
    // countdown text) and tx_indicator_tap_cb (the tap action itself).
    s_lbl_counts = lv_label_create(s_left_pane);
    lv_label_set_text(s_lbl_counts, "");
    lv_obj_set_style_text_color(s_lbl_counts, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(s_lbl_counts, &lv_font_montserrat_18, 0);
    lv_obj_set_pos(s_lbl_counts, 0, 395);

    s_lbl_tx = lv_label_create(s_left_pane);
    lv_label_set_text(s_lbl_tx, "");
    lv_obj_set_style_text_font(s_lbl_tx, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_tx, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_label_set_long_mode(s_lbl_tx, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_lbl_tx, 288);
    lv_obj_set_pos(s_lbl_tx, 0, 421);   // below the two counts
                                        // ⛔ NOTHING MOVES THIS ANY MORE. The comment used
                                        // to say js8_tabs_apply() shifted it to 461 in JS8
                                        // for the Free text button; that was already stale
                                        // (the button moved instead, 2026-10-11) and T14
                                        // deleted the button outright.

    // Live TX PWR/SWR line. Separate label (cyan) aligned just under s_lbl_tx:
    // LVGL v9 dropped in-label recolor markup, so a distinct colour from the
    // red "TRANSMITTING" text needs its own object. Hidden unless transmitting.
    s_lbl_tx_pswr = lv_label_create(s_left_pane);
    lv_label_set_text(s_lbl_tx_pswr, "");
    lv_obj_set_style_text_font(s_lbl_tx_pswr, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_tx_pswr, lv_palette_main(LV_PALETTE_CYAN), 0);
    lv_obj_add_flag(s_lbl_tx_pswr, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_lbl_tx, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_lbl_tx, tx_indicator_tap_cb, LV_EVENT_CLICKED, NULL);

    // Manual QSO override buttons — Re-send / RR73 / 73 / Pause.
    // Hidden when IDLE/CQ/DONE; shown during active exchange (WAIT_RPT/ROGER/RR73).
    // Sized to fill the left pane's full usable width (288px after padding)
    // and given more height - the original 91x44 buttons were cramped for
    // big-finger field use.
    {
        // FOUR buttons on ONE row. Re-send carries two lines ("Re-send" plus
        // "JO45"/"-07") so it keeps the most width; the other three are sized to
        // their own text at font 20.
        //
        // ⛔ DO NOT put a second row under this one. The pane's content height is
        // MID_H(624) - pad_top(8) - pad_bottom(16) = 600, and this row already
        // occupies 540..604. Pause originally went in at y=610 and was therefore
        // OFF THE PANE ENTIRELY - shipped in v1.16.0, announced, and Randy N4OPI
        // reported it missing because it was never drawn. Anything else added here
        // has to come out of this row's 288 px, not out of space below it.
        //
        // ⭐ ALL FOUR EXACTLY THE SAME SIZE, AND PARENTED TO s_container, NOT
        // THE LEFT PANE.
        //
        // Two problems fixed together. Sizing each button to its own text
        // (104/58/44/64) made them unequal and small - "73" was 44 px - and the
        // operator could not reliably hit them. And the pane's 16 px side
        // padding wasted 32 px of a 320 px column on a row that wants every
        // pixel.
        //
        // s_container has pad_all 0 and sits at the screen's left edge, so
        // hanging the row off it gives the full width: x = 0 is the edge of the
        // glass, and 316 stops 4 px short of the decode list at LEFT_W(320), as
        // asked for. y shifts 540 -> 548 because the PANE's pad_top(8) no longer
        // applies. Height 64 ends at 612, inside MID_H(624) with room to spare,
        // where the old row ran 4 px past the pane's content box.
        //
        // 76*4 + 4*3 = 316, exactly.
        //
        // ⛔ SKIP (T43, Randy N4OPI) IS IN THE BROWSER ONLY, AND THIS ROW IS
        // WHY. A fifth button here means bw = (316 - 4*4)/5 = 60 px, and the
        // history above is three failed attempts to make a label fit by
        // changing the size instead of the word - "Re-send" at 76 px, then
        // "Resend", then font 18 which shrank the other three for one
        // button's problem. "Again" fits 76 px with room to spare; whether it
        // fits 60 is a PIXEL question and has to be measured on the glass, not
        // counted in characters. Randy asked for the web UI and that is what
        // shipped. Do not resize this row from a guess.
        //
        // ⛔ THE LABEL, NOT THE FONT, IS WHAT HAD TO GIVE. "Re-send" did not fit
        // 76 px, so I shortened it to "Resend" - still too wide - then dropped
        // the font to 18, which shrank the OTHER THREE for a problem only the
        // first button had, and "Resend" was clipped anyway. Two wrong fixes in
        // a row because I kept adjusting size instead of the word.
        //
        // All four are font 20. The first button says "Again", which fits with
        // room to spare and still reads correctly whatever the message is - it
        // re-sends the CURRENT one, which may be a grid rather than a report, so
        // "RPT" would have been wrong in WAIT_RPT.
        //
        // Every label is also width-constrained to the button, so a future label
        // that is too wide wraps inside its own button instead of centring
        // itself over the edge of the screen - which is what made this visible
        // only on the leftmost button.
        /* Recall line (#27.1): same place as this row, shown only while the
         * row is hidden. 288 x 52 at font 20 - two lines; "Re-call if free -
         * tap to cancel" is 282 px (tools/measure_label.py), and LONG_DOT ends
         * the call list with "..." rather than spilling past the pane.
         * x = 16, the left pane's padding: at x = 0 (where the buttons sit,
         * which have their own inner padding) the first letter was cut by the
         * edge of the glass - seen in a bench1 screenshot, 2026-12-01. */
        s_lbl_recall = lv_label_create(s_container);
        lv_obj_set_size(s_lbl_recall, 288, 52);
        lv_obj_set_pos(s_lbl_recall, 16, 552);
        lv_label_set_long_mode(s_lbl_recall, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(s_lbl_recall, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(s_lbl_recall, lv_color_hex(0xFFA040), 0);
        lv_label_set_text(s_lbl_recall, "");
        lv_obj_add_flag(s_lbl_recall, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_lbl_recall, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(s_lbl_recall, recall_cancel_tap_cb, LV_EVENT_CLICKED, NULL);

        const int bh = 64, gap = 4, bw = 76, by = 548;
        int x = 0;
        struct { const char *lbl; uint32_t col; lv_event_cb_t cb; lv_obj_t **ptr; } btns[] = {
            { "Again",  0x604010, override_resend_cb, &s_btn_override_resend },
            { "RR73",   0x1a5090, override_rr73_cb,   &s_btn_override_rr73   },
            { "73",     0x1e6028, override_73_cb,     &s_btn_override_73     },
            { "Pause",  0x8b6914, override_pause_cb,  &s_btn_override_pause  },
        };
        for (int j = 0; j < 4; j++) {
            lv_obj_t *b = lv_btn_create(s_container);
            lv_obj_set_size(b, bw, bh);
            lv_obj_set_pos(b, x, by);
            x += bw + gap;
            lv_obj_set_style_bg_color(b, lv_color_hex(btns[j].col), 0);
            lv_obj_set_style_radius(b, 4, 0);
            lv_obj_set_style_border_width(b, 0, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_add_event_cb(b, btns[j].cb, LV_EVENT_CLICKED, NULL);
            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, btns[j].lbl);
            lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
            lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
            // Bound the label to the button and centre the TEXT inside it. Both
            // are needed: lv_obj_center() only centres the label BLOCK, so a
            // block wider than the button straddles its edges, and a multi-line
            // label defaults to left-aligned, which left the report hanging
            // under the first letter instead of under the word.
            lv_obj_set_width(l, bw);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_center(l);
            // "Paused" is a character longer than "Pause" and this button is
            // only 76 px. CLIP rather than wrap: if it does not quite fit, a
            // clipped word inside its own button is recoverable and obvious,
            // where a wrapped one silently becomes two lines and looks broken.
            lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
            lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
            *btns[j].ptr = b;
            if (j == 0) s_lbl_resend = l;
            if (btns[j].ptr == &s_btn_override_pause) {
                s_lbl_pause = l;
                /* Icon-only and oversized - see the paint in the tick handler.
                   Set here so it survives every later set_text(). */
                lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
            }
        }
    }

    // Right pane
    s_right_pane = lv_obj_create(s_container);
    lv_obj_set_size(s_right_pane, RIGHT_W, MID_H);
    lv_obj_set_pos(s_right_pane, LEFT_W, 0);
    lv_obj_set_style_bg_color(s_right_pane, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(s_right_pane, 0, 0);
    lv_obj_set_style_radius(s_right_pane, 0, 0);
    lv_obj_set_style_pad_all(s_right_pane, 0, 0);
    lv_obj_clear_flag(s_right_pane, LV_OBJ_FLAG_SCROLLABLE);

    // Column header (shared styles)
    lv_obj_t *hdr = lv_obj_create(s_right_pane);
    s_col_hdr = hdr;
    lv_obj_set_size(hdr, RIGHT_W, 30);
    lv_obj_set_pos(hdr, 0, 0);
    lv_obj_add_style(hdr, &s_style_header, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    struct { const char *t; int x; int w; lv_text_align_t a; } cols[] = {
        { "SL",      COL_SLOT_X,    COL_SLOT_W,    LV_TEXT_ALIGN_LEFT  },
        { "CALL",    COL_CALL_X,    COL_CALL_W,    LV_TEXT_ALIGN_LEFT  },
        { "MESSAGE", COL_TEXT_X,    COL_MSG_W,     LV_TEXT_ALIGN_LEFT  },
        { "COUNTRY", COL_COUNTRY_X, COL_COUNTRY_W, LV_TEXT_ALIGN_LEFT  },
        { "SNR",     COL_SNR_X,     COL_SNR_W,     LV_TEXT_ALIGN_RIGHT },
        { "TONE",    COL_HZ_X,      COL_HZ_W,      LV_TEXT_ALIGN_RIGHT },
        { "DT",      COL_DT_X,      COL_DT_W,      LV_TEXT_ALIGN_RIGHT },
        { "KM",      COL_KM_X,      COL_KM_W,      LV_TEXT_ALIGN_RIGHT },
        { "AGE",     COL_AGE_X,     COL_AGE_W,     LV_TEXT_ALIGN_RIGHT },
    };
    for (int i = 0; i < (int)(sizeof cols / sizeof cols[0]); i++) {  // was 10 for 9 columns: a NULL-text label
        lv_obj_t *lbl = lv_label_create(hdr);
        lv_obj_add_style(lbl, &s_style_header_label, 0);
        lv_label_set_text(lbl, cols[i].t);
        lv_obj_set_width(lbl, cols[i].w);
        lv_obj_set_x(lbl, cols[i].x);
        lv_obj_set_style_text_align(lbl, cols[i].a, 0);
        if (cols[i].x == COL_KM_X) s_lbl_hdr_km = lbl;
    }

    // Scrolling list container
    s_list = lv_obj_create(s_right_pane);
    lv_obj_set_size(s_list, RIGHT_W, MID_H - 30);
    lv_obj_set_pos(s_list, 0, 30);
    lv_obj_set_style_bg_color(s_list, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_radius(s_list, 0, 0);
    lv_obj_set_style_pad_all(s_list, 0, 0);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);

    // Pre-allocate the row pool at boot, when ~199 KB internal heap is
    // free. See MAX_ROWS comment block for the beta3 rationale.
    size_t heap_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (!s_rows) {
        s_rows = heap_caps_calloc(MAX_ROWS, sizeof(row_widgets_t),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_rows) { ESP_LOGE(TAG, "no PSRAM for the row pool"); return; }
    }
    memset(s_rows, 0, (size_t)MAX_ROWS * sizeof(row_widgets_t));
    for (int i = 0; i < MAX_ROWS; i++) {
        build_row(i);
    }
    size_t heap_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    ESP_LOGI(TAG, "row pool built (%d rows, heap_i %u -> %u, delta %d B)",
             MAX_ROWS, (unsigned)heap_before, (unsigned)heap_after,
             (int)heap_after - (int)heap_before);

    /* Created after the right pane so they are drawn over it. */
    band_hop_btns_create(s_container, LEFT_W + 8, MID_H - BAND_HOP_BTN_H, &s_hop_btns,
                         hop_hold_cb, hop_next_cb);

    build_js8_tabs();
    js8_tabs_apply();

    s_t_refresh = lv_timer_create(t_refresh_cb, 500, NULL);
    s_t_clock   = lv_timer_create(t_clock_cb,  1000, NULL);
    s_t_slotbar = lv_timer_create(t_slotbar_cb,  50, NULL);

    // Both panes are full-height and were created after the bottom separator,
    // so they painted over it - lift it above every sibling now that they all
    // exist (LVGL z-order = child order within the parent).
    lv_obj_move_foreground(sep);

    ESP_LOGI(TAG, "FT8 view built (container %dx%d at y=%d, hidden)",
             MID_W, MID_H, MID_Y);
}

void ft8_screen_view_show(void)
{
    if (!s_container) return;
    lv_obj_clear_flag(s_container, LV_OBJ_FLAG_HIDDEN);
    s_refresh_pending = true;
    s_active = true;
    // FT8 mode has no spectrum to show and the tightest slot-timing budget in
    // the firmware - the web UI's 10 fps WS stream competes for the same
    // WiFi link as everything else, so pause it here the same way an
    // upload does (webserver_ws_set_paused). Resumed in hide() below.
    webserver_ws_set_paused(true);

    // ui_init() foregrounds the top-bar Band/Mode/BW/Freq/Zoom hit-zones
    // (each spanning the full 200px screen top, see hit_zones[] in ui.c) as
    // direct children of the screen, created AFTER ft8_screen_view_init()
    // builds s_container. Those hit-zones are screen-level siblings of
    // s_container, not descendants of it, so no amount of move_foreground()
    // *inside* s_container/s_left_pane can out-rank them - LVGL hit-tests a
    // parent's direct children in reverse creation order and descends into
    // the first match's subtree, so the hit-zones win every tap over the
    // whole s_container branch regardless of internal z-order. s_btn_freq_hit
    // is the real click target: also a direct child of the screen, so
    // foregrounding IT here makes it outrank those hit-zones.
    if (s_btn_freq_hit) {
        lv_obj_clear_flag(s_btn_freq_hit, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_btn_freq_hit);
    }

    /* The MODE label's hit target is shown by the same function that paints
     * the label, because the two have the same condition: it is a control
     * only while the sub-mode is JS8. */
    mode_label_repaint();

    // Own-call cache and grid-derived location are kept live in rebuild_list()
    // (runs every refresh cycle off the same settings_load_all() call), not
    // just here on screen entry - see the comment there for why.
    ESP_LOGI(TAG, "show");
}

void ft8_screen_view_hide(void)
{
    if (!s_container) return;
    lv_obj_add_flag(s_container, LV_OBJ_FLAG_HIDDEN);
    if (s_btn_freq_hit) lv_obj_add_flag(s_btn_freq_hit, LV_OBJ_FLAG_HIDDEN);
    if (s_lbl_mode_hit) lv_obj_add_flag(s_lbl_mode_hit, LV_OBJ_FLAG_HIDDEN);
    submode_popup_close();   /* never leave a picker over another screen */
    s_active = false;
    webserver_ws_set_paused(false);  // back to Panadapter - resume the WS spectrum stream
    ESP_LOGI(TAG, "hide");
}

lv_obj_t *ft8_screen_view_get_container(void)
{
    return s_container;
}

bool ft8_screen_view_is_active(void)
{
    return s_active;
}

void ft8_screen_view_request_refresh(void)
{
    s_refresh_pending = true;
}

/* ---- FT8/FT4 band hopping: the picker ------------------------------------
 * The window is ui/band_hop_picker.c, shared with WSPR. Offered: the radio's
 * own bands, read when the window opens (CAT answers ~17 s after boot). The
 * mask is shared by FT8 and FT4; FT4 has no 160 m or 60 m dial, so it skips
 * those (ft8_hop.c) - the hint says so rather than offering two lists. */
#define FT8_HOP_HINT \
    "Pick at least two bands. The radio moves to the next ticked band\n" \
    "when the stay ends. CQ, auto-answer and auto-work go with it, so\n" \
    "it TRANSMITS on every ticked band. A QSO finishes before a hop.\n" \
    "No hop with Hound on. FT4 skips 160 and 60."

static void ft8_hop_mask_changed(uint16_t mask)
{
    settings_set_ft8_hop_mask(mask);
    ft8_screen_view_refresh_preset();   /* the band line says what hops */
}

/* ---- the picker's right column: stay time and the CQ period while hopping ---
 * Operator, 2026-11-26: the stay is adjustable (1-30 min), and a CQ run either
 * keeps the TXCQ period for the whole stay (ANY) or calls EVEN in the 1st
 * half and ODD in the 2nd, so both periods of each band are covered. Both
 * are settings; these widgets only show them. Touch targets 96 px (~8 mm).
 * Pointers are NULLed when the window closes - the picker deletes them. */
static lv_obj_t *s_hop_dwell_lbl;
static lv_obj_t *s_hop_par_btn[2];      /* ANY, EVEN then ODD */

static void hop_extra_paint(void)
{
    if (s_hop_dwell_lbl) {
        int m = settings_get_ft8_hop_dwell_min();
        if (!ft8_hop_dwell_valid(m)) m = 2;
        lv_label_set_text_fmt(s_hop_dwell_lbl, "%d min", m);
    }
    /* Selected = steel blue, as the page's TXCQ EVEN; unselected = the raised
     * surface. */
    const bool split = settings_get_ft8_hop_cq_split();
    static const uint32_t on_col[2] = { 0x606078, UI_COLOR_PRIMARY_BORDER };
    for (int i = 0; i < 2; i++) {
        if (!s_hop_par_btn[i]) continue;
        const bool on = (i == 1) == split;
        lv_obj_set_style_bg_color(s_hop_par_btn[i],
            lv_color_hex(on ? on_col[i] : UI_COLOR_SURFACE_RAISED), 0);
        lv_obj_set_style_border_width(s_hop_par_btn[i], on ? 3 : 1, 0);
    }
}

static void hop_dwell_step_cb(lv_event_t *e)
{
    const int dir = (int)(intptr_t)lv_event_get_user_data(e);
    const uint8_t *ch;
    const int n = ft8_hop_dwell_choices(&ch);
    const int cur = settings_get_ft8_hop_dwell_min();
    int k = 1;                              /* index of 2 min, the default */
    for (int i = 0; i < n; i++) if (ch[i] == cur) k = i;
    k += dir;
    if (k < 0) k = 0;
    if (k >= n) k = n - 1;
    settings_set_ft8_hop_dwell_min(ch[k]);
    ESP_LOGI(TAG, "FT8 hop stay: %u min", (unsigned)ch[k]);
    hop_extra_paint();
    ft8_screen_view_refresh_preset();       /* the "next in m:ss" line */
}

static void hop_par_cb(lv_event_t *e)
{
    const bool split = (intptr_t)lv_event_get_user_data(e) != 0;
    settings_set_ft8_hop_cq_split(split);
    ESP_LOGI(TAG, "FT8 hop CQ period: %s", split ? "EVEN 1st half, ODD 2nd half" : "ANY (TXCQ)");
    hop_extra_paint();
    ft8_screen_view_refresh_preset();
}

static lv_obj_t *hop_extra_btn(lv_obj_t *parent, const char *txt, int x, int y, int w,
                               const lv_font_t *font, lv_event_cb_t cb, intptr_t ud)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, 96);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_center(l);
    return b;
}

static void hop_extra_title(lv_obj_t *parent, const char *txt, int y)
{
    lv_obj_t *t = lv_label_create(parent);
    lv_label_set_text(t, txt);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_26, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_COLOR_ACCENT_GOLD), 0);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, BAND_HOP_EXTRA_X, y);
}

static void ft8_hop_picker_extra(lv_obj_t *panel)
{
    const int x = BAND_HOP_EXTRA_X, y = BAND_HOP_EXTRA_Y;

    /* Laid out for the 1060 px window of ce7db1c7 (content ~1020 px, so the
     * column has 460 px from BAND_HOP_EXTRA_X). The old layout was for the
     * 1240 px window: "EVEN, then ODD" ended at 1082 px and the note at
     * 1120 px, both cut off, and the note sat under Done (seen on screen
     * 2026-11-26). Fonts match the WSPR column. The note moved under the
     * band grid on the left: 11 bands are 4 rows of 80 px, ending ~540. */
    hop_extra_title(panel, "Stay on each band", y);
    hop_extra_btn(panel, LV_SYMBOL_MINUS, x, y + 40, 96, &lv_font_montserrat_32, hop_dwell_step_cb, -1);
    s_hop_dwell_lbl = lv_label_create(panel);
    lv_obj_set_width(s_hop_dwell_lbl, 260);
    lv_obj_set_style_text_align(s_hop_dwell_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_hop_dwell_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_hop_dwell_lbl, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_align(s_hop_dwell_lbl, LV_ALIGN_TOP_LEFT, x + 96, y + 62);
    hop_extra_btn(panel, LV_SYMBOL_PLUS, x + 356, y + 40, 96, &lv_font_montserrat_32, hop_dwell_step_cb, +1);

    hop_extra_title(panel, "CQ period on each band", y + 160);
    static const char *const names[2] = { "ANY", "EVEN, then ODD" };
    s_hop_par_btn[0] = hop_extra_btn(panel, names[0], x, y + 200, 150, &lv_font_montserrat_28, hop_par_cb, 0);
    s_hop_par_btn[1] = hop_extra_btn(panel, names[1], x + 160, y + 200, 300, &lv_font_montserrat_28, hop_par_cb, 1);

    lv_obj_t *n = lv_label_create(panel);
    lv_label_set_text(n, "ANY: the TXCQ button decides for the whole stay.\n"
                         "EVEN, then ODD: 1st half EVEN, 2nd half ODD.");
    lv_obj_set_width(n, 620);               /* Done starts at ~820 px */
    lv_label_set_long_mode(n, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(n, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(n, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align(n, LV_ALIGN_TOP_LEFT, 0, y + 305);

    hop_extra_paint();
}

static void ft8_hop_picker_closed(void)
{
    s_hop_dwell_lbl = NULL;
    for (int i = 0; i < 2; i++) s_hop_par_btn[i] = NULL;
    ft8_screen_view_refresh_preset();
}

void ft8_screen_view_open_hop_picker(void)
{
    band_hop_choice_t ch[16];
    int n = 0;
    for (int i = 0; i < ft8_hop_band_count() && n < 16; i++) {
        const char *name = ft8_hop_band_name(i);
        if (!cat_radio_has_band(name)) continue;
        ch[n].name = name;
        ch[n].bit  = (uint8_t)i;
        n++;
    }
    /* The narrow getter, not settings_load_all(): taskLVGL - see ft8_hop.c. */
    band_hop_picker_open("Band hop (FT8/FT4)", FT8_HOP_HINT,
                         ch, n, settings_get_ft8_hop_mask(), ft8_hop_mask_changed,
                         ft8_hop_picker_closed, ft8_hop_picker_extra);
}
