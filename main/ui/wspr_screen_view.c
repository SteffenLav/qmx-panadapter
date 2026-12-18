/* The WSPR page. See wspr_screen_view.h and docs/wspr-ui-design.md. */

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "util/format_freq.h"   // #302
#include "lvgl.h"
#include "esp_attr.h"      /* EXT_RAM_BSS_ATTR on the row snapshot */

#include "ui.h"
#include "ui_theme.h"
#include "wspr_screen_view.h"
#include "band_hop_picker.h"
#include "wspr_spots.h"
#include "net/wsprnet.h"
#include "wspr_rx.h"
#include "cat.h"
#include "esp_heap_caps.h"
#include "util/dxcc.h"
#include "util/country.h"
#include "wspr_tx.h"
#include "ft8_tx.h"     /* the station SWR latch */
#include "wspr_sched.h"   /* TX cycles pick their hop band */
#include <math.h>
#include "esp_timer.h"
#include "storage/settings.h"
#include "adif/adif_log.h"   /* adif_log_band_for_freq() - for the PA line's watts figure */

/* Same re-declaration approach as wspr_rx.c/wspr_tx.c: power_cal_modal.h
 * also pulls in lvgl.h for its UI declarations, which this file already
 * includes anyway, but the function belongs to a different screen's modal -
 * re-declared rather than coupling this file to that one's header.
 * Definition in power_cal_modal.c. */
extern bool power_cal_watts_for_voltage(const char *band, uint16_t v_x10, uint16_t *out_w_x100);
extern int8_t power_cal_dbm_for_watts(uint16_t w_x100);

/* One narrow read per call, never settings_load_all() - this runs once per row
   on taskLVGL and that struct is kilobytes (CLAUDE.md lists four crashes from
   exactly that). Defined here, above every user: the best-DX panel needs it
   long before the row formatter does. */
static inline bool wspr_dist_in_miles(void) { return settings_get_distance_in_miles(); }
#include "wspr_sim.h"

/* JetBrains Mono, already compiled in for the QMX terminal page (#147). The
 * spot list is space-padded columns of short tokens, and in a PROPORTIONAL font
 * those do not line up - the header would sit visibly off its own rows. Reusing
 * the font that is already in the binary costs nothing and is the difference
 * between a table and a mess. It is also what the waterfall letter markers use
 * (#360), so a letter on the carpet and its letter in the S column below are
 * the same glyph at the same size. */
LV_FONT_DECLARE(qmx_mono_25);

/* Duplicated from ui.c / ft8_screen_view.c, which already each carry their own
 * copy. Following the existing pattern rather than introducing a shared header
 * as a side effect of adding a page - but all three must move together. */
#define TOP_BAR_H     60
#define BOTTOM_BAR_H  36

#define MID_Y   TOP_BAR_H
#define MID_H   (720 - TOP_BAR_H - BOTTOM_BAR_H)
#define MID_W   1280
/* ⭐ 372, NOT 320, TO FIT "MODE: WSPR" AT 48 pt. The header is ~336 px wide
 * and starts at x=16, so 320 left it running out of the panel and over the
 * waterfall. The operator accepted that overlap once ("the wf can run under
 * it") but only because the alternative offered then was a smaller font; given
 * a wider panel he would rather it simply fit. What the panel takes, the
 * decode table gives back - see ROW_FMT. */
#define LEFT_W  372

/* Rows the list can show at once. The pane is MID_H tall and a mono-25 row plus
 * line spacing is ~31 px, so 18 is a screenful including the cycle headers -
 * this is a screenful with the header - NOT the ring's capacity. Deliberately
 * bounded: the snapshot is copied onto the caller's buffer and this runs on
 * taskLVGL, where CLAUDE.md keeps a list of crashes caused by kB-scale locals
 * (the v0.20.1 pounce crash was an 11 KB array on exactly this task). */
/* Right-hand area, split as the operator asked: the captured window's
 * waterfall on top, the decode log underneath. */
#define RIGHT_X    (LEFT_W + 8)
#define RIGHT_W    (MID_W - RIGHT_X - 8)

/* ⭐ THE DECODE TABLE STARTS FURTHER LEFT THAN THE WATERFALL, and that is the
 * point rather than an oversight (operator, 2026-09-07: "there is plenty of
 * space left of the utc - not above, but leave that as is with the wf").
 *
 * LEFT_W cannot shrink: it is 372 so "MODE: WSPR" fits at 48 pt, and moving
 * RIGHT_X would drag the waterfall left with it. But NOTHING in the left pane
 * below the waterfall needs its full width, so the TABLE alone reclaims 60 px
 * - four characters at qmx_mono_25's exact 15.0 px advance - which is what
 * paid for the DT column. The lower-left widgets are narrowed to match
 * (EX_W_LOW) so nothing collides.
 *
 * ⛔ The waterfall and its axis keep RIGHT_X/RIGHT_W. Do not "tidy" these into
 * one pair of macros - they describe two different columns on purpose. */
/* 90, not 60: the extra 30 px is the `S` column and its separator (#360) - two
 * characters at qmx_mono_25's exact 15.0 px advance. The row was 63 of 63, so
 * there was nowhere else it could come from, and the operator named this as the
 * place: "there is still dead space enough on the right side of the WSPR
 * panel. We could easily cut out 30px or more and then just narrow the TX
 * button." EX_W_LOW is derived from this, and the TX button from EX_W_LOW, so
 * this one number moves all three. */
#define LIST_SHIFT 90
#define LIST_X     (RIGHT_X - LIST_SHIFT)
#define LIST_W     (RIGHT_W + LIST_SHIFT)
#define WF_Y       6
/* +25 % (operator, 2026-09-09), to carry the three minutes the ring now holds
 * without squeezing the rows. The decode list below is sized from
 * MID_H - LIST_Y, so it gives up exactly these 50 px and shows fewer rows -
 * which is fine, it has scrolled since it was built. */
#define WF_H       250
#define AXIS_Y     (WF_Y + WF_H + 2)
#define AXIS_H     22
#define LIST_Y     (AXIS_Y + AXIS_H + 8)

/* Rows RENDERED, not rows visible - the pane shows about a dozen and scrolls
 * through the rest, which is what the operator asked for ("like FT8/4"). 64 is
 * a quarter of the 256-entry ring: several screenfuls to scroll back through
 * without rendering a log nobody will reach. */
#define VIEW_ROWS  64

static lv_obj_t *s_container;
static lv_obj_t *s_lbl_title;
static lv_obj_t *s_lbl_dial;
static lv_obj_t *s_lbl_cycle;
static lv_obj_t *s_bar_cycle;
static lv_obj_t *s_lbl_status;
static lv_obj_t *s_lbl_heard;

static lv_obj_t *s_btn_dial;       /* opens the band picker; carries s_lbl_dial */
static lv_obj_t *s_btn_tx;

static lv_obj_t *s_lbl_tx;
static lv_obj_t *s_lbl_txi;        /* PA volts of the last burst - coloured by protection */
static lv_obj_t *s_lbl_txi2;       /* measured watts / SWR - cyan, as FT8 shows the same pair */
static lv_obj_t *s_lbl_tone;       /* TX tone: random, or the pinned value - tap to release */

/* ⛔ TWO LABELS, NOT ONE WITH TWO COLOURS. LVGL 9.2.2 dropped in-label recolor
 * markup, so a line that needs a colour of its own needs an object of its own -
 * the same conclusion ft8_screen_view.c reached for its live PWR/SWR line, and
 * qmx_term_view.c for its rows. */
#define WSPR_PA_TARGET_X10_UI 60   /* 6.0 V, mirroring wspr_rx.c's own target */

/* ⛔ THE TX BUTTON'S LABEL OUTGREW ITS BUTTON, AND THE PART THAT FELL OFF WAS
 * THE SAFETY WARNING.
 *
 * The button is EX_W_LOW - 24 = 226 px and the font was fixed at montserrat_28,
 * sized when the text was "TX  OFF" (~110 px, and the comment at the label's
 * creation still says so). Every string added since is longer:
 *
 *   "TX  OFF"                ~110 px   fits
 *   "TX  ON  next 2:59"      ~260 px   clipped at BOTH ends - operator, 2026-09-12
 *   "TX  ON AIR  FULL PWR"   ~300 px   "FULL PWR" invisible
 *   "TX  in 0:14  FULL PWR"  ~320 px   "FULL PWR" invisible
 *
 * The reported fault was the cosmetic one. The serious one is underneath it:
 * FULL PWR says the PA guard is off while WSPR keys the finals for 110 s in
 * every 120, and it was being clipped away in every single state where it
 * applies - i.e. exactly when it matters. "A protection whose absence is
 * invisible is a protection you cannot trust", as the comment that added it
 * says; a warning clipped off the end of a button is invisible.
 *
 * FULL PWR GOES ON ITS OWN LINE (operator, 2026-12-11): "TX ON next 3:37
 * FULL PWR" was wider than the button even at 18 pt, so stepping the font down
 * clipped it again at both ends. The fit below measures both lines.
 *
 * So the label MEASURES itself and steps the font down until it fits, rather
 * than anybody counting characters again. The short, common strings keep 28 pt
 * and look exactly as before; only the long ones shrink. A new string can never
 * silently lose its tail. */
static void tx_label_fit(const char *txt)
{
    if (!s_lbl_tx || !s_btn_tx || !txt) return;

    static const lv_font_t *const kFonts[] = {
        &lv_font_montserrat_28, &lv_font_montserrat_24,
        &lv_font_montserrat_20, &lv_font_montserrat_18,
    };
    /* Button width less its own horizontal padding, and then a little more:
     * a glyph that ends flush against the border reads as clipped even when
     * it is not. */
    const int32_t avail = lv_obj_get_width(s_btn_tx)
                        - lv_obj_get_style_pad_left(s_btn_tx, LV_PART_MAIN)
                        - lv_obj_get_style_pad_right(s_btn_tx, LV_PART_MAIN) - 8;

    const lv_font_t *chosen = kFonts[sizeof(kFonts) / sizeof(kFonts[0]) - 1];
    for (size_t i = 0; i < sizeof(kFonts) / sizeof(kFonts[0]); i++) {
        lv_point_t sz;
        lv_text_get_size(&sz, txt, kFonts[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= avail && sz.y <= lv_obj_get_height(s_btn_tx)) {
            chosen = kFonts[i];
            break;
        }
    }
    lv_obj_set_style_text_font(s_lbl_tx, chosen, 0);
    lv_obj_center(s_lbl_tx);
}

/* THE standard WSPR dial for each band - the whole list, not a range.
 *
 * WSPR lives in a 200 Hz sub-band per band, and a station outside it is heard
 * by nobody. A free-entry keypad would therefore hand the operator a way to be
 * silently wrong, which is the exact error class CLAUDE.md keeps recording; a
 * list of the real ones cannot be. These are USB dial frequencies - the
 * transmission itself sits ~1400-1600 Hz above each. */
/* The type and the radio-availability accessor live in the header now, because
 * the band-hop tick list needs the same table and the same filtering. */
static const wspr_band_t kBands[] = {
    { "160", 1836600u },
    { "80", 3568600u },
    /* ⛔ WAS 5287200, WHICH TRANSMITS OUT OF BAND IN ALL THREE REGIONS.
     *
     * Wolfgang DF1KZ, 2026-10-21: "this frequency is imho not allowed
     * everywhere in IARU Region1". Checked against this firmware's OWN
     * bandplan.c rather than taken on trust, and it is worse than he said -
     * a 5287200 dial emits at 5288600-5288800, and 60 m is
     * 5351500-5366500 (R1/R3) and 5330500-5366500 (R2). About 63 kHz below
     * the bottom of the band, in every region.
     *
     * ⭐ It is the ONLY band that was wrong. All ten others were checked the
     * same way and are inside the allocation in all three regions.
     *
     * 5364700 emits at 5366100-5366300, inside the allocation everywhere -
     * but only after bandplan.c's R1/R3 top edge was corrected from 5366.0 to
     * 5366.5; see the note there, because without it the right frequency
     * reads as illegal.
     *
     * ⚠ OPEN, and it needs a US operator: our R2_60 models a CONTINUOUS
     * 5330.5-5366.5 segment, where the US allocation is five discrete channels
     * (5332.0 / 5348.0 / 5358.5 / 5373.0 / 5405.0 kHz). 5366.2 is not one of
     * them, and neither was 5288.7 - so R2 is no worse than it was, and not
     * yet right. Do not call this closed for Region 2. */
    { "60", 5364700u },
    { "40", 7038600u },
    { "30", 10138700u },
    { "20", 14095600u },
    { "17", 18104600u },
    { "15", 21094600u },
    { "12", 24924600u },
    { "10", 28124600u },
    { "6", 50293000u },
};
#define N_BANDS ((int)(sizeof(kBands) / sizeof(kBands[0])))

const char *wspr_band_name_for_dial(uint32_t dial_hz)
{
    if (!dial_hz) return NULL;                    /* recorded before we kept it */
    for (int i = 0; i < N_BANDS; i++)
        if (kBands[i].dial_hz == dial_hz) return kBands[i].name;
    return NULL;                                  /* off-table dial - say nothing */
}

const wspr_band_t *wspr_bands(int *out_count)
{
    if (out_count) *out_count = N_BANDS;
    return kBands;
}

int wspr_bands_available(uint8_t *out, int max)
{
    if (!out || max <= 0) return 0;
    int nradio = 0;
    const cat_band_entry_t *radio = cat_get_band_list(&nradio);
    int n = 0;
    for (int i = 0; i < N_BANDS && n < max; i++) {
        if (nradio > 0) {
            int have = 0;
            for (int r = 0; r < nradio; r++)
                if (!strcmp(radio[r].name, kBands[i].name)) { have = 1; break; }
            if (!have) continue;
        }
        out[n++] = (uint8_t)i;
    }
    return n;
}

/* Up here rather than beside the first ESP_LOGI that used it: band hopping logs
 * the dial change it makes, and that code sits well above the old site. */
static const char *TAG = "wspr_view";

/* Duty is a CYCLING VALUE, per docs/wspr-ui-design.md: WSPR asks "what
 * fraction of slots", never "transmit now". 0 is a legitimate state - enabled
 * but silent - while setting up. */
/* kDuty[] is gone: the schedule is two plain counts now (transmit cycles,
 * receive cycles) with no option list to keep in step. See settings.h. */

/* Which kBands entries this radio can reach, in table order. Built when the
 * page is constructed and refreshed whenever CAT reports a band list, because
 * at boot the page can be built before the radio has answered. */
static uint8_t s_avail[16];
static int     s_navail;

/* The picker lists only the bands the radio has, so its selection index is into
 * s_avail[], never into kBands[] directly. Getting that wrong would silently
 * tune the wrong band. */
/* rebuild_dial_options() is GONE with the dropdown it filled. The band picker
 * composes its rows in bp_open() from the same kBands table and the same
 * format_freq_hz(), so a frequency-format change is picked up the next time it
 * is opened rather than needing the list rewritten in place (#302). */

/* #302: the band picker's option list is composed when the dropdown is built
   and never again, so a frequency-format change leaves it showing the
   punctuation it was created with - reported from the bench as "changing it
   does not change WSPR". Rebuilding the options is all it takes; the selected
   index is preserved because the order is unchanged. */
/* Declared here because the frequency-format hook below is the FIRST user and
   sits well above the picker's own code. */
static void bp_button_refresh(void);

void wspr_screen_view_freq_style_changed(void)
{
    /* The BUTTON carries the frequency now, and the picker's rows are composed
       fresh every time it opens - so a format change needs only the button
       repainting, and the list looks after itself. */
    bp_button_refresh();
}


/* ---- THE LOWER HALF OF THE LEFT PANEL ------------------------------------
 *
 * Everything below the TX buttons answers a question the decode list cannot:
 * how is the band DOING, rather than what did it just say.
 *
 *   BEST DX      - the furthest station this session. WSPR's whole point is
 *                  how far a few milliwatts got, and that answer otherwise
 *                  scrolls off the list within a few cycles.
 *   HISTORY      - stations per cycle, oldest left. A snapshot cannot tell an
 *                  opening band from a closing one; a row of bars can.
 *   WSPRNET      - what would be published, and whether it can be.
 *   BAND HOP     - which bands to rotate through, ticked off.
 *
 * All four read state that already exists. None of them measures anything new,
 * which is deliberate: this is presentation, and the measuring belongs in the
 * decoder where it can be validated against wsprd.
 */
#define EX_X      16
#define EX_W      (LEFT_W - 32)
/* ⛔ WIDGETS BELOW THE WATERFALL MUST BE NARROWER, because the decode table
 * reaches LIST_SHIFT px further left than the waterfall does (see LIST_X). The
 * table's left edge is LIST_X, so anything in this pane at that height has to
 * end before it. Everything ABOVE the table - the MODE header, the dial
 * dropdown, the cycle bar - keeps the full EX_W. */
#define EX_W_LOW  (EX_W - LIST_SHIFT)
/* ⭐ TX SITS AT THE BOTTOM AND EVERYTHING ELSE MOVED UP (Roy KI0ER, 2026-09-01:
 * the TX button "is still where you have to touch to switch to the Panadapter";
 * operator's call: "lets move it to the bottom then - and free up the space in
 * the middle of the panel").
 *
 * v1.10.5 shifted the button right, out of the 30 px edge-swipe strip, which
 * fixed the horizontal overlap Randy reported. It did not fix this one, because
 * the problem is VERTICAL: the button sat at y=258 in a 624 px panel, i.e.
 * across the middle, and the middle of the left edge is exactly where a hand
 * goes for the page-swipe grip. Being clear of the strip in x does not help if
 * the thumb lands there on the way past.
 *
 * At the bottom it is nowhere near the grip, and the three read-only extras -
 * BEST DX, the cycle history and the wsprnet line - move up into the space it
 * vacated, so the panel has no hole in the middle.
 *
 * ⚠ These three and the TX button's y must move TOGETHER. This file's own
 * history is a section height and its y drifting apart; keep the arithmetic
 * here, where all four are visible at once. */
#define EX_DX_Y   258
/* ⛔ STATIONS PER CYCLE IS GONE (operator, 2026-09-19: "lets remove the whole
 * STATIONS PER CYCLE thing - never understood the value anyways"). It was a
 * 35-bar strip showing how many stations each recent cycle heard, meant to
 * show an opening band from a closing one. It cost 82 px of the one column
 * this page is short of, and the same information is in the list itself.
 *
 * The space it freed is spent on AIR, not on more content. Packed by measured
 * line height (montserrat_18 is 21 px a line, montserrat_22 is 26):
 *   BEST DX  : heading 258..279, value  280..306
 *   WSPRNET  : 330..408 - THREE lines, because the old "N of M publishable"
 *              wrapped at the 150 px the Clear button leaves it; "N calls
 *              heard" is shorter, the space is kept
 *   TONE     : 430..456
 *   PA       : 494..520, measured W/SWR 520..546   (anchored to the button)
 *   TX       : 552..608
 * Gaps of 24, 22 and 38 px. Anything added here must be costed the same way:
 * count the lines the text really wraps to, at the width it really has. */
#define EX_NET_Y  330
#define EX_TONE_Y 430
#define EX_TX_Y   (MID_H - 72)
/* ⚠ BAND HOP SITS AT THE BOTTOM, and the gap above it is not slack.
 * The wsprnet line above wraps to TWO lines once the counts reach two digits
 * ("wsprnet: off - 12 of 25 calls confirmed", old wording), and at 506 the second line
 * printed straight through the BAND HOP heading. Anchored to the panel's
 * bottom instead of stacked below its neighbour, so a line that grows can
 * never reach it. */
#define EX_HOP_Y  (MID_H - 90)
/* What the radio actually did on the last burst - PA voltage, measured watts,
 * SWR. The browser has shown these since the WSPR page existed and the Tab5
 * showed nothing (operator, 2026-09-12, watching the two side by side). Same
 * two accessors the web handler calls - wspr_tx_get_last_power_swr() and
 * cat_get_pa_voltage_x10() - so the screens cannot disagree about what the
 * radio did.
 *
 * ⚠ ANCHORED TO THE BUTTON, not stacked under the wsprnet line, for the reason
 * EX_HOP_Y gives right above: the wsprnet line grows to two lines on two-digit
 * counts, and anything stacked below it gets walked into. Two lines of
 * montserrat_22 is ~52 px, so this clears EX_TX_Y with room. */
#define EX_TXI_Y  (EX_TX_Y - 58)

static lv_obj_t *s_lbl_dx;
static lv_obj_t *s_lbl_net;
static lv_obj_t *s_lbl_hdr;        /* the column headings over the decode list */
static bool      s_hdr_miles;      /* the unit the headings were built for */
static bool      s_hdr_built;      /* have WE written the headings yet */
static lv_obj_t *s_btn_clr;        /* clear the decode list (Samuel W7STF) */
static lv_obj_t *s_lbl_clr;
static int64_t   s_clr_armed_us;   /* two-tap arming, 0 = not armed */
static lv_obj_t *s_btn_hop;        /* opens the picker */
static lv_obj_t *s_lbl_hop;        /* says which bands are ticked */

static void hop_button_refresh(void);
/* ---- HOVER THE WATERFALL TO NAME A TRACE ----------------------------------
 *
 * Samuel W7STF asked for hover readouts; the operator picked the version worth
 * having: point at a trace and be told WHOSE it is. On a WSPR waterfall the
 * traces are the whole picture and the list underneath is the answer key, and
 * matching one to the other by eye means reading a tone off the axis and then
 * hunting the TONE column.
 *
 * ⛔ MOUSE ONLY, AND THAT IS FINE HERE. A touchscreen has no hover - a finger
 * is either not there or is a press - so this can only ever be an extra. It
 * adds nothing that is not already in the list, which is what makes it
 * acceptable for it to be unavailable to most operators. Nothing may become
 * reachable ONLY this way.
 *
 * The match is by tone, within half a WSPR signal's width either side. A WSPR
 * transmission is about 6 Hz wide, so +/-4 Hz is "the trace under the pointer"
 * without claiming the neighbour 20 Hz away. The NEAREST spot wins when two
 * are in range, and a repeat station shows its most recent hearing. */
#define HOVER_TOL_HZ   4.0f
#define HOVER_PERIOD   100      /* ms - a tooltip does not need 30 Hz */

static lv_obj_t *s_hover_lbl;

static void hover_hide(void)
{
    if (s_hover_lbl && !lv_obj_has_flag(s_hover_lbl, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(s_hover_lbl, LV_OBJ_FLAG_HIDDEN);
}

/* Shows which tone mode is in force. Amber when pinned, because a pin is a
 * decision the operator made and can forget - the random default is the quiet
 * state and reads muted. */
static void tx_tone_label_refresh(void)
{
    if (!s_lbl_tone) return;
    uint16_t pinned = settings_get_wspr_tx_tone_hz();
    char t[64];
    /* ⛔ TWO LINES, AND THE SECOND ONE IS THE INSTRUCTION (operator,
     * 2026-09-19: "use a line more to Tone picker to make it more easy to
     * understand"). It was one line carrying both state and affordance in
     * about twenty characters - "Tone: random - tap wf" - which fitted but
     * read as shorthand. With STATIONS PER CYCLE gone there is room to say it
     * properly, so the state is on top and what to do about it underneath.
     *
     * Widths MEASURED against the font's own glyph advances, not estimated -
     * the column is 250 px and the longest line here is "tap a trace to pin"
     * at 190.6. The pair sits 430..482 with PA at 494, so the second line
     * cannot reach it. Re-measure before changing a word. */
    if (pinned) {
        snprintf(t, sizeof(t), "Tone: %u Hz\ntap here to free it", (unsigned)pinned);
        lv_obj_set_style_text_color(s_lbl_tone, lv_color_hex(0xFFA040), 0);
    } else {
        snprintf(t, sizeof(t), "Tone: random\ntap a trace to pin");
        lv_obj_set_style_text_color(s_lbl_tone, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    }
    if (strcmp(lv_label_get_text(s_lbl_tone), t) != 0) lv_label_set_text(s_lbl_tone, t);
}

static void tone_label_cb(lv_event_t *e)
{
    (void)e;
    if (!settings_get_wspr_tx_tone_hz()) return;   /* already random - nothing to undo */
    settings_set_wspr_tx_tone_hz(0);
    ESP_LOGI(TAG, "WSPR TX tone released - a fresh random tone every burst again");
    tx_tone_label_refresh();
    ui_toast("WSPR TX tone: random again");
}

/* ---- TX tone picker ------------------------------------------------------
 *
 * Tap the waterfall to pin the transmit tone; tap the state label in the left
 * pane to go back to a fresh random tone per burst.
 *
 * ⚠ CLAMPED TO THE SAME WINDOW THE RANDOMISER USES, not to the full
 * 1400-1600 sub-band the carpet draws. The carpet deliberately shows a little
 * margin either side (1360-1650) so you can see signals just outside your own
 * decode range - but a TRANSMISSION out there is outside the convention and
 * some receivers would never look. +/- 80 Hz is WsprryPi's figure and leaves
 * 20 Hz of guard inside the sub-band; a pin gets the same treatment as a roll.
 *
 * ⛔ SNAPPED TO THE WSPR TONE GRID (1.4648 Hz). The carpet is one column per
 * tone-space, so an unsnapped pick would claim a precision the display cannot
 * show and would sit between two columns.
 */
static void wf_pick_cb(lv_event_t *e)
{
    lv_indev_t *indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (p.x < RIGHT_X || p.x >= RIGHT_X + RIGHT_W) return;

    float hz = WSPR_WF_LO_HZ +
        (float)(p.x - RIGHT_X) * (WSPR_WF_HI_HZ - WSPR_WF_LO_HZ) / (float)RIGHT_W;

    const float lo = (float)(WSPR_TX_DEFAULT_FREQ_HZ - WSPR_TX_RANDOM_SPAN_HZ);
    const float hi = (float)(WSPR_TX_DEFAULT_FREQ_HZ + WSPR_TX_RANDOM_SPAN_HZ);
    if (hz < lo) hz = lo;
    if (hz > hi) hz = hi;

    /* Snap to the tone grid, measured from the sub-band centre so the grid is
     * the same one every station's decoder bins against. */
    const float step = 1.46484375f;
    int k = (int)lroundf((hz - (float)WSPR_TX_DEFAULT_FREQ_HZ) / step);
    uint16_t tone = (uint16_t)lroundf((float)WSPR_TX_DEFAULT_FREQ_HZ + (float)k * step);

    settings_set_wspr_tx_tone_hz(tone);
    ESP_LOGI(TAG, "WSPR TX tone pinned to %u Hz by tap (x=%d)", (unsigned)tone, (int)p.x);
    tx_tone_label_refresh();
    ui_toast("TX tone pinned - tap the Tone line to free it");
}

static void hover_tick_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!s_hover_lbl || !s_container ||
        lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN)) { hover_hide(); return; }

    lv_point_t p;
    if (!ui_mouse_pointer(&p)) { hover_hide(); return; }
    if (p.x < RIGHT_X || p.x >= RIGHT_X + RIGHT_W ||
        p.y < WF_Y    || p.y >= WF_Y + WF_H) { hover_hide(); return; }

    /* x -> tone, the exact inverse of the tick placement above. */
    const float hz = WSPR_WF_LO_HZ +
        (float)(p.x - RIGHT_X) * (WSPR_WF_HI_HZ - WSPR_WF_LO_HZ) / (float)RIGHT_W;

    /* ⛔ A BOUNDED SNAPSHOT ON THIS TASK'S STACK IS NOT AN OPTION - the ring
       holds 256 spots and taskLVGL has crashed this project on kB-scale locals
       more than once. wspr_spots_get() copies into a caller buffer, so this
       walks a SMALL window of the newest entries instead: a trace on screen was
       decoded in the last cycle or two, so the newest handful is all that can
       possibly match what is being pointed at. */
    wspr_spot_t recent[12];
    const int n = wspr_spots_get(recent, (int)(sizeof(recent) / sizeof(recent[0])));
    int best = -1;
    float bestd = HOVER_TOL_HZ;
    for (int i = 0; i < n; i++) {
        const float d = fabsf(recent[i].freq_hz - hz);
        if (d <= bestd) { bestd = d; best = i; }
    }
    if (best < 0) { hover_hide(); return; }

    const wspr_spot_t *sp = &recent[best];
    char t[64];
    if (sp->snr_db == WSPR_SNR_UNKNOWN)
        snprintf(t, sizeof(t), "%s  %.1f Hz", sp->call, (double)sp->freq_hz);
    else
        snprintf(t, sizeof(t), "%s  %.1f Hz  %+d dB",
                 sp->call, (double)sp->freq_hz, sp->snr_db);
    lv_label_set_text(s_hover_lbl, t);
    lv_obj_clear_flag(s_hover_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_hover_lbl);

    /* Placed BESIDE the pointer, never under it, and flipped to the left near
       the right-hand edge so the text can never run off the screen. */
    lv_obj_update_layout(s_hover_lbl);
    const int w = lv_obj_get_width(s_hover_lbl);
    int x = p.x + 16;
    if (x + w > MID_W - 4) x = p.x - 16 - w;
    if (x < RIGHT_X) x = RIGHT_X;
    int y = p.y - 34;
    if (y < WF_Y) y = p.y + 20;
    lv_obj_set_pos(s_hover_lbl, x, y);
}

/* ---- BAND PICKER: a dense drag-to-pick list, not a dropdown ---------------
 *
 * Operator, 2026-09-07: "make the band selector dropdown list like the other
 * dense lists we have - so you touch and the line you hit lights up, and if it
 * was the wrong one then drag up and down till you hit it."
 *
 * That is the Reader Contents panel's gesture and the FT8 decode list's, and it
 * is the right one for a touchscreen: an lv_dropdown commits on the cell your
 * finger happens to LIFT over, with no way to see what you are about to choose
 * and no way to change your mind without reopening it. Here the highlight
 * follows the finger and only the RELEASE commits, so a mis-landing costs a
 * drag rather than a wrong band and a CAT write.
 *
 * ⛔ THE ROWS ARE THE HIT TEST, and the panel owns the gesture - individual
 * rows are NOT clickable. LVGL delivers a press to one object and then sends
 * PRESSING to that same object wherever the finger goes, so a per-row handler
 * would light the row you started on and never follow you off it. Same reason
 * reader_view.c does it this way. */
#define BP_ROW_H   52

/* Quiet window after this page pushes the dial, so the mismatch check below
 * does not fire on our own write while the FA poll is still catching up. */
static int64_t   s_dial_settle_us = 0;
/* Which mark set the rows on screen were rendered against - see the guard in
 * the tick. The S column is drawn from wspr_rx_mark_for_freq(), so a new set of
 * marks makes every row stale. */
static uint32_t  s_rows_marks_seq = 0;
static bool      s_rows_tx = false;
static lv_obj_t *s_bp_panel;                 /* NULL when closed */
static lv_obj_t *s_bp_row[N_BANDS];
static int       s_bp_n;
static int       s_bp_hi = -1;               /* highlighted row, -1 = none */

static void bp_highlight(int k)
{
    if (k == s_bp_hi) return;
    if (s_bp_hi >= 0 && s_bp_hi < s_bp_n && lv_obj_is_valid(s_bp_row[s_bp_hi]))
        lv_obj_set_style_bg_opa(s_bp_row[s_bp_hi], LV_OPA_TRANSP, 0);
    s_bp_hi = k;
    if (k >= 0 && k < s_bp_n && lv_obj_is_valid(s_bp_row[k])) {
        lv_obj_set_style_bg_color(s_bp_row[k], lv_color_hex(UI_COLOR_PRIMARY), 0);
        lv_obj_set_style_bg_opa(s_bp_row[k], LV_OPA_40, 0);
    }
}

static void bp_close(void)
{
    if (!s_bp_panel) return;
    lv_obj_del(s_bp_panel);
    s_bp_panel = NULL;
    s_bp_hi = -1;
    s_bp_n = 0;
}

static void bp_apply(int k);

static void bp_drag_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_indev_t *indev = lv_event_get_indev(e);
        if (!indev) return;
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        int hit = -1;
        for (int k = 0; k < s_bp_n; k++) {
            lv_area_t ar;
            lv_obj_get_coords(s_bp_row[k], &ar);
            if (p.x >= ar.x1 && p.x <= ar.x2 && p.y >= ar.y1 && p.y <= ar.y2) { hit = k; break; }
        }
        bp_highlight(hit);
    } else if (code == LV_EVENT_RELEASED) {
        const int k = s_bp_hi;
        /* ⛔ READ THE CHOICE BEFORE CLOSING - bp_close() clears s_bp_hi, and
           applying afterwards would always read -1. */
        bp_close();
        if (k >= 0) bp_apply(k);
    } else if (code == LV_EVENT_PRESS_LOST) {
        /* A finger that leaves the panel entirely chooses nothing. Releasing
           OUTSIDE is how you cancel, which is what a list like this should
           mean by it. */
        bp_close();
    }
}

static void bp_open(void)
{
    if (s_bp_panel) { bp_close(); return; }   /* a second tap on the button closes it */
    s_navail = wspr_bands_available(s_avail, (int)sizeof(s_avail));
    if (s_navail <= 0) return;
    s_bp_n = s_navail;

    const int h = BP_ROW_H * s_bp_n + 8;
    s_bp_panel = lv_obj_create(s_container);
    lv_obj_set_size(s_bp_panel, EX_W, h);
    /* Directly under the button, and clamped so a long list cannot run off the
       bottom of the panel. */
    int y = 70 + 56 + 4;
    if (y + h > MID_H - 8) y = MID_H - 8 - h;
    if (y < 8) y = 8;
    lv_obj_set_pos(s_bp_panel, EX_X, y);
    lv_obj_set_style_bg_color(s_bp_panel, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(s_bp_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_bp_panel, lv_color_hex(UI_COLOR_PRIMARY), 0);
    lv_obj_set_style_border_width(s_bp_panel, 1, 0);
    lv_obj_set_style_radius(s_bp_panel, 8, 0);
    lv_obj_set_style_pad_all(s_bp_panel, 4, 0);
    lv_obj_clear_flag(s_bp_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(s_bp_panel);

    SETTINGS_ON_HEAP(cs);
    settings_load_all(cs);
    const uint32_t cur = cs->wspr_dial_hz;
    for (int k = 0; k < s_bp_n; k++) {
        lv_obj_t *r = lv_obj_create(s_bp_panel);
        lv_obj_set_size(r, EX_W - 16, BP_ROW_H - 2);
        lv_obj_set_pos(r, 0, k * BP_ROW_H);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(r, 0, 0);
        lv_obj_set_style_radius(r, 6, 0);
        lv_obj_set_style_pad_all(r, 0, 0);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        /* NOT clickable - the panel owns the gesture, see the note above. */
        lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);

        char fs[20];
        format_freq_hz(kBands[s_avail[k]].dial_hz, g_freq_style, fs, sizeof(fs));
        char txt[40];
        snprintf(txt, sizeof(txt), "%sm  %s", kBands[s_avail[k]].name, fs);
        lv_obj_t *l = lv_label_create(r);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0);
        /* The band in force is named in the accent colour, so the list says
           where you ARE as well as offering where to go. */
        lv_obj_set_style_text_color(l,
            lv_color_hex(kBands[s_avail[k]].dial_hz == cur ? UI_COLOR_PRIMARY : 0xFFFFFF), 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
        s_bp_row[k] = r;
    }

    lv_obj_add_event_cb(s_bp_panel, bp_drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_bp_panel, bp_drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_bp_panel, bp_drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_bp_panel, bp_drag_cb, LV_EVENT_PRESS_LOST, NULL);
}

/* The button's own label, so it always names the band in force - including
   after a band HOP, which changes the dial without anyone touching this. */
static void bp_button_refresh(void)
{
    if (!s_lbl_dial) return;
    SETTINGS_ON_HEAP(bs);
    settings_load_all(bs);
    const uint32_t hz = bs->wspr_dial_hz;
    const char *bn = wspr_band_name_for_dial(hz);
    char fs[20], t[44];
    format_freq_hz(hz, g_freq_style, fs, sizeof(fs));
    snprintf(t, sizeof(t), "%sm  %s", bn ? bn : "--", fs);
    lv_label_set_text(s_lbl_dial, t);
}

static void bp_apply(int k)
{
    if (k < 0 || k >= s_navail) return;
    const int i = s_avail[k];
    settings_set_wspr_dial_hz(kBands[i].dial_hz);
    /* Forced: the ordinary setter shares a 200 ms rate limit with the CAT
     * poll, and a band change the operator just asked for must not be the
     * write that gets dropped. */
    wspr_rx_wf_floor_reset();   /* the new band has its own noise floor */
    /* ⭐ AND TELL THE TOP BAR. John W5JSS, 2026-09-25: the WSPR page showed
     * 20 m / 14.09 MHz while the top bar read 1.837 MHz, which is the value
     * main.c restores at boot ("Restored last VFO"). It is display-only and is
     * normally overwritten by the FA poll - but WSPR retunes and then the poll
     * is PAUSED for the whole 110 s burst, so the stale figure is what the
     * operator reads at exactly the moment they are checking whether the
     * beacon is on the right band. Optimistic, same as every other deliberate
     * retune in this project; the FA poll confirms it either way. */
    cat_set_frequency_forced(kBands[i].dial_hz);
    ui_update_frequency(kBands[i].dial_hz);
    bp_button_refresh();
}

static void bp_button_cb(lv_event_t *e) { (void)e; bp_open(); }


/* ⭐ THE HEADINGS ARE NOT CONSTANT - one of them names a UNIT. Built once at
   page construction, the KM/MI heading froze at whatever the setting was then,
   so ticking miles converted every VALUE and left the title saying KM. Rebuilt
   whenever the unit changes, and only then - the string is 63 characters and
   nothing else in it can move. */
static void fmt_header(char *out, size_t n);
static void wspr_header_refresh(void)
{
    if (!s_lbl_hdr) return;
    const bool mi = wspr_dist_in_miles();
    /* ⛔ AN EXPLICIT FLAG, NOT "is the label empty yet". A fresh
       lv_label_create() starts with LVGL's own placeholder text "Text", so
       testing the label for content answered "already built" the very first
       time and skipped the only build that mattered - the headings never
       appeared at all until a unit change forced a rebuild, which is precisely
       what the operator saw ("the header labels are gone and only come up
       after a km/mi change"). Never ask a widget whether YOU have written to
       it; remember that yourself. */
    if (s_hdr_built && s_hdr_miles == mi) return;
    s_hdr_built = true;
    s_hdr_miles = mi;
    char h[224];
    fmt_header(h, sizeof(h));
    lv_label_set_text(s_lbl_hdr, h);
}

/* Two taps, because this discards spots that may not have been published yet -
   see the note beside the button. The armed state expires so a stray first tap
   cannot leave it primed for the rest of the session. */
#define CLR_ARM_WINDOW_US  4000000
static void clear_spots_cb(lv_event_t *e)
{
    (void)e;
    const int64_t now = esp_timer_get_time();
    if (s_clr_armed_us && (now - s_clr_armed_us) < CLR_ARM_WINDOW_US) {
        s_clr_armed_us = 0;
        wspr_spots_clear();
        if (s_lbl_clr) lv_label_set_text(s_lbl_clr, "Flush");
        ESP_LOGI(TAG, "WSPR decode list cleared by the operator");
        ui_toast("Decodes cleared");
        return;
    }
    s_clr_armed_us = now;
    if (s_lbl_clr) lv_label_set_text(s_lbl_clr, "Sure?");
}

/* ---- THE BAND-HOP PICKER ----------------------------------------------
 *
 * The window itself is ui/band_hop_picker.c, shared with the FT8/FT4 page
 * since 2026-11-25. What stays here is WSPR's part: which bands to offer and
 * what a tick means.
 *
 * ⚠ THE LIST IS BUILT HERE, ON OPEN, NOT AT PAGE INIT. wspr_bands_available()
 * filters against cat_get_band_list(), and CAT does not answer until ~17 s
 * after boot. Built during init the filter always saw an empty radio list and
 * silently offered every band in the table on every radio.
 */
static void hop_mask_changed(uint16_t mask)
{
    settings_set_wspr_hop_mask(mask);
    /* Hopping is ON exactly when more than one band is ticked. A separate
     * enable switch would be a second thing to get wrong, and "one band ticked"
     * already means "stay there" - which is the same as off. */
    settings_set_wspr_hop_en(__builtin_popcount(mask) > 1);
    hop_button_refresh();
}

/* The picker's right column: stay per band, - / + one WSPR CYCLE per step.
 * Shown in cycles, not minutes (operator, 2026-11-26): "2 min" as the first
 * value read as a fixed two-minute step, i.e. "always only one cycle". The
 * minutes go on the note line under it. 96 px targets (~8 mm). Both label
 * pointers are NULLed on close. */
static lv_obj_t *s_hop_stay_lbl;
static lv_obj_t *s_hop_stay_note;

static void hop_stay_paint(void)
{
    const int c = (int)settings_get_wspr_hop_stay_cycles();
    if (s_hop_stay_lbl)
        lv_label_set_text_fmt(s_hop_stay_lbl, c == 1 ? "%d cycle" : "%d cycles", c);
    if (s_hop_stay_note)
        lv_label_set_text_fmt(s_hop_stay_note, "One cycle is 2 min: %d min per band.", 2 * c);
}

static void hop_stay_step_cb(lv_event_t *e)
{
    const int dir = (int)(intptr_t)lv_event_get_user_data(e);
    int c = (int)settings_get_wspr_hop_stay_cycles() + dir;
    if (c < 1) c = 1;
    if (c > 30) c = 30;
    settings_set_wspr_hop_stay_cycles((uint8_t)c);
    ESP_LOGI(TAG, "WSPR hop stay: %d cycle(s) = %d min", c, 2 * c);
    hop_stay_paint();
}

static void hop_stay_btn(lv_obj_t *panel, const char *txt, int x, int y, intptr_t dir)
{
    lv_obj_t *b = lv_btn_create(panel);
    lv_obj_set_size(b, 96, 96);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_add_event_cb(b, hop_stay_step_cb, LV_EVENT_CLICKED, (void *)dir);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
    lv_obj_center(l);
}

static void hop_picker_extra(lv_obj_t *panel)
{
    const int x = BAND_HOP_EXTRA_X, y = BAND_HOP_EXTRA_Y;
    lv_obj_t *t = lv_label_create(panel);
    lv_label_set_text(t, "Stay on each band");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_26, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_COLOR_ACCENT_GOLD), 0);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, x, y);
    hop_stay_btn(panel, LV_SYMBOL_MINUS, x, y + 40, -1);
    s_hop_stay_lbl = lv_label_create(panel);
    lv_obj_set_width(s_hop_stay_lbl, 260);   /* "30 cycles" at 48 px */
    lv_obj_set_style_text_align(s_hop_stay_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_hop_stay_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_hop_stay_lbl, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_align(s_hop_stay_lbl, LV_ALIGN_TOP_LEFT, x + 96, y + 62);
    hop_stay_btn(panel, LV_SYMBOL_PLUS, x + 356, y + 40, +1);
    s_hop_stay_note = lv_label_create(panel);
    lv_obj_set_style_text_font(s_hop_stay_note, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_hop_stay_note, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_align(s_hop_stay_note, LV_ALIGN_TOP_LEFT, x, y + 150);
    hop_stay_paint();
}

static void hop_picker_closed(void)
{
    s_hop_stay_lbl = NULL;
    s_hop_stay_note = NULL;
    hop_button_refresh();
}

static void hop_modal_open_cb(lv_event_t *e)
{
    (void)e;
    uint8_t idx[16];
    int n = wspr_bands_available(idx, (int)sizeof(idx));
    band_hop_choice_t ch[16];
    for (int i = 0; i < n; i++) {
        ch[i].name = kBands[idx[i]].name;
        ch[i].bit  = idx[i];            /* the mask indexes the FULL table */
    }
    SETTINGS_ON_HEAP(hs);
    settings_load_all(hs);
    /* Says how it works, in the order the questions actually arise. The
     * operator asked all three of these, which is the sign the window was
     * showing controls without explaining them:
     *   - what does a tick DO?       one cycle each, so two minutes per band
     *   - what if I tick only one?   nothing hops; the band selector wins
     *   - so what should I do?       pick at least two - say it plainly */
    band_hop_picker_open("Band hop",
        "Pick at least two bands.\n"
        "The radio moves to the next ticked band when the stay\n"
        "set on the right ends, in the order below, then wraps.\n"
        "\n"
        "Fewer than two ticked means no hopping at all: the band\n"
        "selector on the page decides, and the radio stays there.",
        ch, n, hs->wspr_hop_mask, hop_mask_changed, hop_picker_closed, hop_picker_extra);
}

/* Opened from the settings drawer now that the button has moved off this page.
 * The modal parents to lv_layer_top(), so it is indifferent to whether the
 * WSPR page is visible - and it rebuilds its band list every time it opens,
 * which is what makes it correct when the radio answered late. */
void wspr_screen_view_open_hop_picker(void)
{
    hop_modal_open_cb(NULL);
}

/* The panel button says what is ticked, so the picker never has to be opened
 * just to find out. */
static void hop_button_refresh(void)
{
    if (!s_lbl_hop) return;
    SETTINGS_ON_HEAP(hs);
    settings_load_all(hs);

    uint8_t bands[16];
    int n = wspr_bands_available(bands, (int)sizeof(bands));
    char t[64];
    size_t off = 0;
    int ticked = 0;
    for (int i = 0; i < n && off < sizeof(t) - 8; i++) {
        if (!(hs->wspr_hop_mask & (1u << bands[i]))) continue;
        ticked++;
        off += (size_t)snprintf(t + off, sizeof(t) - off, "%s%s",
                                ticked > 1 ? " " : "", kBands[bands[i]].name);
    }
    /* ⚠ The names only fit while there are few of them. EX_W is 340 px and
     * montserrat_28 averages ~15 px a character, so about 22 characters -
     * "160 80 60 40 30 20" is 18 and fits, but a QMX+ with eleven bands ticked
     * would be 33 and run off the button. Past the limit it says how many
     * instead, which is the useful summary anyway; the picker has the detail. */
    if (ticked == 0)        snprintf(t, sizeof(t), "Band hop: off");
    else if (off > 22)      snprintf(t, sizeof(t), "%d bands", ticked);
    lv_label_set_text(s_lbl_hop, t);
}


static lv_obj_t *ex_heading(const char *text, int y)
{
    lv_obj_t *l = lv_label_create(s_container);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_pos(l, EX_X, y);
    return l;
}

static void build_left_extras(void)
{
    /* ---- best DX ---- */
    ex_heading("BEST DX", EX_DX_Y);
    s_lbl_dx = lv_label_create(s_container);
    lv_label_set_text(s_lbl_dx, "-");
    lv_obj_set_style_text_font(s_lbl_dx, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_lbl_dx, lv_color_hex(UI_COLOR_ACCENT_GOLD), 0);
    lv_obj_set_width(s_lbl_dx, EX_W_LOW);
    lv_obj_set_pos(s_lbl_dx, EX_X, EX_DX_Y + 22);

    /* ---- wsprnet ---- */
    s_lbl_net = lv_label_create(s_container);
    lv_label_set_text(s_lbl_net, "wsprnet: -");
    /* ⛔ NOT 18. This project settled long ago that 18 is below what is
     * readable on this screen at arm's length, and it went in here anyway. */
    lv_obj_set_style_text_font(s_lbl_net, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_lbl_net, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_width(s_lbl_net, EX_W_LOW - 100);
    lv_obj_set_pos(s_lbl_net, EX_X, EX_NET_Y);

    /* ---- what the last burst measured ---- */
    s_lbl_txi = lv_label_create(s_container);
    lv_label_set_text(s_lbl_txi, "");
    lv_obj_set_style_text_font(s_lbl_txi, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_lbl_txi, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_width(s_lbl_txi, EX_W_LOW);
    lv_obj_set_pos(s_lbl_txi, EX_X, EX_TXI_Y);

    s_lbl_txi2 = lv_label_create(s_container);
    lv_label_set_text(s_lbl_txi2, "");
    lv_obj_set_style_text_font(s_lbl_txi2, &lv_font_montserrat_22, 0);
    /* Cyan, because ft8_screen_view.c's live PWR/SWR line is cyan and this is
     * the same measurement of the same radio - one colour for one meaning,
     * whichever screen the operator happens to be on. */
    lv_obj_set_style_text_color(s_lbl_txi2, lv_palette_main(LV_PALETTE_CYAN), 0);
    lv_obj_set_width(s_lbl_txi2, EX_W_LOW);
    lv_obj_set_pos(s_lbl_txi2, EX_X, EX_TXI_Y + 26);

    /* ⭐ THE TONE STATE, AND THE WAY BACK. Pinning happens on the waterfall,
     * which is discoverable enough once you know - but nothing on screen would
     * have told you it had happened, and there would have been no way to undo
     * it. This says which mode you are in and is itself the toggle: tap it to
     * release a pin and go back to a fresh tone every burst.
     *
     * Same principle as the pause banner and the IQ warning elsewhere in this
     * firmware: a state the operator chose must be visible AND reversible from
     * the thing that shows it. */
    s_lbl_tone = lv_label_create(s_container);
    lv_label_set_text(s_lbl_tone, "");
    lv_obj_set_style_text_font(s_lbl_tone, &lv_font_montserrat_22, 0);
    lv_obj_set_width(s_lbl_tone, EX_W_LOW);
    /* ⛔ ABOVE the PA line, not below it. There are only 58 px between PA
     * (EX_TXI_Y) and the TX button (EX_TX_Y), and the PA and measured-W/SWR
     * lines already use 52 of them - so this first sat SIX PIXELS above the
     * button, wrapped to two lines, and drew straight over it. Worse, its 14 px
     * ext_click_area then covered the button's top edge, so every tap meant for
     * TX released the tone instead: "after picking a TX tone the TX button does
     * nothing other than cancel the tone" (operator, with screenshots).
     *
     * That is this project's recorded hit-area trap for the third time - an
     * enlarged target swallowing its neighbour, same as the SD dot and the
     * update line on the bottom bar. The gap that IS free is between the
     * wsprnet lines (ending 454) and PA at 494. */
    lv_obj_set_pos(s_lbl_tone, EX_X, EX_TONE_Y);
    lv_obj_add_flag(s_lbl_tone, LV_OBJ_FLAG_CLICKABLE);
    /* Kept small AND now 88 px clear of the TX button - a halo is only safe
     * when nothing else is within it. */
    lv_obj_set_ext_click_area(s_lbl_tone, 10);
    lv_obj_add_event_cb(s_lbl_tone, tone_label_cb, LV_EVENT_CLICKED, NULL);
    tx_tone_label_refresh();

    /* ---- Clear, beside the wsprnet line ----
     *
     * Samuel W7STF asked for it exactly here: "a button, perhaps below the
     * stations per cycle and to the right of xx/yy confirmed, for clearing the
     * decodes".
     *
     * ⛔ IT CLEARS THE RING, WHICH IS ALSO THE UPLOAD QUEUE. Anything not yet
     * published to wsprnet goes with it, not just what is on screen. That is
     * why it asks first: a
     * mis-tap should not silently discard spots the operator was waiting to
     * publish. Same two-tap arming the ADIF delete-all uses. */
    s_btn_clr = lv_btn_create(s_container);
    lv_obj_set_size(s_btn_clr, 92, 40);
    lv_obj_set_pos(s_btn_clr, EX_X + EX_W_LOW - 92, EX_NET_Y - 4);
    lv_obj_set_style_radius(s_btn_clr, 8, 0);
    lv_obj_set_style_bg_color(s_btn_clr, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_border_color(s_btn_clr, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(s_btn_clr, 1, 0);
    lv_obj_add_event_cb(s_btn_clr, clear_spots_cb, LV_EVENT_CLICKED, NULL);
    s_lbl_clr = lv_label_create(s_btn_clr);
    lv_label_set_text(s_lbl_clr, "Flush");
    lv_obj_set_style_text_font(s_lbl_clr, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_lbl_clr, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(s_lbl_clr);

    /* ---- band hop ----
     *
     * ⭐ A BUTTON, NOT A GRID OF CHECKBOXES IN THE PANEL, AND FOR TWO REASONS.
     *
     * The obvious one is the operator's: eleven 20 px checkboxes crammed into
     * whatever height was left at the bottom of the panel cannot be hit with a
     * finger. It was a list you could read and not use.
     *
     * The one that would have gone unnoticed is worse. The tick list is
     * filtered to the bands the RADIO reports (wspr_bands_available ->
     * cat_get_band_list), but it was built in this init function, which runs
     * during boot - and CAT does not come up until about 17 s. So nradio was
     * always 0, the filter never applied, and every band in the table was
     * offered on every radio. Exactly the shape of the CW-pitch bug CLAUDE.md
     * records: a value read once, too early, and never revisited.
     *
     * Building the list when the WINDOW OPENS fixes both at once - by then the
     * radio has long since answered. */
/* BAND HOP moved to the settings drawer (operator, 2026-08-28), for the same
     * reason Duty did: choosing WHICH BANDS to rotate through is a decision made
     * once for a session, not a control reached while watching spots arrive. The
     * picker itself is unchanged and still parents to lv_layer_top(), so it
     * opens correctly from the drawer with this page hidden. */
}

/* ---- BAND HOPPING --------------------------------------------------------
 *
 * ⛔ THERE IS NO SAFE MOMENT INSIDE A CYCLE TO CHANGE BAND. The capture arms on
 * the even minute and runs the FULL 120 s, so a dial change at any point during
 * it corrupts that window - the first half would be one band and the rest
 * another, and the decoder would be handed something no station transmitted.
 *
 * So the hop happens in the last few seconds BEFORE a boundary, which is the
 * only gap there is: the previous capture has finished and the next has not
 * armed. Three seconds is comfortably more than a QMX takes to retune and
 * comfortably less than the gap.
 *
 * Hopping is ON exactly when more than one band is ticked - "one band ticked"
 * already means "stay there", so a separate enable switch would only be a
 * second thing to get wrong.
 */
/* ⭐ SIX, NOT THREE. The hop is attempted from a 1 Hz tick, so a 3 s window
 * gave it about three chances per cycle - and a MISS is not neutral, it leaves
 * the radio on the band it was already on, so misses accumulate into "it nearly
 * always transmits on one band" (Dirk DK7CVD, 2026-09-08). Core 0 on this board
 * runs at 0-7 % idle and the worst measured taskLVGL pass gap is 233 ms, so a
 * tick landing late is ordinary rather than exotic. Six costs nothing - the
 * s_hop_done_cycle guard makes a second attempt in the same window a no-op. */
#define HOP_LEAD_SEC 6

static int64_t s_hop_done_cycle = -1;

/* Hold band / Next band (Mark N8MH, 2026-12-13). Hold keeps the current band,
 * transmit cycles included. Next hops once at the next cycle, held or not.
 * Both are forgotten when hopping is switched off. RAM only. */
static volatile bool s_hop_hold;
static volatile bool s_hop_next;

/* For the page and the web: is hopping on, and are Hold / Next in force. */
bool wspr_screen_view_hop_state(bool *held, bool *next_pending)
{
    const uint16_t mask = settings_get_wspr_hop_mask();
    uint8_t idx[16];
    const int n = wspr_bands_available(idx, (int)sizeof(idx));
    int ticked = 0;
    for (int i = 0; i < n; i++) if (mask & (1u << idx[i])) ticked++;
    const bool on = ticked >= 2;
    if (!on) s_hop_hold = s_hop_next = false;
    if (held)         *held = s_hop_hold;
    if (next_pending) *next_pending = s_hop_next;
    return on;
}

void wspr_screen_view_hop_set_hold(bool hold)
{
    s_hop_hold = hold;
    ESP_LOGI(TAG, "band hop %s", hold ? "held on this band" : "resumed");
}

void wspr_screen_view_hop_request_next(void)
{
    s_hop_next = true;
    ESP_LOGI(TAG, "next band asked for by the operator");
}

static band_hop_btns_t s_hop_btns;
static lv_obj_t *s_list;          /* the decode list, declared again below */

static void hop_btns_refresh(void)
{
    bool held = false, next = false;
    const bool on = wspr_screen_view_hop_state(&held, &next);
    if (band_hop_btns_paint(&s_hop_btns, on, held, next) && s_list)
        lv_obj_set_height(s_list, MID_H - LIST_Y - 34 - (on ? BAND_HOP_STRIP_H : 0));
}

static void hop_hold_cb(lv_event_t *e)
{
    (void)e;
    bool held = false;
    wspr_screen_view_hop_state(&held, NULL);
    wspr_screen_view_hop_set_hold(!held);
    hop_btns_refresh();
}

static void hop_next_cb(lv_event_t *e)
{
    (void)e;
    wspr_screen_view_hop_request_next();
    hop_btns_refresh();
}

static void hop_maybe(void)
{
    /* ⛔ ONLY WHILE THE WSPR RECEIVER IS ACTUALLY RUNNING (Dirk DK7CVD,
     * 2026-09-10: "I have WSPR set to toggle 15 / 20 / 40 m band, but it is
     * doing it in FT8 too - it sets the frequency to WSPR frequencies").
     *
     * ⚠ THIS IS THE OTHER HALF OF HIS OWN v1.12.0 REPORT, AND FIXING THAT ONE
     * CAUSED THIS ONE. Hopping used to be driven from a screen repaint, so it
     * stopped whenever the page was not on display; the fix moved the call
     * above the visibility guard, under the correct principle written there -
     * a radio action must not depend on which screen the operator is looking
     * at. But it removed EVERY gate, not just the wrong one, and the receiver
     * not running was the only thing the old placement had been implying. So a
     * stored hop mask retuned the radio to a WSPR dial in the middle of an FT8
     * session.
     *
     * "Running" is the right test and "visible" was never it: the page is also
     * hidden by the drawer, a modal and the Reader, and hopping must carry on
     * through all three - which is exactly what he asked for the first time. */
    if (!wspr_rx_running()) return;

    SETTINGS_ON_HEAP(hs);
    settings_load_all(hs);
    const uint16_t mask = hs->wspr_hop_mask;
    if (!hs->wspr_hop_en || __builtin_popcount(mask) < 2) {
        s_hop_hold = s_hop_next = false;
        return;
    }

    /* The reachability test below reads s_avail, which is filled when the page
       is BUILT. Now that hopping runs with the page hidden - and the page is
       built lazily - it can be empty here, which would silently reject every
       band and stop hopping altogether. Fill it on demand. */
    if (s_navail <= 0) s_navail = wspr_bands_available(s_avail, (int)sizeof(s_avail));
    if (s_navail <= 0) return;

    const time_t now = time(NULL);
    if (now < 1600000000) return;                /* clock not set yet */
    const int64_t next_cycle = (int64_t)(now / 120) + 1;
    if ((now % 120) < (120 - HOP_LEAD_SEC)) return;
    if (s_hop_done_cycle == next_cycle) return;  /* already hopped for it */
    const bool manual = s_hop_next;
    if (s_hop_hold && !manual) return;

    /* ⛔ A TRANSMIT CYCLE PICKS ITS OWN BAND - see wspr_sched_tx_band_slot().
     * Mark N8MH, QDX build 21 (2026-12-05): 80/60/40/30/20 ticked, stay 1,
     * 1 tx + 4 rx. The hop period and the TX period were both 5 cycles, so
     * every burst after the first went out on 20 m and the other four bands
     * never transmitted. The hop itself was fine; the two UTC grids were
     * locked together. Bypasses the stay gate on purpose: the stay is a
     * receive dwell, and the rotation below carries on from wherever this
     * leaves the radio. The single forced first burst is not predicted here
     * and goes out on whatever band is current. */
    if (!manual && hs->wspr_tx_en && hs->wspr_tx_cycles > 0 &&
        wspr_sched_is_tx_cycle(next_cycle, hs->wspr_tx_cycles, hs->wspr_rx_cycles)) {
        int list[N_BANDS], n = 0;
        for (int i = 0; i < N_BANDS; i++) {
            if (!(mask & (1u << i))) continue;
            for (int k = 0; k < s_navail; k++)
                if (s_avail[k] == i) { list[n++] = i; break; }
        }
        s_hop_done_cycle = next_cycle;
        if (n < 1) return;
        const int i = list[wspr_sched_tx_band_slot(next_cycle, hs->wspr_tx_cycles,
                                                   hs->wspr_rx_cycles, n)];
        if (kBands[i].dial_hz == hs->wspr_dial_hz) return;
        settings_set_wspr_dial_hz(kBands[i].dial_hz);
        wspr_rx_wf_floor_reset();
        cat_set_frequency_forced(kBands[i].dial_hz);
        ui_update_frequency(kBands[i].dial_hz);
        bp_button_refresh();
        ESP_LOGI(TAG, "band hop -> %sm (%lu Hz) for the TX cycle starting in %llds",
                 kBands[i].name, (unsigned long)kBands[i].dial_hz,
                 (long long)(120 - (now % 120)));
        return;
    }

    /* Stay on each band for N cycles (operator, 2026-11-26: "wspr band hopping
     * does not make sense if it is only one cycle for each stay-window"). The
     * hop is on a cycle count that is a multiple of N since the epoch, so every
     * Tab5 with the same setting hops together. N = 1 is the old behaviour. */
    {
        const int stay = (hs->wspr_hop_stay_cycles >= 1 && hs->wspr_hop_stay_cycles <= 30)
                       ? hs->wspr_hop_stay_cycles : 1;
        if (!manual && next_cycle % stay != 0) return;
    }

    /* Next ticked band AFTER the current one, wrapping - so the rotation is the
     * table's order and an operator can predict where it goes next. */
    int cur = -1;
    for (int i = 0; i < N_BANDS; i++)
        if (kBands[i].dial_hz == hs->wspr_dial_hz) { cur = i; break; }

    int pick = -1;
    for (int step = 1; step <= N_BANDS; step++) {
        const int i = (cur < 0 ? 0 : (cur + step) % N_BANDS);
        if (!(mask & (1u << i))) continue;
        /* ⚠ A stored mask can name a band this RADIO does not have - the mask
         * outlives a change of radio, and settings.h says why it is not
         * silently pruned. Skip it here rather than tuning somewhere the
         * hardware cannot filter. */
        int reachable = 0;
        for (int k = 0; k < s_navail; k++) if (s_avail[k] == i) { reachable = 1; break; }
        if (!reachable) continue;
        pick = i;
        break;
    }
    if (pick < 0 || kBands[pick].dial_hz == hs->wspr_dial_hz) {
        s_hop_done_cycle = next_cycle;
        return;
    }

    s_hop_done_cycle = next_cycle;
    s_hop_next = false;
    settings_set_wspr_dial_hz(kBands[pick].dial_hz);
    wspr_rx_wf_floor_reset();   /* the new band has its own noise floor */
    /* ⭐ AND TELL THE TOP BAR. John W5JSS, 2026-09-25: the WSPR page showed
     * 20 m / 14.09 MHz while the top bar read 1.837 MHz, which is the value
     * main.c restores at boot ("Restored last VFO"). It is display-only and is
     * normally overwritten by the FA poll - but WSPR retunes and then the poll
     * is PAUSED for the whole 110 s burst, so the stale figure is what the
     * operator reads at exactly the moment they are checking whether the
     * beacon is on the right band. Optimistic, same as every other deliberate
     * retune in this project; the FA poll confirms it either way. */
    cat_set_frequency_forced(kBands[pick].dial_hz);
    ui_update_frequency(kBands[pick].dial_hz);
    bp_button_refresh();   /* the hop changed the dial - say so on the button */
    ESP_LOGI(TAG, "band hop -> %sm (%lu Hz) for the cycle starting in %llds",
             kBands[pick].name, (unsigned long)kBands[pick].dial_hz,
             (long long)(120 - (now % 120)));
}

static void refresh_left_extras(void)
{
    /* Best DX. An ACCESSOR, not a snapshot - see wspr_spots.h for why a 10 KB
     * copy must not land on taskLVGL. */
    if (s_lbl_dx) {
        wspr_spot_t dx;
        char t[64];
        if (wspr_spots_best_dx(&dx) && dx.km >= 0) {
            /* SPELLED OUT here, unlike the table's COUNTRY column - this line
             * has the whole panel width to itself, so 64 characters.
             *
             * ⛔ country_display(), NOT dxcc_lookup(). This was the LAST place
             * on any screen still asking dxcc.c directly, and dxcc.c answers
             * nothing for ~130 entities that Uwe DL8UG's geo_coords table
             * does - so this line fell through to the alpha-3 (or to a GRID)
             * for exactly the stations the browser, which already uses
             * country_display(), named correctly. Two screens, one station,
             * two different answers. */
            const char *full = country_display(dx.call, 64);
            const char *where = (full && full[0]) ? full
                              : (dx.cty[0] ? dx.cty : dx.grid);
            /* Miles if that is what the operator asked for - the same switch
             * the table's KM/MI column follows. This line said "km"
             * unconditionally, which is half of Samuel W7STF's report. */
            const bool mi = wspr_dist_in_miles();
            snprintf(t, sizeof(t), "%s  %s\n%ld %s  %d dBm",
                     dx.call, where,
                     mi ? lround(dx.km * 0.621371) : (long)dx.km,
                     mi ? "mi" : "km", (int)dx.power_dbm);
        } else {
            snprintf(t, sizeof(t), "-");
        }
        lv_label_set_text(s_lbl_dx, t);
    }

    /* ⛔ THIS SAID "off" AS A STRING LITERAL, AND WENT ON SAYING IT AFTER THE
     * UPLOADER WAS BUILT AND PUBLISHING. The operator watched his own spots
     * appear on wsprnet.org while this line told him it was switched off. It
     * was written when upload genuinely did not exist and was honest then;
     * nothing tied it to the truth afterwards.
     *
     * It now asks the uploader. Third time in one day that a thing was added
     * and its surface left behind (wspr_en on the wrong endpoint, wspr_net_en
     * missing from /api/settings, and this) - a status line must READ state,
     * never restate what someone believed when they typed it.
     *
     * The calls-heard count stays below it (it was "N of M publishable" until
     * the heard-twice gate was removed 2026-12-03). */
    /* The KM/MI heading follows the setting, which can change from the web
       while this page is open. Cheap: it returns at once unless the unit
       actually moved. */
    wspr_header_refresh();

    /* Let a forgotten "Sure?" fall back to "Clear" on its own, so the button
       never sits armed waiting for a tap the operator stopped intending. */
    if (s_clr_armed_us &&
        (esp_timer_get_time() - s_clr_armed_us) >= CLR_ARM_WINDOW_US) {
        s_clr_armed_us = 0;
        if (s_lbl_clr) lv_label_set_text(s_lbl_clr, "Flush");
    }

    if (s_lbl_net) {
        char t[96];
        const int all = wspr_spots_unique_calls();
        /* ⚠ TWO LINES, AND THE WIDTH IS PART OF THE CONTRACT. The panel is
         * 340 px at 22 pt - about 28 characters - and this label sits directly
         * above the BAND HOP heading. "wsprnet: on - 8 sent, 3 waiting" over
         * "18 of 25 calls confirmed" ran to THREE wrapped lines and printed
         * through the heading below, which is the same collision the wsprnet
         * line already caused once when its counts reached double figures.
         * Both halves are kept short at the source rather than trimmed here:
         * see the note beside s_status in wsprnet.c. */
        /* "N of M publishable" (Samuel W7STF asked what "confirmed" meant)
         * described the heard-twice gate. The gate is gone (2026-12-03, see
         * wspr_spots.h): every decode is published, so the line is just the
         * number of distinct calls heard. */
        snprintf(t, sizeof(t), "wsprnet: %s\n%d calls heard",
                 wsprnet_status(), all);
        lv_label_set_text(s_lbl_net, t);
    }
}

/* ⛔ TX ON AN UNCALIBRATED BAND IS REFUSED AT THE BUTTON, NOT AT THE BURST.
 *
 * wspr_tx.c refuses the burst too, and must - it is the last line and it also
 * covers a band changed after TX was switched on. But refusing only there
 * leaves the operator looking at "TX ON next 1:23" for two minutes before
 * nothing happens, which is a promise the firmware cannot keep.
 *
 * True when the radio has told us its Max. PA voltage AND this band has no
 * calibration that can price it. A voltage we have not been told yet (-1) is
 * NOT this case - that is a timing gap which clears itself. */
static bool wspr_band_uncalibrated(void)
{
    const int16_t pa = cat_get_pa_voltage_x10();
    if (pa <= 0) return false;
    const char *band = adif_log_band_for_freq(cat_get_frequency());
    uint16_t w_x100;
    return !(band && band[0] && power_cal_watts_for_voltage(band, (uint16_t)pa, &w_x100));
}

/* ⭐ THE WARNING WAITS FOR THE OPERATOR TO ASK FOR TX (operator, 2026-09-19:
 * "if the user for any reason just want to receive wspr and no TX'ing i think
 * we should wait to print the red 40 m not cali... until the user push the TX
 * OFF button").
 *
 * Quite right: a red line about transmit calibration is noise to someone who
 * only ever listens, and this page is perfectly useful RX-only. So the PA area
 * stays blank until TX is actually wanted, and only then says why it cannot be
 * had. Cleared whenever the dial moves, so picking a calibrated band puts the
 * page straight back to normal without another tap. */
static bool s_tx_wanted_uncal;

/* ⭐ THE DIAL MISMATCH IS NOW ON THE SCREEN, NOT ONLY IN THE LOG.
 *
 * The detection below has existed since 2026-09-08 and its own comment says
 * the silence was the part that made it hard to see - but it only ever called
 * ESP_LOGW, so the operator still saw nothing. John W5JSS, 2026-09-30: his QMX
 * was running its own Virtual U3S beacon, which walked the radio 160/80/60/30/
 * 20 m underneath this page while the page stayed on 20 m. The firmware then
 * correctly refused TX because the radio really was on 160 m, and he read that
 * as a bug because the page said 20 m. Four `dial MISMATCH` lines were in his
 * capture and none of them were anywhere he would look.
 *
 * Shown REGARDLESS of s_tx_wanted_uncal, unlike the calibration notice: a
 * mismatch is not a transmit problem. It mislabels received spots on wsprnet,
 * so it matters just as much to someone who only listens.
 *
 * 0 = no mismatch. Written by the detector, read by the renderer. */
static uint32_t s_mismatch_radio_hz;
static uint32_t s_mismatch_page_hz;

static void tx_toggle_cb(lv_event_t *e)
{
    (void)e;
    SETTINGS_ON_HEAP(st);
    settings_load_all(st);
    const bool turning_off = st->wspr_tx_en;

    /* The SWR latch blocks every TX. A tap clears it, as on the FT8 page, and
     * leaves transmit OFF: the operator checks the antenna, then switches on. */
    if (ft8_tx_swr_tripped(NULL)) {
        ESP_LOGI(TAG, "SWR trip indicator tapped - clearing latch, WSPR TX off");
        ft8_tx_clear_swr_trip();
        settings_set_wspr_tx_en(false);
        return;
    }

    if (!turning_off && wspr_band_uncalibrated()) {
        /* Leave wspr_tx_en alone: the switch stays OFF, the button keeps
         * reading TX OFF, and no countdown starts. */
        s_tx_wanted_uncal = true;
        /* ⭐ NAME BOTH BANDS WHEN THEY DISAGREE (John W5JSS, 2026-09-30).
         * "Immediately, I got a warning that the band is not calibrated, but
         * it is." It was - on the band his PAGE showed. The refusal named the
         * band the RADIO was on, which his QMX's own beacon had moved to, and
         * naming only one of the two is what made a correct refusal read as a
         * fault. */
        {
            const char *rb = adif_log_band_for_freq(cat_get_frequency());
            if (s_mismatch_radio_hz && s_mismatch_page_hz) {
                const char *pb = adif_log_band_for_freq(s_mismatch_page_hz);
                ESP_LOGW(TAG, "TX not switched on: the radio is on %s and %s is not "
                              "calibrated. This page is set to %s - the radio has been "
                              "tuned away from it, so calibrate %s or bring the radio "
                              "back to %s",
                         rb ? rb : "?", rb ? rb : "?", pb ? pb : "?",
                         rb ? rb : "?", pb ? pb : "?");
                char t[96];
                snprintf(t, sizeof(t), "Radio is on %s, not %s - %s is not calibrated",
                         rb ? rb : "?", pb ? pb : "?", rb ? rb : "?");
                ui_toast(t);
            } else {
                ESP_LOGW(TAG, "TX not switched on: %s is not calibrated, so the declared "
                              "power cannot be backed - run Calibrate Power on this band",
                         rb ? rb : "?");
                ui_toast("Not calibrated on this band - run Calibrate Power");
            }
        }
        return;
    }
    s_tx_wanted_uncal = false;
    settings_set_wspr_tx_en(!st->wspr_tx_en);
    /* Re-roll which cycle transmits next, so the countdown on this very button
     * is right the moment it is pressed rather than at the next boundary. */
    wspr_rx_tx_schedule_reset(!turning_off, st->wspr_tx_cycles, st->wspr_rx_cycles);

    /* ⭐ SWITCHING OFF STOPS A BURST THAT IS ON THE AIR (Roy KI0ER, 2026-09-01:
     * "if that button is tapped while actively transmitting, nothing happens and
     * TX continues until the end of the 2 minute cycle... an immediate change to
     * TX OFF is a more expected behaviour").
     *
     * He is right, and it was only ever a wiring gap: run_burst() has checked
     * s_abort_requested at every symbol since WSPR TX was written, and
     * wspr_tx_request_abort() has been public the whole time - nothing called
     * it. Tapping the button set a flag that took effect at the NEXT slot, so a
     * burst already keyed ran its full ~110 s with the button reading ON AIR.
     *
     * The abort keys up through run_burst's own tail (TA0; then RX;), which
     * always runs, so the radio is left receiving rather than stuck keyed.
     *
     * ⛔ The PA voltage is deliberately NOT restored here. It is restored when
     * WSPR is left, and only after the burst has actually stopped - raising the
     * finals' voltage while the radio is still keyed is the exact thing the
     * guard exists to prevent. See wspr_rx_stop(). */
    if (turning_off) {
        char t[64];
        wspr_tx_state_t tst = wspr_tx_get_status(t, sizeof(t), NULL);
        if (tst == WSPR_TX_ACTIVE) {
            ESP_LOGW(TAG, "TX switched off while ON AIR - aborting the burst now");
            wspr_tx_request_abort();
        } else if (tst == WSPR_TX_ARMED) {
            wspr_tx_disarm();
        }
    }
}

/* duty_cycle_cb moved to the settings drawer with its button (2026-08-28). */
static lv_obj_t *s_list;           /* right pane, one label per line */
static lv_obj_t *s_lbl_rows;
static lv_obj_t *s_wf_canvas;
static lv_obj_t *s_wf_wait_lbl;   /* "waiting for the next cycle" over the carpet */
static int       s_wf_wait_shown = -2;   /* last countdown painted; -2 = never */

static uint8_t  *s_wf_buf;      /* RGB565 canvas pixels */
static uint8_t  *s_wf_data;     /* WSPR_WF_HIST_ROWS x WSPR_WF_COLS, NEWEST ROW FIRST */
/* Tick-level view of wspr_rx_marks_seq(), used only to decide whether a
 * repaint is owed. The label rebuild inside repaint_waterfall() keeps its own
 * copy; they are asking different questions and must not share one. */
static uint32_t  s_marks_seq_seen = 0xFFFFFFFFu;
static uint32_t  s_wf_seen;

/* First logging in this file: the dial push is the one thing here that
 * silently changes the radio, so it says what it did and why. */


static int   s_last_spot_count = -1;
static bool  s_rows_miles;        /* the unit the visible rows were formatted in */
static char  s_last_status[48];

/* ---- THE STORED DIAL HAS TO BE PUSHED TO THE RADIO -------------------
 *
 * ⛔ IT USED TO BE PUSHED ONLY BY A TAP ON THE PICKER. Nothing re-applied it on
 * page entry, at boot, after a QMX power cycle, or on leaving simulation - so
 * the device could sit on the WSPR page with 20 m stored while the radio was on
 * 7.074 MHz, quietly decoding a 200 Hz slice of the FT8 calling frequency.
 * Observed exactly that on 2026-08-24, and again when a QMX power cycle brought
 * the radio back on 30 m mid-session.
 *
 * ⛔ AND IT CANNOT SIMPLY BE PUSHED AT PAGE-ENTRY TIME. CAT link-up is ~17 s
 * after boot, so an immediate write often has nowhere to go - this project
 * already shipped that bug once, where the CW-pitch value was written at ~4.5 s
 * and went nowhere on EVERY boot. So the push stays PENDING until
 * cat_is_ready() and then fires once.
 *
 * ⛔ AND IT MUST NOT FIGHT THE OPERATOR. Re-pushing continuously would drag the
 * radio back every time someone deliberately tuned off the sub-band. So this is
 * a BOUNDED ONE-SHOT armed by three discrete events - entering the page, CAT
 * coming back (which is what a QMX power cycle looks like from here), and
 * simulation being switched off - and it gives up rather than surprising
 * anyone minutes later. */
#define DIAL_PUSH_TRIES 60          /* ~60 s: comfortably past CAT link-up */

static int  s_dial_push_left;
static bool s_cat_was_ready;
static bool s_sim_was_on;

/* ⛔ THE PAGE PUSHED THE DIAL AND NEVER THE MODE, AND THAT MADE IT DEAF.
 *
 * Found on the bench 2026-10-23 by the operator, in one line: "Claude - the
 * Mode is CW!!" The page was on 7.038600 with the radio still in CW from the
 * previous job, so the radio's 300 Hz CW filter sat across a search window at
 * 1360-1650 Hz. Two cycles ran: 20 candidates (the cap, i.e. noise) and 0
 * decodes, with a -98 dBm floor that looked like a dead band.
 *
 * It was never reachable by accident before because the swipe into WSPR
 * usually came from a digital mode; the API door this session added makes it
 * trivial, and the Mode control is REFUSED on this page ("the WSPR page owns
 * the dial"), so an operator who lands here in CW cannot even fix it from the
 * UI - they have to leave, change mode, and come back.
 *
 * The TX path has done this correctly all along: wspr_tx.c switches to DiGi
 * for a burst and hands the mode back afterwards, with the empty-string
 * one-shot that keeps it from fighting a mode the operator chose. This is the
 * same thing for RX, with the same restore, because WSPR RX needs the wide
 * filter for exactly as long as the page is up. */
#define WSPR_RX_MODE "FT8"   /* cat_request_mode() maps it to DiGi, digit 6 -
                              * the same string wspr_tx.c uses for a burst */
static char s_rx_mode_before[12] = { 0 };

static void wspr_claim_mode(void)
{
    const char *now = cat_get_mode_str();
    if (!now || !now[0]) return;                  /* CAT has not answered yet */
    if (strstr(now, "DiGi") || strstr(now, "DIG")) return;   /* already there */
    snprintf(s_rx_mode_before, sizeof(s_rx_mode_before), "%s", now);
    ESP_LOGW(TAG, "mode: %s cannot hear WSPR (its filter is narrower than the "
                  "1360-1650 Hz window) - switching to DiGi, will hand %s back",
             now, now);
    cat_request_mode(WSPR_RX_MODE);
}

static void wspr_release_mode(void)
{
    if (!s_rx_mode_before[0]) return;
    char want[sizeof(s_rx_mode_before)];
    snprintf(want, sizeof(want), "%s", s_rx_mode_before);
    s_rx_mode_before[0] = '\0';          /* one shot, like the TX path's */
    const char *now = cat_get_mode_str();
    if (now && strcmp(now, want) == 0) return;
    ESP_LOGI(TAG, "leaving WSPR - handing the radio back to %s", want);
    cat_request_mode(want);
}

static void arm_dial_push(const char *why)
{
    s_dial_push_left = DIAL_PUSH_TRIES;
    ESP_LOGI(TAG, "dial: will push the stored WSPR dial to the radio (%s)", why);
}

/* ONE format string for the header AND every row.
 *
 * These used to be two independent strings - a hand-spaced header and a
 * printf format - and they drifted: PWR's data ended at column 43 where its
 * header started, and KM/BRG were off by one and two. Nothing catches that
 * except looking at the screen, which is how the operator found it.
 *
 * Every field is passed as a STRING, including the numeric ones, so the header
 * can be produced by the same specifiers. Numbers are right-aligned and their
 * headers with them, which is what a numeric column wants.
 *
 * Monospaced by construction (qmx_mono_25) - column arithmetic in characters
 * only means anything in a fixed-advance font. */
/* ---- THE COLUMN BUDGET, because it is exactly full ---------------------
 *
 * qmx_mono_25's advance is 15 px (240 sixteenths - see CELL_W in
 * qmx_term_view.c), and the pane is RIGHT_W = 944 px, so there are exactly
 * 62 characters. Every column below is its own true maximum and the gaps are
 * a single space, which is what "squeeze them together but keep a proper gap"
 * has to mean when the row is already at the edge:
 *
 *   UTC 5 (HH:MM)   CALL 10   GRID 4   COUNTRY 11   SNR 3   DRF 3
 *   HZ 6 (1416.3)   PWR 3     KM 5 (18897)          BRG 3
 *   = 53 + 9 single spaces = 62. Full. Nothing more fits.
 *
 * Consequences worth knowing before editing this:
 *  - GRID is 4 because WSPR_SPOT_GRID_MAX is 5. A 6-char grid cannot arrive.
 *  - KM is 5 because the antipode is ~20000 km.
 *  - DRIFT is headed DRF: the word is 5 characters and the data is 3, and
 *    since ONE format string serves header and rows the column would have to
 *    be 5 to hold the title. Abbreviating the title is cheaper than two wasted
 *    columns on every row.
 *  - CALL gets 10 - the struct's whole capacity - because a truncated
 *    CALLSIGN is a wrong identity, which this project does not print. COUNTRY
 *    is allowed to fall back instead of truncating; see country_field().
 *  - The UTC column is blank on all but the first row of a cycle. That still
 *    costs 6 characters, and it is worth it: it replaced a standalone
 *    timestamp line AND a blank line per group, so a 3-spot cycle went from
 *    5 lines to 3. */
/* ⭐ THE CALL COLUMN PAYS FOR THE WIDER LEFT PANEL, AND SEVEN IS WHAT FITS.
 *
 * qmx_mono_25 advances exactly 15.0 px per character, so the pane holds
 * RIGHT_W / 15 = 59 characters; the row was 62 and CALL gives up the three.
 * (I first took them from COUNTRY instead, on the grounds that CALL has no
 * graceful fallback. The operator asked twice for CALL, so CALL it is - and
 * MEASURING the font rather than estimating it is what made 7 possible where
 * a guess had said 6.)
 *
 * ⚠ Seven is not arbitrary and it is not free. Every callsign in a live 25-
 * station sample from this bench is six characters or fewer, so the table
 * aligns in practice - but a COMPOUND call (BH4RRG/QRP is ten) still prints in
 * full and pushes that row's later columns right. printf does not truncate,
 * and it must not: a clipped callsign is a different station.
 *
 * ⛔ THE WIDTHS ARE DEFINED ONCE AND THE FORMAT IS BUILT FROM THEM. Every
 * column width used to appear twice - in ROW_FMT and again wherever the field
 * was prepared - and that drift has already caused two bugs in one evening
 * (COUNTRY_W left at 11 when the format went to 7, then the reverse). A
 * stringified constant cannot disagree with itself. */
/* The pane holds RIGHT_W / 15 characters (qmx_mono_25 advances exactly 15 px).
 * Checked against the real widths at first paint - see fmt_header(). Two stale
 * comments in this file claimed 62 and 59 while the row had grown to 63. */
/* LIST_W / 15 = 63 characters (qmx_mono_25 advances exactly 15.0 px). It was
 * 59 against RIGHT_W; the table's 60 px shift left bought four, and BAND
 * giving up its unused fourth column bought the fifth - which is exactly what
 * DT costs including its separating space. */
#define WSPR_ROW_MAX_CHARS  (LIST_W / 15)
/* ⭐ THE JOIN BETWEEN A ROW AND A TRACE (#360). One letter, matching the mark
 * drawn over that station on the waterfall - A is the leftmost mark, B the next
 * and so on, so no legend is needed. Blank for a spot from an earlier cycle:
 * the carpet only holds one cycle, so an older row has no trace to point at and
 * an invented letter would point at the wrong one. First column, because the
 * letters are read left to right on the carpet too. */
#define W_S     1
#define W_UTC   5
/* Which band the spot was HEARD on. Beside UTC because it answers the same kind
 * of question - the circumstances of the hearing, not a property of the station.
 * Blank for spots recorded before the dial was kept (Roy KI0ER, 2026-08-31). */
/* THREE, not four: the longest name in kBands is "160". The fourth column was
 * blank on every row ever printed, and it is one of the five characters the DT
 * column needed - the heading goes to "BND" for it, the same trade DRF already
 * made. */
#define W_BAND  3
#define W_CALL  7
#define W_GRID  4
/* EIGHT since 2026-09-17, paid for by dropping BRG - the TIGHTEST country
 * column in the firmware, and the one to raise first if names read badly.
 * Measured over all 340 names (test/country_shorten_harness.c): at 8 chars far
 * more of them are abbreviated than at the FT8 list's 10 or the SelfSpotter
 * LIST's 18. Not a hard truncation - country_shorten() marks a cut with a full
 * stop and never ends on a connective - but eight characters is eight. */
#define W_CTY   8
#define W_SNR   3
#define W_DRF   2
#define W_TONE  6
#define W_PWR   3
/* SIX: five digits plus a leading "~" when the distance came from a country
 * centroid rather than a decoded grid. */
#define W_KM    6
/* DT in seconds to one decimal, signed: "+1.0", "-0.4". Four is exactly enough
 * for the range WSPR produces and one more than the heading needs. */
#define W_DT    4

#define STRINGIFY2(x) #x
#define STRINGIFY(x)  STRINGIFY2(x)

#define ROW_FMT "%-" STRINGIFY(W_S) "s" " %-" STRINGIFY(W_UTC) "s" " %-" STRINGIFY(W_CALL) "s" " %-" STRINGIFY(W_GRID) "s" " %-" STRINGIFY(W_CTY) "s" " %" STRINGIFY(W_BAND) "s" " %" STRINGIFY(W_PWR) "s" " %" STRINGIFY(W_SNR) "s" " %" STRINGIFY(W_TONE) "s" "  %" STRINGIFY(W_DRF) "s" " %" STRINGIFY(W_DT) "s" "%" STRINGIFY(W_KM) "s"

/* Spelled out if it fits, else the DXCC alpha-3 - see country_field() below,
 * which is now the single implementation of that rule for every screen. The
 * full name comes from the callsign via
 * country_display(), the same source the web panel uses, so the two screens
 * cannot disagree. */
#define COUNTRY_W W_CTY   /* one number, see the widths above */
/* ⛔ TRUNCATE THE NAME, do not fall back to the code (operator, 2026-09-01:
 * "if country names extend over 7 then just cut them off - dont go back to 3
 * letter that can be difficult to decipher").
 *
 * This used to return sp->cty - a 2-3 letter prefix code - whenever the full
 * name did not fit, so narrowing the column to 7 would have turned most rows
 * into codes. A clipped "United " still reads as a place; "K" does not.
 *
 * ⚠ The opposite rule still holds one column to the left, and for a different
 * reason: a truncated CALLSIGN is a DIFFERENT STATION, so CALL is never cut.
 * A country name is a label, not an identity - which is why it may be. */
static const char *country_field(const wspr_spot_t *sp)
{
    /* SPELL IT OUT OR SHORTEN IT - never a 3-letter code, and never a bare
     * clipped word. This file has now held BOTH of the previous rules and
     * contradicted itself between them: it truncated under a comment arguing
     * "United " still reads as a place, sat below an older comment saying
     * "NEVER truncated", was settled on the code in 2026-09-17, and the code
     * was dropped in turn on 2026-09-19 because a column mixing names and codes
     * is worse than either. country_shorten() is the single answer now - see
     * its file, and CLAUDE.md for the width/legibility table. */
    const char *name = country_display(sp->call, COUNTRY_W);
    if (name && name[0]) return name;
    return sp->cty[0] ? sp->cty : "--";
}

static void fmt_row(char *out, size_t n, const wspr_spot_t *sp, const char *utc)
{
    char snr[16], drift[16], hz[16], pwr[16], km[20], dt[16];

    /* An unmeasured value prints as a dash, never as a number. WSPR_SNR_UNKNOWN
     * and WSPR_DRIFT_UNKNOWN exist precisely so this cannot quietly become a
     * fabricated measurement - the same rule that deleted the ADIF "599". */
    if (sp->snr_db == WSPR_SNR_UNKNOWN) snprintf(snr, sizeof(snr), "--");
    else snprintf(snr, sizeof(snr), "%+d", sp->snr_db);

    if (sp->drift_hz == WSPR_DRIFT_UNKNOWN) snprintf(drift, sizeof(drift), "--");
    else snprintf(drift, sizeof(drift), "%+d", sp->drift_hz);

    snprintf(hz,  sizeof(hz),  "%.1f", (double)sp->freq_hz);
    snprintf(pwr, sizeof(pwr), "%d", (int)sp->power_dbm);

    /* ⭐ MILES IF THE OPERATOR ASKED FOR MILES (Samuel W7STF: "I have miles
     * selected, but it is showing KM"). The setting has existed since v0.18.6
     * and the FT8 list has honoured it all along; this list simply never
     * looked. The heading follows the same switch - see fmt_header() - because
     * a number in the wrong unit under the right label is worse than either. */
    /* "~" marks a distance derived from the callsign's COUNTRY CENTROID rather
     * than the station's grid - see wspr_spot_t.km_approx. W_KM carries the
     * extra character. */
    const char *approx = sp->km_approx ? "~" : "";
    if (sp->km < 0) snprintf(km, sizeof(km), "--");
    else if (wspr_dist_in_miles())
        snprintf(km, sizeof(km), "%s%d", approx, (int)lround(sp->km * 0.621371));
    else snprintf(km, sizeof(km), "%s%d", approx, (int)sp->km);


    /* An unmeasured DT prints as a dash, never as 0.0 - a spot recorded before
       this field existed has no alignment to report, and a fabricated zero
       would read as a perfectly-timed station. Same rule as SNR and drift. */
    if (sp->dt_tenths == WSPR_DT_UNKNOWN) snprintf(dt, sizeof(dt), "--");
    else snprintf(dt, sizeof(dt), "%+.1f", sp->dt_tenths / 10.0);

    const char *bnd = wspr_band_name_for_dial(sp->dial_hz);

    /* The waterfall letter for this station, asked of wspr_rx.c rather than
     * worked out here - the marks are assigned on the device precisely so the
     * Tab5 and the browser cannot number the same cycle differently. It answers
     * only for the cycle currently on the carpet, so an older row gets a space
     * rather than a letter belonging to somebody else. */
    char sch[2] = { wspr_rx_mark_for_freq(sp->freq_hz, sp->cycle_utc), 0 };
    if (!sch[0]) sch[0] = ' ';

    snprintf(out, n, ROW_FMT, sch, utc, sp->call, sp->grid, country_field(sp),
             bnd ? bnd : "", pwr, snr, hz, drift, dt, km);
}

static void fmt_header(char *out, size_t n)
{
    /* CENTRED over each column. printf has no centring conversion, so each
     * heading is padded into a buffer of exactly its column width first - and
     * because it then arrives at ROW_FMT already the right length, the format's
     * own left/right alignment cannot move it again.
     *
     * "TONE" rather than "HZ": every column here is a number in some unit, so
     * "HZ" named the unit while the others name the quantity. What the column
     * holds is the station's audio tone within the 200 Hz window. */
    char h[12][16];   /* 12 columns since BRG went - keep in step with raw[]/w[] */
    /* "M" for metres - the values are bare band numbers (160, 40, 20, 17, 10),
     * so the unit belongs in the heading and not repeated on every row. */
    const char *raw[12] = { "S", "UTC", "CALL", "GRID", "COUNTRY", "BND", "PWR",
                            "SNR", "TONE", "DR", "DT",
                            wspr_dist_in_miles() ? "MI" : "KM" };
    const int   w[12]   = { W_S, W_UTC, W_CALL, W_GRID, W_CTY, W_BAND, W_PWR,
                            W_SNR, W_TONE, W_DRF, W_DT, W_KM };
    /* ⭐ BIAS THE HEADING THE WAY ITS DATA IS ALIGNED (operator, 2026-09-01:
     * "KM header should be moved one character right to centre properly above
     * the column").
     *
     * With an ODD amount of padding a heading cannot sit dead centre, so it
     * leans one way - and `pad / 2` rounded DOWN, leaning every heading LEFT.
     * Over a RIGHT-aligned numeric column that is the wrong way: the digits
     * gather at the right edge while the title drifts left of them. KM is the
     * clearest case (5 wide, 2 letters, 3 to share) but SNR, DRF, TONE, PWR and
     * BRG all lean the same wrong way.
     *
     * So the lean follows the data: left-aligned text columns keep the left
     * bias, right-aligned numeric ones take the right. Nothing is nudged by
     * hand - which matters here, because the hand-spaced header is exactly what
     * drifted out of step with the rows before ROW_FMT was made to serve both. */
    /* BAND is right-aligned with the other numbers. */
    const bool right_aligned[12] = { false, false, false, false, false,
                                     true, true, true, true, true, true, true };
    /* ⛔ A HEADING LONGER THAN ITS COLUMN SILENTLY WIDENS THE ROW. printf does
     * not truncate, so an over-long title pushes every later column right and
     * the last one off the pane - invisible in code review, obvious only on
     * glass. It bit TWICE inside ten minutes on 2026-09-01 ("COUNTRY" over a
     * 6-wide column, then "DRF" over a 2-wide one), which is twice more than a
     * check this cheap should have allowed. Once per boot, not per row. */
    {
        static bool checked = false;
        if (!checked) {
            checked = true;
            int total = 11;   /* the single spaces between 12 columns */
            for (int i = 0; i < 12; i++) {
                total += w[i];
                if ((int)strlen(raw[i]) > w[i])
                    ESP_LOGE(TAG, "column %d: heading '%s' is %d chars in a %d "
                                  "wide column - the row will overflow",
                             i, raw[i], (int)strlen(raw[i]), w[i]);
            }
            if (total > WSPR_ROW_MAX_CHARS)
                ESP_LOGE(TAG, "spot row is %d chars but the pane holds %d - the "
                              "right-hand column(s) are off screen",
                         total, WSPR_ROW_MAX_CHARS);
        }
    }
    for (int i = 0; i < 12; i++) {
        const int len  = (int)strlen(raw[i]);
        const int pad  = w[i] > len ? w[i] - len : 0;
        /* ⭐ THE HEADING IS ALIGNED THE SAME WAY ITS DATA IS - not centred.
         *
         * Centring was wrong and the operator saw it at once: over a LEFT-
         * aligned column the data starts at the left edge while a centred
         * title floats in the middle, so the two never line up. CALL was the
         * worst - " CALL  " sitting over "OZ1LAV ". Leaning the centring one
         * way or the other (what this did first) only chooses which mismatch
         * you get.
         *
         * Aligning the heading exactly as the column aligns its values makes
         * the title sit ON the data by construction, whatever the widths
         * later become. */
        const int left = right_aligned[i] ? pad : 0;
        int k = 0;
        for (int j = 0; j < left && k < (int)sizeof(h[i]) - 1; j++) h[i][k++] = ' ';
        for (int j = 0; raw[i][j] && k < (int)sizeof(h[i]) - 1; j++) h[i][k++] = raw[i][j];
        for (int j = 0; j < pad - left && k < (int)sizeof(h[i]) - 1; j++) h[i][k++] = ' ';
        h[i][k] = '\0';
    }
    snprintf(out, n, ROW_FMT, h[0], h[1], h[2], h[3], h[4],
             h[5], h[6], h[7], h[8], h[9], h[10], h[11]);
}

static void cycle_label(char *out, size_t n, int64_t utc)
{
    time_t t = (time_t)utc;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    /* HH:MM only - 5 characters, which is the column width. The word UTC is
     * in the column HEADER now, so repeating it on every group wasted 4. */
    snprintf(out, n, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
}

void wspr_screen_view_init(lv_obj_t *parent)
{
    s_container = lv_obj_create(parent);
    lv_obj_set_size(s_container, MID_W, MID_H);
    lv_obj_set_pos(s_container, 0, MID_Y);
    lv_obj_set_style_bg_color(s_container, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(s_container, 0, 0);
    lv_obj_set_style_radius(s_container, 0, 0);
    lv_obj_set_style_pad_all(s_container, 0, 0);
    lv_obj_clear_flag(s_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_container, LV_OBJ_FLAG_HIDDEN);
    /* A backdrop, not a control - the pointer must not go green over it. */
    lv_obj_add_flag(s_container, UI_FLAG_NOT_HOT);

    /* ---------------- left pane ---------------- */
    s_lbl_title = lv_label_create(s_container);
    lv_label_set_text(s_lbl_title, "MODE: WSPR");
    /* ⛔ THE SIZE IS MEASURED, NOT GUESSED - and the guess was wrong.
     *
     * This started at 28 under a comment asserting that "MODE: WSPR" could not
     * fit at 48 because it is one character longer than the FT8 page's
     * "MODE: FT8". That was an ESTIMATE (~296 px against 288 available) written
     * as if it were a fact, and it cost the page a header two sizes smaller
     * than every other mode's for no established reason. The operator asked why
     * it looked odd next to the other pages, which was the right question.
     *
     * It also compared against the wrong budget. The controls below use a 16 px
     * margin, but a title is not a control and need not share it: the decode
     * list starts at RIGHT_X (LEFT_W + 8), so the header can have the panel's
     * full width and still clear it.
     *
     * So: try the big font, ASK LVGL how wide the text actually is, and step
     * down only if it genuinely does not fit. Same pattern as the bottom bar's
     * version label in ui.c. That way this page matches the others whenever it
     * can, and can never spill into the CALL column when it cannot. */
    /* 48, the same as every other mode page, and it DOES NOT FIT in the panel.
     *
     * Measured at runtime rather than guessed: "MODE: WSPR" renders about
     * 336 px at 48 pt against this panel's 320. "MODE: FT8" is one character
     * shorter, ~302 px, which is exactly why the other pages fit and this one
     * cannot. Two alternatives were built and rejected by the operator - a
     * smaller font, and splitting "MODE:" off at 20 so only the name was large.
     * His call, made with the constraint in front of him: consistency with the
     * other pages matters more than the overlap, "if it then lap over the wf
     * window then so be it".
     *
     * So it is foregrounded deliberately. The waterfall canvas is created after
     * this label and LVGL draws siblings in creation order, so without this the
     * title would be drawn UNDER the waterfall and simply disappear - the
     * opposite of what was asked for. The overlap is ~24 px into the top-left
     * corner of the waterfall, which carries the low (1360 Hz) edge of the window. */
    lv_label_set_text(s_lbl_title, "MODE: WSPR");
    ui_title_opens_picker(s_lbl_title);   /* tap the title = mode board */
    lv_obj_set_style_text_font(s_lbl_title, &lv_font_montserrat_48, 0);
    /* GREEN, not the gold every other page uses. WSPR got its own colour on
     * 2026-10-24 when the left drawer gave each mode a button: the drawer's
     * MODE: WSPR is UI_COLOR_MODE_WSPR, and the button label and the page it
     * opens have to agree or the colour means nothing. Gold was never WSPR's
     * own colour - it was the default every page started from. */
    lv_obj_set_style_text_color(s_lbl_title, lv_color_hex(UI_COLOR_MODE_WSPR), 0);
    lv_obj_set_pos(s_lbl_title, 16, 4);
    lv_obj_move_foreground(s_lbl_title);

    /* The dial, boxed like the FT8 page's preset. Read-only for now: the
     * standard-dial picker is the next piece (see docs/wspr-ui-design.md - a
     * free-entry keypad is deliberately NOT wanted, because every band has one
     * canonical WSPR frequency and anything else is simply not in the
     * sub-band). */
    /* ⛔ NO WRAPPER BOX. The dropdown used to be centred inside an lv_obj of the
     * SAME colour that also had its own 1 px border and its own default
     * padding - so the control rendered as a rounded box inset inside a second
     * rounded box, with the chevron floating in the gap between them. That is
     * the "strange" band button: two frames where the design has one, and an
     * inner control narrower than everything below it.
     *
     * A dropdown is already a styleable box. Styling it directly gives one
     * frame, full panel width, and the same left edge as the cycle bar and the
     * TX buttons underneath. */
    /* ⭐ A BUTTON THAT OPENS A DRAG-TO-PICK LIST, not an lv_dropdown
     * (operator, 2026-09-07). See bp_open() for why the gesture matters: a
     * dropdown commits on whatever cell your finger lifts over, with nothing
     * shown first and no way to change your mind. Here the highlight follows
     * the finger and only the release commits.
     *
     * Left edge is EX_W at EX_X, aligned with everything else in the panel. It
     * was shifted right in v1.10.5 to clear the 30 px edge-swipe strip, but the
     * control genuinely at risk there was the TX BUTTON, sitting across the
     * middle of the left edge where a hand reaches for the page-swipe grip -
     * and that moved to the bottom. A control near the TOP is not on the path
     * of that gesture. */
    s_navail = wspr_bands_available(s_avail, (int)sizeof(s_avail));
    s_btn_dial = lv_btn_create(s_container);
    lv_obj_set_size(s_btn_dial, EX_W, 56);
    lv_obj_set_pos(s_btn_dial, EX_X, 70);
    lv_obj_set_style_radius(s_btn_dial, 8, 0);
    lv_obj_set_style_border_width(s_btn_dial, 1, 0);
    lv_obj_set_style_bg_color(s_btn_dial, lv_color_hex(UI_COLOR_SURFACE_RAISED), 0);
    lv_obj_set_style_border_color(s_btn_dial, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_add_event_cb(s_btn_dial, bp_button_cb, LV_EVENT_CLICKED, NULL);

    s_lbl_dial = lv_label_create(s_btn_dial);
    lv_obj_set_style_text_font(s_lbl_dial, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_lbl_dial, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_align(s_lbl_dial, LV_ALIGN_LEFT_MID, 8, 0);
    /* Names the STORED dial, not entry 0. A screenshot caught the old control
       sitting on "160 m" while the stored dial was 20 m, because a wedged radio
       makes cat_get_frequency() return 0 and the tick's sync never runs. A
       control that displays a band it is not set to is worse than a blank one. */
    bp_button_refresh();

    /* The cycle: plain language above, one 120 s bar below. It orients - "am I
     * receiving, how long left" - rather than urging, because nothing in WSPR
     * needs a decision inside the cycle. */
    s_lbl_cycle = lv_label_create(s_container);
    lv_label_set_text(s_lbl_cycle, "starting...");
    lv_obj_set_style_text_font(s_lbl_cycle, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_cycle, lv_color_hex(UI_COLOR_PRIMARY_BORDER), 0);
    lv_obj_set_pos(s_lbl_cycle, 16, 136);

    s_bar_cycle = lv_bar_create(s_container);
    lv_obj_set_size(s_bar_cycle, LEFT_W - 32, 10);
    lv_obj_set_pos(s_bar_cycle, 16, 170);
    lv_bar_set_range(s_bar_cycle, 0, 120);
    lv_bar_set_value(s_bar_cycle, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_bar_cycle, lv_color_hex(UI_COLOR_SURFACE_RAISED), 0);
    lv_obj_set_style_bg_color(s_bar_cycle, lv_color_hex(UI_COLOR_PRIMARY), LV_PART_INDICATOR);

    s_lbl_status = lv_label_create(s_container);
    lv_label_set_text(s_lbl_status, "");
    /* 22, not 18 - this line carries the capture and decode progress and was
     * the smallest text on the page. */
    lv_obj_set_style_text_font(s_lbl_status, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_lbl_status, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_pos(s_lbl_status, 16, 192);

    s_lbl_heard = lv_label_create(s_container);
    lv_label_set_text(s_lbl_heard, "Heard nothing yet");
    lv_obj_set_style_text_font(s_lbl_heard, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_lbl_heard, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_set_pos(s_lbl_heard, 16, 224);

    /* TX and Duty, side by side.
     *
     * A WSPR transmission keys the radio for 110 SECONDS - eight times an FT8
     * burst. This project's rule for controls that key the radio (written for
     * SWR Tune) is that they must be impossible to trigger by accident and
     * visibly ACTIVE while engaged, which is why TX is a labelled toggle
     * reading OFF/ON rather than a one-tap "transmit". */
    /* FULL WIDTH: the Duty button used to share this row, and moved to the
     * settings drawer (operator, 2026-08-28). Duty is a policy chosen once for
     * a session - "how much of the time may this thing transmit" - while TX
     * ON/OFF is the control reached during one. Splitting them puts the
     * decision where it belongs and gives the one live control the whole row. */
    /* ⛔ CLEAR OF THE PAGE-SWIPE STRIP. At x=16 this button's first 14 px sat
     * INSIDE the left edge-swipe zone (EDGE_SWIPE_ZONE_PX = 30, x 0..30), the
     * gesture used to reach the panadapter - so a swipe that began a little
     * high could land on a control that keys the radio for 110 seconds.
     * Reported by Randy N4OPI, 2026-08-31: "it is somewhat easy to accidentally
     * turn on transmit when trying to switch pages to the Pandapter."
     *
     * That is not the operator being careless, it is two hit areas overlapping.
     * Starting at 40 puts the whole button outside the strip with 10 px to
     * spare, and the RIGHT edge moves out to match so the control keeps its
     * width - the row simply begins where the swipe zone ends. Moving the left
     * edge without the right just made the button smaller and left 24 px of
     * dead space against the right pane, which the operator spotted at once.
     *
     * ⚠ Any control added to this pane must clear 30 px too. The rule this
     * project already has for radio-keying controls - impossible to trigger by
     * accident - is not satisfied by a confirmation label if the thing can be
     * hit by a gesture aimed at something else entirely.
     *
     * ⭐ AND CLEARING THE STRIP IN X WAS NOT ENOUGH. Roy reported the same
     * accident after that fix shipped: the button was at y=258 of a 624 px
     * panel - across the middle - and the middle of the left edge is where the
     * hand goes for the swipe grip. It now sits at the bottom (EX_TX_Y); see
     * the layout note beside EX_DX_Y. */
    s_btn_tx = lv_btn_create(s_container);
    lv_obj_set_size(s_btn_tx, EX_W_LOW - 24, 56);
    lv_obj_set_pos(s_btn_tx, 40, EX_TX_Y);
    lv_obj_set_style_radius(s_btn_tx, 8, 0);
    lv_obj_set_style_pad_all(s_btn_tx, 0, 0);   /* the label needs the full width */
    lv_obj_add_event_cb(s_btn_tx, tx_toggle_cb, LV_EVENT_CLICKED, NULL);
    s_lbl_tx = lv_label_create(s_btn_tx);
    lv_label_set_text(s_lbl_tx, "TX  OFF");
    /* 28, not 20: these are 56 px buttons and the label was sitting in the
     * middle of one looking like a caption. The panel is 372 px wide now, so
     * each half is ~166 px - "TX  OFF" at 28 pt is ~110 px and still fits. */
    lv_obj_set_style_text_font(s_lbl_tx, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_align(s_lbl_tx, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_lbl_tx);

    build_left_extras();

    /* ---------------- right pane, upper: the captured window ---------------- */
    /* RGB565 at display resolution rather than a 205x176 image scaled up:
     * lv_canvas has no scaling, and drawing straight into display pixels keeps
     * the frequency axis below it exactly aligned with the columns. */
    s_wf_buf = heap_caps_malloc(RIGHT_W * WF_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_wf_buf) {
        s_wf_canvas = lv_canvas_create(s_container);
        lv_canvas_set_buffer(s_wf_canvas, s_wf_buf, RIGHT_W, WF_H, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(s_wf_canvas, RIGHT_X, WF_Y);
        lv_canvas_fill_bg(s_wf_canvas, lv_color_hex(0x000000), LV_OPA_COVER);
        lv_obj_add_flag(s_wf_canvas, UI_FLAG_NOT_HOT);
        /* ⭐ TAP THE CARPET TO PLACE YOUR TRANSMISSION. The display was already
         * here - 1360-1650 Hz, one WSPR tone-space per column - and showed the
         * operator exactly where the band is busy while offering no way to act
         * on it. WSJT-X users double-click their waterfall for this; ours could
         * only watch. See wf_pick_cb(). */
        lv_obj_add_flag(s_wf_canvas, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_wf_canvas, wf_pick_cb, LV_EVENT_RELEASED, NULL);

        /* ⭐ WHY THERE IS A LABEL ON TOP OF THE CARPET AT ALL (Gyula HA3HZ).
         *
         * A capture can only begin on an even UTC minute, so arriving on this
         * page part-way through a cycle means up to ~110 s in which nothing
         * moves. The carpet is deliberately not blanked, so what is on screen
         * is the PREVIOUS cycle's picture - still worth reading, and
         * indistinguishable from a page that has died. He read it as dead, and
         * so would anyone.
         * (Since 2026-09-11 the carpet IS blanked on ENTRY to the page - see
         * wf_clear_for_entry() in wspr_rx.c - so on arrival this line sits over
         * black. Within a session nothing changes: the last cycle stays up.)
         *
         * Discreet on purpose: the carpet behind it is real data, so this dims
         * it rather than covering it, and both the text and the dimming go the
         * instant the first row of the new cycle lands. */
        s_wf_wait_lbl = lv_label_create(s_container);
        lv_label_set_text(s_wf_wait_lbl, "");
        lv_obj_set_style_text_font(s_wf_wait_lbl, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(s_wf_wait_lbl, lv_color_hex(0xB0B0B0), 0);
        lv_obj_set_style_text_align(s_wf_wait_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(s_wf_wait_lbl, RIGHT_W);
        lv_obj_set_pos(s_wf_wait_lbl, RIGHT_X, WF_Y + WF_H / 2 - 14);
        lv_obj_add_flag(s_wf_wait_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_wf_wait_lbl, UI_FLAG_NOT_HOT);
    }

    /* The frequency scale. Evenly spaced ticks with numbers, because a
     * waterfall without them cannot answer "where is that signal?" - which is
     * the only question it is there to answer. */
    /* ONE LABEL PER TICK, positioned absolutely.
     *
     * The first version was a single space-padded string, which needs the
     * font's space width to be known - I assumed ~10 px for montserrat_18 and
     * it is about half that, so the scale ended at x~730 of a 944 px waterfall
     * and every label pointed at the wrong column. Absolute positions cannot be
     * wrong: each label is placed by the SAME arithmetic that maps a frequency
     * to a waterfall column, then centred on it. */
    /* Every round 50 Hz INSIDE the window, derived from it. This was a literal
     * "1350 + i * 50" for 7 ticks, so moving the window at all would have put
     * labels at frequencies the waterfall no longer covers. */
    const int first_tick = (((int)WSPR_WF_LO_HZ + 49) / 50) * 50;
    for (int hz = first_tick; hz <= (int)WSPR_WF_HI_HZ; hz += 50) {
        int x  = (hz - (int)WSPR_WF_LO_HZ) * RIGHT_W /
                 (int)(WSPR_WF_HI_HZ - WSPR_WF_LO_HZ);
        lv_obj_t *t = lv_label_create(s_container);
        lv_label_set_text_fmt(t, "%d", hz);
        lv_obj_set_style_text_font(t, &lv_font_montserrat_18, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
        lv_obj_update_layout(t);
        int w = lv_obj_get_width(t);
        int px = RIGHT_X + x - w / 2;                /* centre on its column */
        if (px < RIGHT_X) px = RIGHT_X;              /* keep the ends on-screen */
        if (px + w > RIGHT_X + RIGHT_W) px = RIGHT_X + RIGHT_W - w;
        lv_obj_set_pos(t, px, AXIS_Y);
        /* A 1 px tick above the number, so the eye can follow it into the
         * waterfall rather than estimating. */
        lv_obj_t *tick = lv_obj_create(s_container);
        lv_obj_remove_style_all(tick);
        lv_obj_set_size(tick, 1, 4);
        lv_obj_set_pos(tick, RIGHT_X + x, AXIS_Y - 4);
        lv_obj_set_style_bg_color(tick, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
        lv_obj_set_style_bg_opa(tick, LV_OPA_COVER, 0);
        lv_obj_add_flag(tick, UI_FLAG_NOT_HOT);
    }

    /* ---------------- right pane, lower: the log ---------------- */
    /* ⛔ LIST_X, NOT RIGHT_X. The header sits over the rows, so it moves with
       the TABLE and not with the waterfall. Left at RIGHT_X it was indented
       60 px past its own columns and its last heading fell off the pane - which
       is exactly how DT arrived with data in every row and no title over it. */
    /* The hover readout, and its own timer. Created last so nothing built after
       it can end up on top; re-foregrounded on each show in any case. */
    s_hover_lbl = lv_label_create(s_container);
    lv_label_set_text(s_hover_lbl, "");
    lv_obj_add_flag(s_hover_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_hover_lbl, UI_FLAG_NOT_HOT);      /* a readout, not a control */
    lv_obj_clear_flag(s_hover_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_hover_lbl, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_hover_lbl, LV_OPA_80, 0);
    lv_obj_set_style_border_color(s_hover_lbl, lv_color_hex(UI_COLOR_PRIMARY), 0);
    lv_obj_set_style_border_width(s_hover_lbl, 1, 0);
    lv_obj_set_style_radius(s_hover_lbl, 6, 0);
    lv_obj_set_style_pad_all(s_hover_lbl, 6, 0);
    lv_obj_set_style_text_font(s_hover_lbl, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_hover_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_timer_create(hover_tick_cb, HOVER_PERIOD, NULL);

    s_lbl_hdr = lv_label_create(s_container);
    lv_obj_set_style_text_font(s_lbl_hdr, &qmx_mono_25, 0);
    lv_obj_set_style_text_color(s_lbl_hdr, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_pos(s_lbl_hdr, LIST_X, LIST_Y);
    s_hdr_built = false;          /* a new label - ours has not been written yet */
    wspr_header_refresh();

    s_list = lv_obj_create(s_container);
    lv_obj_set_size(s_list, LIST_W, MID_H - LIST_Y - 34);
    lv_obj_set_pos(s_list, LIST_X, LIST_Y + 30);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_pad_all(s_list, 0, 0);
    /* SCROLLABLE, vertically only. The ring holds far more than a screenful
     * and the operator wants to reach all of it, the way the FT8 list works.
     * Horizontal scrolling is off: the table is sized to the pane, so sideways
     * travel would only ever be a way to lose the columns off the edge.
     * NOT_HOT because this is a surface you drag, not a control you press -
     * nothing here is tappable (a WSPR spot is a measurement, not a station to
     * work). */
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_flag(s_list, UI_FLAG_NOT_HOT);

    /* ONE label holding every line, not one object per row.
     *
     * The FT8 list needs per-row objects because rows are touch targets - you
     * tap a station to work it. Nothing here is tappable: a WSPR spot is a
     * measurement, there is nobody to reply to. So a single multi-line label is
     * both simpler and much cheaper on an LVGL object budget this board has
     * repeatedly run into. */
    s_lbl_rows = lv_label_create(s_list);
    lv_label_set_text(s_lbl_rows, "Listening...");
    lv_obj_set_style_text_font(s_lbl_rows, &qmx_mono_25, 0);
    lv_obj_set_style_text_color(s_lbl_rows, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_set_style_text_line_space(s_lbl_rows, 2, 0);
    lv_obj_set_pos(s_lbl_rows, 0, 0);

    /* ⛔ RE-FOREGROUNDED HERE, AT THE END, AND THAT IS THE WHOLE POINT.
     * lv_obj_move_foreground() only lifts a child above the siblings that
     * exist WHEN IT RUNS - and the title is created near the top of this
     * function while the waterfall canvas is created near the bottom. So the
     * call beside the title was undone by every object built after it, and the
     * operator saw the "R" of WSPR disappear behind the waterfall. Raising it
     * once more, after the last sibling exists, is what actually puts it in
     * front. */
    band_hop_btns_create(s_container, LIST_X + 8, MID_H - BAND_HOP_BTN_H - 2, &s_hop_btns,
                         hop_hold_cb, hop_next_cb);

    lv_obj_move_foreground(s_lbl_title);
}

void wspr_screen_view_show(void)
{
    if (!s_container) return;
    lv_obj_clear_flag(s_container, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_container);
    /* ⛔ AND THEN PUT THE EDGE STRIPS BACK ON TOP. This container is a
     * near-full-screen opaque pane, so foregrounding it buries them - which is
     * exactly why the swipe out of WSPR did nothing. CLAUDE.md already carried
     * this warning for the FT8 view. */
    ui_raise_edge_strips();
    s_last_spot_count = -1;      /* force a repaint on entry */
    s_last_status[0]  = '\0';
    /* Entering the page is the operator saying "receive WSPR", and that is
     * only true if the radio is actually on a WSPR dial. */
    arm_dial_push("page entry");
    s_cat_was_ready = cat_is_ready();
    s_sim_was_on    = wspr_sim_enabled();
    /* Pre-warm the PA-voltage read so the safety line has something to show
     * from the first tick, not just once TX gets switched on - see the tick
     * function's own comment on the pa<0 branch. Harmless if already known:
     * cat_query_pa_voltage() only sets a flag. */
    if (cat_get_pa_voltage_x10() < 0) cat_query_pa_voltage();
}

void wspr_screen_view_hide(void)
{
    if (!s_container) return;
    /* Hand the mode back, exactly as the TX path does after a burst. Leaving
     * the operator in DiGi after a look at the WSPR page is the complaint
     * wspr_tx.c already records: "the CW (or mode in general) is always waking
     * up in DiGi mode". */
    wspr_release_mode();
    lv_obj_add_flag(s_container, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *wspr_screen_view_get_container(void) { return s_container; }

/* The container sits at (0, MID_Y) and the canvas at (RIGHT_X, WF_Y) inside it
 * - see wspr_screen_view_init(). */
void wspr_screen_view_wf_geometry(int *cx, int *cy, int *w)
{
    if (cx) *cx = RIGHT_X + RIGHT_W / 2;
    if (cy) *cy = MID_Y + WF_Y + WF_H / 2;
    if (w)  *w  = RIGHT_W;
}

/* SDR-ish ramp: black -> blue -> cyan -> yellow -> red, same family the
 * panadapter's waterfall uses so the two pages read alike. Returns RGB565
 * directly - see repaint_waterfall() for why this does not go through
 * lv_color_t. */
static inline uint16_t wf_rgb565(uint8_t v)
{
    uint8_t r, g, b;
    /* Cycle-boundary marker: a light green (144,238,144) the signal ramp cannot
     * produce, because wspr_rx.c clamps real intensities to 254. Deliberately
     * NOT a value picked out of the ramp - a strong signal passes through green
     * on its way to red, so a palette green would still be ambiguous. */
    /* ⭐ DIM GREY, NOT LIGHT GREEN (operator, 2026-09-09: "change the dashed
     * green line to something less prominent: dim grey line"). It was
     * 144,238,144 - brighter than most of the traces it separates, so the eye
     * went to the divider instead of to the signals. It only has to be
     * findable, and the dashes already make it unmistakable: nothing real is
     * uniform across all WSPR_WF_COLS bins. Grey is also outside the signal ramp entirely,
     * so it cannot be confused with a level. */
    if (v == WSPR_WF_MARK) return (uint16_t)(((100 >> 3) << 11) | ((100 >> 2) << 5) | (100 >> 3));
    if (v < 64)        { r = 0; g = 0;                      b = (uint8_t)(v * 3); }
    else if (v < 128)  { r = 0; g = (uint8_t)((v - 64) * 4); b = 255; }
    else if (v < 192)  { r = (uint8_t)((v - 128) * 4); g = 255; b = (uint8_t)(255 - (v - 128) * 4); }
    else               { r = 255; g = (uint8_t)(255 - (v - 192) * 4); b = 0; }
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* Repaint the captured window.
 *
 * ⛔ Writes STRAIGHT INTO THE RGB565 BUFFER, not via lv_canvas_set_px().
 * This is 944 x 200 = 188,800 pixels, and set_px() goes through LVGL's draw
 * layer for every one of them - enough to block taskLVGL long enough to starve
 * the HTTP server. The symptom was the operator's browser disconnecting every
 * time a cycle finished, and /ss.bmp truncating at 135 KB of 1.84 MB. A direct
 * buffer fill plus one invalidate does the same job without holding the task.
 *
 * Called whenever the sequence number moves - which since the carpet became
 * row-by-row is roughly once per WSPR symbol (~1.5 Hz) while a capture is
 * filling, NOT once per cycle as this comment used to claim. That is the
 * reason the direct-buffer rule above is load-bearing rather than a nicety. */
/* ---- Waterfall letter markers (#360): LVGL LABELS, not a bitmap -------
 *
 * The first version blitted a hand-drawn 5x7 font straight into the pixel
 * buffer, to honour the direct-buffer rule at the top of repaint_waterfall().
 * The operator's verdict was fair: "the font used is very coarse... can you
 * just use the same font as in the decoded lines?"
 *
 * ⭐ THE RULE FORBIDS DRAW CALLS INSIDE THE PIXEL LOOP, WHICH IS NOT THE SAME
 * AS FORBIDDING OBJECTS. What it protects against is per-pixel work on
 * taskLVGL - lv_canvas_set_px() over 188,800 pixels. A FIXED set of at most 21
 * labels, created only when the mark set changes (once every two minutes) and
 * repositioned as the carpet scrolls (~1.5 Hz), is a different order of cost
 * entirely: roughly 30 lv_obj_set_pos() calls a second, against the 4.7 Mpx/s
 * the waterfall already invalidates.
 *
 * ⚠ It is also NOT the vertical-callsign idea that was rejected. That needed
 * one label PER CHARACTER, rebuilt continuously, ~48 objects; this is one
 * label per mark, reused until the cycle changes.
 *
 * They use qmx_mono_25 - the SAME font as the decode list directly below,
 * so a letter on the carpet and its letter in the S column are visibly the
 * same character. Each carries a black background plate, which reads better
 * over a bright trace than the hand-drawn outline it replaces. */
/* Every visible cycle gets its own letters, so the pool holds them all - and
 * each label now carries a Y as well as an X, because they no longer share
 * one line. */
#define MARK_LBL_MAX (WSPR_MARKS_CYCLES * WSPR_MARKS_MAX)
static lv_obj_t *s_mark_lbl[MARK_LBL_MAX];
static int       s_mark_lbl_x[MARK_LBL_MAX];
static int       s_mark_lbl_y[MARK_LBL_MAX];
/* ⛔ THE CYCLE, NOT JUST THE Y. A y computed when the label was built is
 * stale by the next repaint - the carpet scrolls, so the line the mark
 * belongs to moves down and the mark has to move with it. Keeping the y
 * alone is what left the letters floating in the middle of the waterfall
 * while their minute label tracked the line correctly (operator, 2026-09-09:
 * "the letters and ? jump around the cycle line up and down and sometimes in
 * the middle of the wf"). The cycle is the stable identity; the y is looked
 * up from it every repaint. */
static int64_t   s_mark_lbl_cycle[MARK_LBL_MAX];
/* ⭐ WHICH ROW BENEATH ITS LINE THIS MARK SITS ON (operator, 2026-09-09: "can
 * we offset the letters a bit down if they seem to overlap"). #360's rule was
 * that a mark too crowded to place is LEFT OUT, because pushing it SIDEWAYS
 * lies about its frequency - twenty '?' shoved into one run of punctuation
 * pointing at nothing. Moving it DOWN says nothing false: the x still marks the
 * tone, and the row is only "there was already something here". So a crowded
 * mark now stacks instead of vanishing, and the '?' marks stop being the ones
 * that always lose. */
static int       s_mark_lbl_row[MARK_LBL_MAX];
/* The tone each mark stands for, so a second candidate on the SAME signal can
 * be recognised as such - see the merge below. */
static float     s_mark_lbl_hz[MARK_LBL_MAX];
static int       s_mark_lbl_n;
#define MARK_TIME_MAX WSPR_MARKS_CYCLES
static lv_obj_t *s_mark_time_lbl;   /* kept: the newest line's label */
/* What a mark occupies for the de-crowding test: qmx_mono_25 advances exactly
 * 15.0 px, plus 2 px of plate padding either side. */
#define MARK_W 19
/* Half the width a WSPR transmission occupies: 4-FSK, 1.4648 Hz between tones,
 * so 3 spacings from the lowest tone to the highest and the centre is 1.5 of
 * them above the base tone the decoder reports. */
#define WSPR_TX_HALF_WIDTH_HZ 2.2f

/* ⛔ THE TIME AND THE LETTERS HAVE DIFFERENT LIFETIMES, so they are cleared
 * separately. The time is a property of the LINE and is known the instant the
 * line is drawn; the letters are a property of the DECODE, which lands most of
 * a cycle later. Clearing both together is what made the time wait for a
 * decode it does not depend on. */
static void mark_letters_clear(void)
{
    for (int i = 0; i < s_mark_lbl_n; i++) {
        if (s_mark_lbl[i] && lv_obj_is_valid(s_mark_lbl[i])) lv_obj_del(s_mark_lbl[i]);
        s_mark_lbl[i] = NULL;
    }
    s_mark_lbl_n = 0;
}

static void mark_time_clear(void)
{
    if (s_mark_time_lbl && lv_obj_is_valid(s_mark_time_lbl)) lv_obj_del(s_mark_time_lbl);
    s_mark_time_lbl = NULL;
}

/* `plate` is the background; pass 0x000000 for the dim slab the '?' marks and
 * the cycle time use, 0xFFFFFF for a decode.
 *
 * ⭐ A DECODE IS BLACK ON WHITE, AND FULLY OPAQUE (Samuel W7STF, 2026-09-09:
 * *"is there any chance you can present the letters in black on a white
 * background ... or otherwise in some other color besides yellow ... not used
 * in the traces"*). They were light green, which the signal ramp passes
 * straight through on the way to red, so a letter could sit on a trace of very
 * nearly its own colour. White is the one thing the ramp cannot make. The '?'
 * marks keep the dim treatment: a question is not a result, and giving both
 * the same weight would lose that. */
static lv_obj_t *mark_label_new(const char *txt, uint32_t colour, uint32_t plate)
{
    lv_obj_t *l = lv_label_create(s_container);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &qmx_mono_25, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    /* The plate. A '?' stays translucent so it does not hide the trace it is
     * pointing at; a decode is opaque, because legibility is the whole request
     * and a decode has earned the pixels. */
    lv_obj_set_style_bg_color(l, lv_color_hex(plate), 0);
    lv_obj_set_style_bg_opa(l, (plate == 0x000000) ? LV_OPA_70 : LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(l, 2, 0);
    lv_obj_set_style_radius(l, 3, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    /* ⛔ NOT_HOT: these sit over the waterfall and a mouse must not turn green
     * on them - they are a caption, not a control (see ui_theme.h). */
    lv_obj_add_flag(l, UI_FLAG_NOT_HOT);
    return l;
}

static void repaint_waterfall(void)
{
    if (!s_wf_canvas || !s_wf_data || !s_wf_buf) return;
    uint16_t *px = (uint16_t *)s_wf_buf;

    /* Row and column maps precomputed once instead of a divide per pixel. */
    static uint16_t colmap[RIGHT_W];
    static uint16_t rowmap[WF_H];
    for (int x = 0; x < RIGHT_W; x++) colmap[x] = (uint16_t)(x * WSPR_WF_COLS / RIGHT_W);
    /* out row 0 is the NEWEST row, so display y maps straight through and the
     * newest data lands at the top - the panadapter's convention. */
    for (int y = 0; y < WF_H;    y++) rowmap[y] = (uint16_t)(y * WSPR_WF_HIST_ROWS / WF_H);

    for (int y = 0; y < WF_H; y++) {
        const uint8_t *src = &s_wf_data[rowmap[y] * WSPR_WF_COLS];
        uint16_t *dst = &px[y * RIGHT_W];
        for (int x = 0; x < RIGHT_W; x++) dst[x] = wf_rgb565(src[colmap[x]]);
    }

    /* ---- letter markers (#360) ----
     *
     * ⭐ POSITIONED FROM THE HISTORY, NEVER BURNED INTO IT. The pixel loop
     * above rewrites the whole canvas from s_wf_data every time, so anything
     * written into that buffer is erased on the next repaint. The marks live in
     * wspr_rx.c; their y is derived here from the same row map the carpet uses,
     * so they scroll with their own cycle and age off the bottom for free.
     *
     * The anchor is the cycle-boundary line, found by scanning the display
     * buffer for the dashed marker rather than by counting rows.
     *
     * ⛔ BELOW THE LINE, NEVER ON IT (operator, 2026-09-08: "right now you
     * write on top of the dashed line and one can be in doubt what to assign
     * them to"). A boundary is BETWEEN two cycles, so a glyph straddling it
     * belongs to neither. The marks describe the cycle BELOW:
     * wf_mark_boundary() runs after a cycle's rows are published and row 0 is
     * the newest, so the line closes off the data beneath it. The row also
     * carries that cycle's own UTC time at its left end, so it can be matched
     * to a UTC group in the list without counting boundaries.
     *
     * ⚠ If the boundary has scrolled far enough down that the row will not fit
     * beneath it, the labels are HIDDEN. The alternative is clamping, which
     * puts them back above the line - onto the wrong cycle, silently, exactly
     * when they are hardest to check.
     *
     * ⛔⛔ AND THE SAME LIE ARRIVED BY A SECOND ROUTE, WHICH THE PARAGRAPH
     * ABOVE DID NOT COVER (operator screenshots, 2026-09-09). The scan below
     * finds the FIRST mark row from the top, which is always the NEWEST
     * boundary - but the marks in hand are whatever last finished DECODING,
     * and a window is decoded while the next one is already recording. So for
     * roughly the first 80 s of every cycle the letters and the time sat under
     * a line belonging to a different cycle, then jumped when the decode
     * landed. Three consecutive frames caught the whole sequence: 14:36 marks
     * under the line closing 14:38, then 14:38 correctly, then 14:38 again
     * under the line closing 14:40 with its own rows already scrolled off.
     * WSPR_WF_CYCLES is 1, so there is only ever ONE line on screen and there
     * is no older one to move them to - the honest answer is to draw them only
     * while the line on screen is their own, and otherwise not at all.
     *
     * ⭐ THE TIME IS NOT SUBJECT TO ANY OF THAT and is now drawn from
     * wspr_rx_boundary_cycle() the moment the line appears (operator: "the
     * timestamp can be printed as soon as the dashed line is visible ... and
     * do not need to wait for the stations to be decoded"). It labels the
     * LINE, which knows its own cycle at the instant it is drawn; only the
     * letters wait for the decoder. Hence two rebuild triggers and two clear
     * helpers, not one. */
    {
        /* ⭐ EVERY VISIBLE CYCLE IS LABELLED, NOT JUST THE NEWEST (operator,
         * 2026-09-09: "now that i have a 3min window to look at ... let it
         * continue down as long as it is visible together with the new cycle -
         * there is letters enough").
         *
         * This only became safe once the alphabet stopped restarting each cycle
         * (#373): with A always meaning "leftmost of this cycle", two cycles on
         * screen would have shown two unrelated A's. Rolling letters make each
         * one unique across everything visible, so several cycles can be shown
         * at once and every mark still joins exactly one row of the list.
         *
         * Boundaries are laid down one per cycle in order, so the k-th line from
         * the top closes wspr_rx_boundary_cycle() - k * 120. Counting them is
         * exact; deriving k from a row number is not, because a cycle occupies
         * WSPR_WF_ROWS + WSPR_WF_MARK_ROWS rows. A marker is WSPR_WF_MARK_ROWS
         * thick, so a run of marked rows counts once. */
        static uint32_t marks_seq_seen  = 0xFFFFFFFFu;
        static int64_t  newest_seen     = -1;
        static lv_obj_t *time_lbl[MARK_TIME_MAX];
        static int       time_lbl_y[MARK_TIME_MAX];
        static int       time_lbl_n = 0;

        const int64_t newest_cycle = wspr_rx_boundary_cycle();
        const uint32_t marks_seq   = wspr_rx_marks_seq();
        const int row_h = lv_font_get_line_height(&qmx_mono_25);

        /* Every boundary in the ring, newest first. */
        int64_t bcyc[MARK_TIME_MAX + 2];
        int     by[MARK_TIME_MAX + 2];
        int     nb = 0;
        {
            int k = -1;
            bool prev_mark = false;
            for (int r = 0; r < WSPR_WF_HIST_ROWS && nb < (int)(sizeof(by)/sizeof(by[0])); r++) {
                const bool m = (s_wf_data[(size_t)r * WSPR_WF_COLS] == WSPR_WF_MARK);
                if (m && !prev_mark) {
                    k++;
                    const int y = r * WF_H / WSPR_WF_HIST_ROWS;
                    /* No room beneath it for a row of glyphs - the line is
                     * about to leave the pane, so say nothing rather than
                     * clamp a label upwards onto the wrong cycle. */
                    if (y + 3 + row_h <= WF_H) {
                        bcyc[nb] = (newest_cycle > 0)
                                 ? newest_cycle - (int64_t)k * 120 : 0;
                        by[nb]   = y;
                        nb++;
                    }
                }
                prev_mark = m;
            }
        }

        /* Rebuilt when a new line appears or a decode lands - a few times per
         * cycle, not per repaint. Positions are refreshed below every time. */
        if (newest_cycle != newest_seen || marks_seq != marks_seq_seen) {
            newest_seen    = newest_cycle;
            marks_seq_seen = marks_seq;

            mark_letters_clear();
            for (int i = 0; i < time_lbl_n; i++)
                if (time_lbl[i] && lv_obj_is_valid(time_lbl[i])) lv_obj_del(time_lbl[i]);
            time_lbl_n = 0;
            s_mark_time_lbl = NULL;

            for (int b = 0; b < nb; b++) {
                if (bcyc[b] <= 0) continue;

                /* The minute RANGE this line closes - see the note kept below. */
                if (time_lbl_n < MARK_TIME_MAX) {
                    time_t tt = (time_t)bcyc[b];
                    struct tm tmv;
                    gmtime_r(&tt, &tmv);
                    char ts[8];
                    snprintf(ts, sizeof(ts), "%02d-%02d",
                             tmv.tm_min, (tmv.tm_min + 2) % 60);
                    lv_obj_t *tl = mark_label_new(ts, 0xC8C8C8, 0x000000);
                    if (tl) {
                        time_lbl_y[time_lbl_n] = by[b];
                        time_lbl[time_lbl_n++] = tl;
                        if (b == 0) s_mark_time_lbl = tl;
                    }
                }

                wspr_mark_t marks[WSPR_MARKS_MAX];
                const int nmarks = wspr_rx_get_marks_for_cycle(bcyc[b], marks,
                                                               WSPR_MARKS_MAX);
                /* ⛔ DECODES FIRST AND NEVER DROPPED - they are the join to the
                 * S column and there are only ever a handful. The '?' marks
                 * then fill whatever room is left, each at its true tone or not
                 * at all: a marker whose position is a lie is worse than a
                 * missing one, which is what twenty '?' shoved into one run of
                 * punctuation taught us. */
                for (int pass = 0; pass < 2; pass++) {
                    for (int i = 0; i < nmarks && s_mark_lbl_n < MARK_LBL_MAX; i++) {
                        const bool decoded = (marks[i].ch != '?');
                        if (decoded != (pass == 0)) continue;
                        /* ⭐ CENTRE ON THE TRANSMISSION, NOT ITS LOWEST TONE. A
                         * WSPR signal is 4-FSK at 1.4648 Hz spacing, so it is
                         * 4.4 Hz wide and the decoder reports the BASE tone -
                         * which put every mark on the left edge of its trace. */
                        const float centre_hz = marks[i].freq_hz + WSPR_TX_HALF_WIDTH_HZ;
                        int x = (int)((centre_hz - WSPR_WF_LO_HZ) * (float)RIGHT_W /
                                      (WSPR_WF_HI_HZ - WSPR_WF_LO_HZ)) - MARK_W / 2;
                        /* ⛔ ONE SIGNAL, ONE MARK. The finder routinely returns
                         * several candidates on a single transmission - a real
                         * cycle gave 1430.79, 1434.36, 1436.37, 1440.22, 1442.14
                         * and 1444.06, six across 13 Hz - and stacking those
                         * vertically (which is what the first version of the
                         * offset did) turns a pile-up into a TOWER of question
                         * marks over one trace. That is the same fault #360
                         * already records in another form: a mark that says
                         * nothing true is worse than no mark.
                         *
                         * A '?' within a transmission's own width of a mark
                         * already placed is therefore the SAME signal and is
                         * dropped. A DECODE is never dropped - it carries a
                         * callsign, so two of them close together are two real
                         * stations, which is exactly the case the whole
                         * cluster-resolving effort exists to show. */
                        if (!decoded) {
                            bool same = false;
                            for (int k2 = 0; k2 < s_mark_lbl_n; k2++)
                                if (s_mark_lbl_cycle[k2] == bcyc[b] &&
                                    fabsf(s_mark_lbl_hz[k2] - marks[i].freq_hz)
                                        < 2.0f * WSPR_TX_HALF_WIDTH_HZ) { same = true; break; }
                            if (same) continue;
                        }
                        if (x < 0) x = 0;
                        if (x + MARK_W > RIGHT_W) x = RIGHT_W - MARK_W;
                        /* Whatever is left really is distinct, so where two of
                         * them are too close to draw side by side the later one
                         * steps DOWN a row. Down says nothing false - the x still
                         * marks the tone - where sideways would. */
                        int row = 0;
                        while (by[b] + 3 + (row + 1) * row_h <= WF_H) {
                            bool clash = false;
                            for (int k2 = 0; k2 < s_mark_lbl_n; k2++)
                                if (s_mark_lbl_cycle[k2] == bcyc[b] &&
                                    s_mark_lbl_row[k2] == row &&
                                    x < s_mark_lbl_x[k2] + MARK_W &&
                                    s_mark_lbl_x[k2] < x + MARK_W) { clash = true; break; }
                            if (!clash) break;
                            row++;
                        }
                        if (by[b] + 3 + (row + 1) * row_h > WF_H) continue;
                        char t[2] = { marks[i].ch, 0 };
                        lv_obj_t *l = mark_label_new(t, 0x000000, 0xFFFFFF);
                        if (!l) break;
                        s_mark_lbl_x[s_mark_lbl_n]     = x;
                        s_mark_lbl_y[s_mark_lbl_n]     = by[b];
                        s_mark_lbl_row[s_mark_lbl_n]   = row;
                        s_mark_lbl_hz[s_mark_lbl_n]    = marks[i].freq_hz;
                        s_mark_lbl_cycle[s_mark_lbl_n] = bcyc[b];
                        s_mark_lbl[s_mark_lbl_n++]     = l;
                    }
                }
            }
        }

        /* Positions refreshed every repaint: the lines scroll down the pane
         * between rebuilds, and the labels have to travel with them. A label
         * whose line has left the pane is hidden rather than clamped. */
        for (int b = 0; b < nb && b < time_lbl_n; b++) time_lbl_y[b] = by[b];
        /* Each mark's line, found by CYCLE. A cycle that has scrolled out of the
         * ring has no boundary left, so its marks are hidden rather than left
         * behind at whatever y they last had. */
        for (int i = 0; i < s_mark_lbl_n; i++) {
            int y = -1;
            for (int b = 0; b < nb; b++)
                if (bcyc[b] == s_mark_lbl_cycle[i]) { y = by[b]; break; }
            s_mark_lbl_y[i] = y;
        }
        for (int i = 0; i < time_lbl_n; i++) {
            if (!time_lbl[i] || !lv_obj_is_valid(time_lbl[i])) continue;
            if (time_lbl_y[i] + 3 + row_h > WF_H) {
                lv_obj_add_flag(time_lbl[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_clear_flag(time_lbl[i], LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_pos(time_lbl[i], RIGHT_X + 2, WF_Y + time_lbl_y[i] + 3);
            }
        }
        for (int i = 0; i < s_mark_lbl_n; i++) {
            if (!s_mark_lbl[i] || !lv_obj_is_valid(s_mark_lbl[i])) continue;
            const int my = (s_mark_lbl_y[i] < 0)
                         ? -1 : s_mark_lbl_y[i] + 3 + s_mark_lbl_row[i] * row_h;
            if (my < 0 || my + row_h > WF_H) {
                lv_obj_add_flag(s_mark_lbl[i], LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            lv_obj_clear_flag(s_mark_lbl[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(s_mark_lbl[i], RIGHT_X + s_mark_lbl_x[i], WF_Y + my);
        }
    }
    lv_obj_invalidate(s_wf_canvas);
}

void wspr_screen_view_tick(void)
{
    /* ⭐ BEFORE THE VISIBILITY GUARD, AND THAT IS THE WHOLE FIX (Dirk DK7CVD,
     * 2026-09-08: "it nearly always transmits on 40m and seldom on the other
     * two").
     *
     * Band hopping RETUNES THE RADIO. It was being driven from
     * refresh_left_extras(), i.e. from a screen repaint - so it only happened
     * while the WSPR page was the one on display. Swipe to the panadapter and
     * hopping silently stopped, while WSPR itself carried on transmitting on
     * whatever band it was left on. A radio action must not depend on which
     * screen the operator is looking at.
     *
     * ⚠ Everything below this line still belongs to the page and stays behind
     * the guard - hop_maybe() is the only thing here that acts on the world
     * rather than on pixels. It is safe on a hidden page: its own writes are
     * settings + CAT, and the one UI call it makes (bp_button_refresh) returns
     * immediately when the page has not been built. */
    hop_maybe();

    // ⛔ "hidden" alone is the WRONG question - this container is never
    // actually hidden by a full-screen overlay opening on top of it (Reader,
    // SelfSpotter, ...); it is merely drawn OVER. So this guard passed
    // (falsely) the whole time SelfSpotter was open, and everything below -
    // the marker/waterfall-push work included - kept running its full cost
    // underneath a screen nobody could see, competing with SelfSpotter's own
    // drawing for taskLVGL. Same fix as render.c's Tier-1 gate and
    // bg_feed_gate.c: ask ui_any_overlay_active() too, not just this page's
    // own flag.
    if (!s_container || lv_obj_has_flag(s_container, LV_OBJ_FLAG_HIDDEN)
                      || ui_any_overlay_active()) return;

    /* After the visibility guard: these read the spot store under its mutex and
     * walk a 256-entry ring, which is pure cost on a page nobody is looking at. */
    refresh_left_extras();
    hop_btns_refresh();

    /* ---- re-arm triggers, then the pending push ---------------------- */
    {
        const bool cat_now = cat_is_ready();
        const bool sim_now = wspr_sim_enabled();
        /* CAT coming back is what a QMX power cycle looks like from here, and a
         * power cycle reloads the radio's own band config - measured, it came
         * back on 30 m while 20 m was stored. */
        if (cat_now && !s_cat_was_ready) arm_dial_push("CAT came back");
        /* Simulation never touches the radio, so switching it OFF is the first
         * moment the radio's actual frequency starts to matter again. */
        if (!sim_now && s_sim_was_on)    arm_dial_push("simulation off");
        s_cat_was_ready = cat_now;
        s_sim_was_on    = sim_now;

        if (s_dial_push_left > 0) {
            if (!cat_now) {
                s_dial_push_left--;      /* wait for the link, do not give up yet */
                if (s_dial_push_left == 0)
                    ESP_LOGW(TAG, "dial: CAT never became ready - the radio keeps "
                                  "whatever frequency it is on");
            } else {
                SETTINGS_ON_HEAP(ds);
                settings_load_all(ds);
                const uint32_t want = ds->wspr_dial_hz;
                const uint32_t have = cat_get_frequency();
                if (want && have != want) {
                    /* Forced: the ordinary setter shares a 200 ms rate limit
                     * with the CAT poll, and the one write that decides whether
                     * this page hears anything at all must not be the one that
                     * gets dropped. */
                    cat_set_frequency_forced(want);
                    ui_update_frequency(want);   /* see the band-change note above */
                    s_dial_settle_us = esp_timer_get_time() + 3000000;
                    ESP_LOGW(TAG, "dial: pushed %lu Hz to the radio (was %lu)",
                             (unsigned long)want, (unsigned long)have);
                    /* The declared-power calibration is PER BAND - the same
                     * dBm can map to a different voltage, or become
                     * uncalibrated, on the new one. Re-resolve now rather
                     * than leaving the radio at whatever the OLD band's
                     * voltage happened to be. */
                    wspr_pa_apply_declared_dbm(ds->wspr_tx_dbm);
                } else if (want) {
                    ESP_LOGI(TAG, "dial: radio already on %lu Hz", (unsigned long)want);
                }
                /* The mode goes with the dial. Here rather than at page entry
                 * because this is the branch that has already established CAT
                 * is up - at entry the radio may not have answered yet, and a
                 * mode write into a dead link is how the dial push itself used
                 * to fail. */
                wspr_claim_mode();
                s_dial_push_left = 0;    /* one shot - never fight manual tuning */
            }
        }

        /* ⛔ THE DECLARED POWER FOLLOWS THE BAND, AND NOTHING WAS MAKING IT.
         *
         * Steffen OZ1LAV, 2026-09-20, after moving to 40 m: "PA 11.8 V = 3.6 W
         * when I told you to always make sure that it never exceed the limit
         * set up in the drawer..... Now that I open the drawer it immediately
         * changed to green PA 6.0 V = 1.0 W". The log has exactly ONE
         * declared-power apply in that whole window, at the instant the drawer
         * opened. So the radio sat above the declared limit from the band
         * change until he happened to look.
         *
         * The apply was wired to the dial WRITE, inside the branch above, and
         * to a dial push that is only armed by page entry, CAT returning and
         * simulation being switched off. Choosing a band arms none of them:
         * bp_apply() sets the dial and retunes directly, and so does the
         * automatic band HOP - which is the dangerous one, because it runs
         * unattended and every hop would leave the finals at the previous
         * band's voltage for a ~110 s key-down.
         *
         * ⭐ SAME SHAPE AS THE TOP-BAR (v1.12.1) AND BOOT-POWER (v1.14.3)
         * BUGS, AND THE SAME ANSWER: a state that must hold for a whole band
         * belongs in something RE-DERIVED, not in the two or three places that
         * happen to enter that band. Keyed on the STORED dial because that is
         * what wspr_pa_apply_declared_dbm() itself resolves the band from - so
         * this cannot be fooled by the radio still reporting the old frequency
         * during the 3 s settle window.
         *
         * One attempt per change, not per tick: the apply logs loudly when it
         * refuses (uncalibrated band, guard holding), and the TX-enable path in
         * wspr_rx.c retries before anything is keyed. */
        {
            static uint32_t s_pa_dial_applied = 0;
            const uint32_t dial_now = settings_get_wspr_dial_hz();
            if (cat_now && wspr_rx_running() && dial_now &&
                dial_now != s_pa_dial_applied) {
                s_pa_dial_applied = dial_now;
                wspr_pa_apply_declared_dbm(settings_get_wspr_tx_dbm());
            }
        }

        /* ⛔ AND SAY SO IF THEY EVER DISAGREE AGAIN.
         *
         * The push above is deliberately one-shot, so that this page never
         * fights a deliberate manual tune. The consequence is that if the radio
         * moves afterwards, WSPR carries on decoding whatever is arriving and
         * files every spot against `wspr_dial_hz` - the SETTING, which
         * wspr_rx_cycle_dial_hz() reads, not the radio. So the band on each
         * spot is simply wrong, and it is wrong silently.
         *
         * Found the hard way on 2026-09-08: the WSPR band button had drifted
         * under the top bar's Band hit zone, one tap opened the PANADAPTER's
         * band list, and the radio went to 1.840 MHz while this page kept
         * capturing and labelling everything 40 m. That cause is fixed in
         * ui.c, but the silence was the part that made it hard to see.
         *
         * Change-detected, so it says it once per disagreement rather than
         * every second. Deliberately a warning and not a correction: which of
         * the two is right is the operator's to decide, and this page must not
         * start yanking the dial back from under them. */
        {
            static uint32_t s_last_mismatch = 0;
            SETTINGS_ON_HEAP(ms);
            settings_load_all(ms);
            const uint32_t want = ms->wspr_dial_hz;
            const uint32_t have = cat_get_frequency();
            /* ⚠ AND NOT RIGHT AFTER ANY RETUNE OF THE PAGE'S DIAL. Only the
             * entry push armed the settle below, so every band hop (and the
             * web's wspr_dial_hz) logged a false mismatch 5 ms after its own
             * FA write: 708 of them in Mark N8MH's logs (2026-12-06), one
             * per hop, every one "old band vs new band". Arm the settle when
             * the page's dial CHANGES, whoever changed it. */
            static uint32_t s_seen_want = 0;
            if (want != s_seen_want) {
                s_seen_want = want;
                const int64_t until = esp_timer_get_time() + 3000000;
                if (until > s_dial_settle_us) s_dial_settle_us = until;
            }
            /* ⚠ NOT WHILE OUR OWN PUSH IS STILL IN FLIGHT. cat_get_frequency()
             * reports the last FA POLL, which lags a write by up to ~150 ms, so
             * without this the check fires on the push it was triggered by and
             * cries mismatch on every entry to this page - observed doing
             * exactly that, 2 ms after the push line. */
            if (cat_now && want && have && have != want &&
                esp_timer_get_time() > s_dial_settle_us) {
                s_mismatch_radio_hz = have;
                s_mismatch_page_hz  = want;
                if (have != s_last_mismatch) {
                    s_last_mismatch = have;
                    /* John W5JSS, 2026-09-26: "I don't understand what
                     * 'filed against the WSPR setting' means." Say what is
                     * actually reported to wsprnet and what to do, in words
                     * that do not need this source file to decode. */
                    ESP_LOGW(TAG, "dial MISMATCH: the radio is tuned to %lu.%06lu MHz "
                                  "but this page is set to %lu.%06lu MHz. Spots heard "
                                  "this cycle will be reported to wsprnet on the "
                                  "page's frequency, not the one you are really "
                                  "listening on, so they will show the wrong band. "
                                  "Set the band on this page to match the radio.",
                             (unsigned long)(have / 1000000UL),
                             (unsigned long)(have % 1000000UL),
                             (unsigned long)(want / 1000000UL),
                             (unsigned long)(want % 1000000UL));
                }
            } else {
                s_last_mismatch = 0;
                s_mismatch_radio_hz = 0;
                s_mismatch_page_hz  = 0;
            }
        }
    }

    /* Dial: select the standard entry matching the radio, so the picker shows
     * where we actually are rather than what was last tapped. A dial that is
     * not a standard WSPR frequency leaves the selection alone - the operator
     * has tuned off the sub-band and the picker should not pretend otherwise. */
    /* The radio may only have answered its band list AFTER the page was built,
     * so re-take it here - the picker is otherwise stuck with whatever was
     * known at construction (every band, if CAT was down). */
    {
        int n = wspr_bands_available(s_avail, (int)sizeof(s_avail));
        if (n != s_navail) s_navail = n;
    }
    /* And the button names whatever dial is in force, however it got there -
     * a hop, the web, or the radio's own knob. It is a label, so re-writing an
     * unchanged string costs nothing; lv_label_set_text early-outs on equal. */
    bp_button_refresh();

    /* TX and Duty, from settings so the web UI and the buttons cannot drift.
     *
     * While a burst is running the TX block goes UI_COLOR_TX_ACTIVE orange and
     * counts down: this project's rule for anything that keys the radio is
     * that the operator should never have to wonder whether it is
     * transmitting. 110 s is a long time to be unsure. */
    {
        SETTINGS_ON_HEAP(st);
        settings_load_all(st);

        char txt[48];
        int secs = 0;
        wspr_tx_state_t tst = wspr_tx_get_status(NULL, 0, &secs);

        /* ⚠ UNPROTECTED is said ON THIS PAGE, not only in the drawer.
         *
         * WSPR keys the PA for ~110 s out of every 120 and the finals overheat
         * at full power on that cycle. The guard defaults ON and switching it
         * off is deliberate and toasted - but someone who switched it off and
         * walked away had nothing in front of them saying so, and this is the
         * screen they are actually looking at. A protection whose absence is
         * invisible is a protection you cannot trust.
         *
         * Deliberately NOT a block. It is the operator's radio, and there are
         * legitimate reasons (a low supply, a dummy load, a QMX already turned
         * down). It just may not be silent. */
        bool unprotected = st->wspr_tx_en && !st->wspr_pa_reduce;

        /* ⛔ EVERY BRANCH BELOW MUST SET ITS OWN PLATE COLOUR, and one did not.
         * The "TX ON next m:ss" branch set no background at all, so the button
         * kept whatever the PREVIOUS state had left on it - in practice the
         * orange of ON AIR, long after the burst had finished. John W5JSS sent
         * a screenshot of exactly that: an orange plate while the radio was
         * merely counting down. */
        uint32_t plate;
        const bool swr_latched = ft8_tx_swr_tripped(NULL);
        if (swr_latched) {
            /* Mark N8MH, 2026-12-12: a 6 m trip stopped WSPR on every band
             * while this button went on counting down to the next burst. */
            snprintf(txt, sizeof(txt), "SWR TRIP\ntap to clear");
            plate = UI_COLOR_SURFACE_RAISED;
        } else if (tst == WSPR_TX_ACTIVE) {
            snprintf(txt, sizeof(txt), unprotected ? "TX  ON AIR\nFULL PWR" : "TX  ON AIR");
            plate = UI_COLOR_TX_ACTIVE;
        } else if (tst == WSPR_TX_ARMED) {
            snprintf(txt, sizeof(txt), "TX  in %d:%02d%s", secs / 60, secs % 60,
                     unprotected ? "\nFULL PWR" : "");
            plate = UI_COLOR_PRIMARY;
        } else if (st->wspr_tx_en && !cat_is_ready() && !settings_get_sim_mode_en()) {
            /* ⛔ No radio, no countdown (Mark N8MH, 2026-12-05): with the radio
             * gone the button still read "TX ON next 3:xx" for 23 minutes
             * while every arm was refused. Transmit stays ON as a setting;
             * the button says why nothing will go out. */
            snprintf(txt, sizeof(txt), "TX  ON  no radio");
            plate = UI_COLOR_SURFACE_RAISED;
        } else if (st->wspr_tx_en) {
            /* ⭐ COUNT DOWN WHENEVER TRANSMIT IS ON, not only while ARMED
             * (operator, 2026-09-02: "TX ON button never count down any more?
             * This was an important info").
             *
             * ⚠ I removed this without meaning to. The countdown used to be
             * visible because of a BUG: an arm that missed its own even minute
             * was scheduled for the NEXT one, so ARMED lasted nearly two
             * minutes and the button counted through it. Fixing that (this
             * release) made ARMED last about a second, and the countdown
             * vanished with it.
             *
             * So it comes back from the honest source: the time to the next
             * even minute, which is when a burst may start. It says "next"
             * rather than promising one, because the duty cycle is a random
             * roll taken at the boundary - at 50 % roughly every other slot
             * transmits, and claiming a burst that then does not happen would
             * be worse than saying nothing. */
            /* ⭐ TIME TO THE NEXT REAL BURST, not to the next opportunity.
             *
             * This asked wspr_tx_seconds_until_next_slot() for one release, and
             * the operator caught it immediately (2026-09-02): "when it reached
             * 00:00 then it started counting down again 01:20(!) I need to see a
             * REAL count down to the next TX." Quite right - the duty-cycle roll
             * was taken AT the boundary, so at zero there was still only a
             * duty_pct chance of anything happening, and most of the time the
             * counter simply restarted. It was counting down to a coin toss.
             *
             * The roll is now taken in advance (roll_next_tx_cycle in
             * wspr_rx.c), so there is a real answer to give.
             *
             * -1 means nothing is scheduled - duty 0, or the schedule was just
             * overtaken and the RX loop has not re-rolled yet. Say nothing then
             * rather than print 0:00, which would be the same lie in a
             * different shape. */
            int nxt = wspr_rx_seconds_to_next_tx();
            if (nxt >= 0)
                snprintf(txt, sizeof(txt), "TX  ON  next %d:%02d%s",
                         nxt / 60, nxt % 60, unprotected ? "\nFULL PWR" : "");
            else
                snprintf(txt, sizeof(txt), "TX  ON%s",
                         unprotected ? "\nFULL PWR" : "");
            plate = UI_COLOR_PRIMARY;     /* transmit is on and waiting - same as ARMED */
        } else {
            snprintf(txt, sizeof(txt), "TX  OFF%s",
                     unprotected ? "\nFULL PWR" : "");
            plate = UI_COLOR_SURFACE_RAISED;
        }
        lv_obj_set_style_bg_color(s_btn_tx, lv_color_hex(plate), 0);

        /* ⛔ THE TEXT COLOUR IS CHOSEN FROM THE PLATE, NOT FROM THE WARNING.
         *
         * It used to be "red whenever the finals are unprotected", on every
         * plate - and red on the orange ON-AIR plate is a contrast ratio of
         * 1.15:1. That is not a warning, it is an invisible one. John W5JSS,
         * 2026-09-18, with a screenshot: "red-orange text on an orange
         * background and is very hard to see ... maybe I have some peculiar
         * form of color blindness". He does not - 0xFF4010 on 0xFF6020 is
         * barely two shades apart and nobody could read it.
         *
         * ⚠ And the blue plate was just as bad at 1.50:1, which nobody had
         * reported because ARMED lasts about a second. Fixing only the orange
         * would have left the same fault in the state next to it.
         *
         * Measured (WCAG relative luminance), and the warning is NOT lost:
         * "FULL PWR" is in the text of every state already, so the alarm is
         * carried by words, which no plate colour can wash out.
         *
         *   plate                      text     contrast
         *   orange 0xFF6020 (ON AIR)   black     6.9:1   (was red, 1.15:1)
         *   blue   0x2a6fb0            white     5.3:1   (was red, 1.50:1)
         *   dark   0x252b33 (OFF)      red       4.1:1   red works HERE, and only here
         */
        uint32_t ink;
        if      (plate == UI_COLOR_TX_ACTIVE)     ink = 0x000000;   /* his own suggestion, and the right one */
        else if (plate == UI_COLOR_SURFACE_RAISED) ink = (unprotected || swr_latched) ? 0xFF4010 : 0xFFFFFF;
        else                                       ink = 0xFFFFFF;
        lv_obj_set_style_text_color(s_lbl_tx, lv_color_hex(ink), 0);
        if (strcmp(lv_label_get_text(s_lbl_tx), txt) != 0) {
            lv_label_set_text(s_lbl_tx, txt);
            tx_label_fit(txt);
        }

        /* ⭐ WHAT THE RADIO ACTUALLY DID, which until now only the browser was
         * told. The button says what is scheduled; this says what happened.
         *
         * Both figures come from the same accessors the /api/status handler
         * uses, so the two screens cannot drift - and neither is inferred from
         * a log line after the fact, which is how a measurement was once
         * attributed to the wrong burst (2026-08-29).
         *
         * Says nothing at all before the first burst rather than printing
         * zeroes: "0.0 W SWR 0.00" would be a measurement that was never made.
         * The PA line is shown as soon as the radio has answered, because it
         * describes the setting rather than a burst - and a guard that is
         * about to be applied is worth seeing before the first transmission,
         * not after it. */
        {
            /* Two lines, two meanings, two colours.
             *
             * ⛔ PA voltage USED TO be coloured by whether the retired guard
             * had the finals turned down (green "confirmed", amber
             * "pending", red "guard off") - that stopped meaning anything
             * once wspr_pa_guard_update() was neutered (2026-09-16, see its
             * own header in wspr_rx.c) and it never matched the "Declared
             * power" dropdown's own colours anyway. Now it is coloured
             * EXACTLY like that dropdown - the same WSPR_DBM_LIMIT/CAUTION
             * thresholds (wspr_tx.h), classified from the SAME real wattage
             * the voltage produces (power_cal_dbm_for_watts(),
             * power_cal_modal.c). Operator, 2026-09-16: "write PA 12.0 V =
             * 3.6 W in red(!) just like it is red in the Declared power
             * list ... now we have consistency!"
             *
             * Watts and SWR are the MEASUREMENT line, in the cyan
             * ft8_screen_view.c already uses for exactly this pair. Same
             * radio, same numbers, same colour on both screens. */
            char pa_s[40], ps_s[48];
            int   pa = cat_get_pa_voltage_x10();
            float pw, sw;

            /* Same "say the real wattage, not just the voltage" fix as the
             * drawer's Declared power hint and the TX burst-start log -
             * operator, 2026-09-16: "PA 3.8 V = 500 mW". pa_dbm stays -1
             * (unclassifiable) when the voltage is unknown or was never in
             * Calibrate Power's sweep (a hand-set value, or a band never
             * calibrated) - a colour or wattage that invented an answer
             * would be worse than an honest "don't know". */
            char    pa_wsuf[16] = "";
            int8_t  pa_dbm      = -1;
            if (pa >= 0) {
                const char *pa_band = adif_log_band_for_freq(cat_get_frequency());
                uint16_t pa_w_x100;
                if (pa_band && pa_band[0] &&
                    power_cal_watts_for_voltage(pa_band, (uint16_t)pa, &pa_w_x100)) {
                    if (pa_w_x100 < 100)
                        snprintf(pa_wsuf, sizeof(pa_wsuf), " = %u mW", (unsigned)pa_w_x100 * 10);
                    else
                        snprintf(pa_wsuf, sizeof(pa_wsuf), " = %u.%u W",
                                 pa_w_x100 / 100, (pa_w_x100 / 10) % 10);
                    pa_dbm = power_cal_dbm_for_watts(pa_w_x100);
                }
            }

            uint32_t pa_col;
            if (pa < 0) {
                /* ⛔ USED TO LEAVE THIS LINE BLANK, and on a fresh WSPR entry
                 * it stayed blank indefinitely: nothing queried PA voltage
                 * until the (now-retired) guard ran, which only happened once
                 * TX was switched on. So the operator's very first look at the
                 * page - RX-only, waiting for the first cycle - showed no PA
                 * line at all, the one time this safety figure most needs to
                 * be visible before anything transmits. Operator, 2026-09-14
                 * (with screenshots): "make sure PA is always visible."
                 * wspr_screen_view_show() now kicks a query on page entry,
                 * so this is a brief startup gap, not a standing one - shown
                 * as a neutral placeholder rather than nothing, and the query
                 * is re-asked every tick until it lands (cat_query_pa_voltage()
                 * only sets a flag, safe to call repeatedly). */
                snprintf(pa_s, sizeof(pa_s), "PA ...");   /* plain ASCII - the U+2026 ellipsis this
                                                            * used tofu'd, this font subset lacks it */
                pa_col = 0xB0B0B0;                       /* neutral - not a verdict yet */
                cat_query_pa_voltage();
            } else if (pa_dbm < 0) {
                /* ⛔ NEVER PRINT A BARE "PA 12.0 V" WE CANNOT INTERPRET
                 * (operator, 2026-09-19: "it should still never print
                 * PA 12.0 V").
                 *
                 * A voltage with no wattage beside it is the one reading on
                 * this page that looks like an answer and is not. It printed
                 * "PA 12.0 V" in neutral grey on an uncalibrated 40 m, which
                 * reads as a healthy setting - while the truth is that nothing
                 * here knows what the radio would put out.
                 *
                 * ⭐ AND IT SAYS NOTHING AT ALL UNTIL TX IS ASKED FOR. See
                 * s_tx_wanted_uncal: an operator who only listens is not
                 * shown a transmit problem. The voltage is not lost either
                 * way - it is in the log and in the drawer. */
                if (s_tx_wanted_uncal) {
                    const char *bn = wspr_band_name_for_dial(cat_get_frequency());
                    snprintf(pa_s, sizeof(pa_s), "%s%s not calibrated",
                             bn ? bn : "band", bn ? "m" : "");
                    pa_col = 0xFF4010;
                } else {
                    pa_s[0] = '\0';
                    pa_col = 0xB0B0B0;
                }
            } else {
                snprintf(pa_s, sizeof(pa_s), "PA %d.%d V%s", pa / 10, pa % 10, pa_wsuf);
                if      (pa_dbm >= WSPR_DBM_LIMIT)   pa_col = 0xFF4010;   /* same red as the dropdown */
                else if (pa_dbm >= WSPR_DBM_CAUTION) pa_col = 0xFFA040;   /* same amber */
                else                                 pa_col = 0x40D060;  /* same "fine" green */
            }

            /* ⛔ ONLY WHILE THE RADIO IS ACTUALLY KEYED. These two numbers are
             * a measurement of ONE burst, taken about 11 s into it - and the
             * next burst is a different measurement. The operator, 2026-09-12:
             * "TX W and SWR needs to go away when we are not TXing...... it
             * could change from cycle to cycle".
             *
             * Quite right, and it is the same rule the paragraph above already
             * applies to the FIRST burst: "0.0 W SWR 0.00" would be a
             * measurement that was never made, and 1.1 W left standing between
             * bursts is a measurement that is no longer being made. Both read
             * as current, and neither is. Nothing here is lost - the figure is
             * re-measured every burst and the browser keeps the last one.
             *
             * The PA line above deliberately does NOT do this: it describes the
             * SETTING, which is just as true between bursts as during one, and
             * the risk it guards against does not pause either. */
            const bool uncal = (pa >= 0 && pa_dbm < 0 && s_tx_wanted_uncal);
            if (tst == WSPR_TX_ACTIVE && wspr_tx_get_last_power_swr(&pw, &sw))
                snprintf(ps_s, sizeof(ps_s), "TX %.1f W  SWR %.2f", pw, sw);
            else if (uncal)
                snprintf(ps_s, sizeof(ps_s), "Calibrate Power first");
            else
                ps_s[0] = '\0';

            /* ⛔ A DIAL MISMATCH OUTRANKS BOTH LINES ABOVE.
             *
             * While the radio is not where this page thinks it is, the PA
             * voltage and the calibration notice both describe a band the
             * operator is not on - which is exactly how John W5JSS read
             * "160M is not calibrated" as wrong while his page showed 20 m.
             * Say where the radio actually is instead, in both lines. */
            bool mism = false;
            if (s_mismatch_radio_hz && s_mismatch_page_hz) {
                const char *rb = wspr_band_name_for_dial(s_mismatch_radio_hz);
                const char *pb = wspr_band_name_for_dial(s_mismatch_page_hz);
                char rbuf[16], pbuf[16];
                if (rb && rb[0]) snprintf(rbuf, sizeof(rbuf), "%sm", rb);
                else snprintf(rbuf, sizeof(rbuf), "%lu.%03lu MHz",
                              (unsigned long)(s_mismatch_radio_hz / 1000000UL),
                              (unsigned long)((s_mismatch_radio_hz % 1000000UL) / 1000UL));
                /* The page dial comes from our own band list, so a name is
                 * almost always available; "?" keeps the line short in the
                 * case where the operator has tuned off a standard dial. */
                if (pb && pb[0]) snprintf(pbuf, sizeof(pbuf), "%sm", pb);
                else             snprintf(pbuf, sizeof(pbuf), "?");
                /* ⛔ ONE LINE EACH, AND KEEP THEM SHORT. Seen on the glass
                 * 2026-10-01: the radio was on 14.000000 MHz, which is not a
                 * standard WSPR dial, so rbuf fell back to the long
                 * "14.000 MHz" form - "RADIO IS ON 14.000 MHz" wrapped onto a
                 * second line and landed on top of the line below it. The two
                 * labels are stacked at a fixed pitch and neither can grow.
                 * "tap here to free it" (19 chars) is the known-good width on
                 * this pane; both of these now stay inside it. */
                snprintf(pa_s, sizeof(pa_s), "RADIO: %s", rbuf);
                snprintf(ps_s, sizeof(ps_s), "PAGE: %s - misfiled", pbuf);
                pa_col = 0xFFA040;      /* amber: wrong, but nothing is broken */
                mism = true;
            }

            if (strcmp(lv_label_get_text(s_lbl_txi), pa_s) != 0)
                lv_label_set_text(s_lbl_txi, pa_s);
            lv_obj_set_style_text_color(s_lbl_txi, lv_color_hex(pa_col), 0);

            if (strcmp(lv_label_get_text(s_lbl_txi2), ps_s) != 0)
                lv_label_set_text(s_lbl_txi2, ps_s);
            /* Cyan is the MEASURED-power colour; the uncalibrated notice is not
             * a measurement, so it takes the warning colour instead. */
            lv_obj_set_style_text_color(s_lbl_txi2,
                mism  ? lv_color_hex(0xFFA040) :
                uncal ? lv_color_hex(0xFF4010) : lv_palette_main(LV_PALETTE_CYAN), 0);
        }

        /* The Duty readout that used to live here went to the drawer with its
         * button (2026-08-28). Nothing is left to update: TX above still shows
         * whether transmitting is armed at all, which is the part that changes
         * during a session. */
    }

    /* cycle position: the bar is the 120 s window, so it is a real clock
     * position rather than a progress guess. */
    time_t now = time(NULL);
    int into = (int)(now % 120);
    lv_bar_set_value(s_bar_cycle, into, LV_ANIM_OFF);

    /* ⭐ THE BAR AND ITS COUNTER GO TX-ORANGE WHILE THE RADIO IS KEYED, the
     * same UI_COLOR_TX_ACTIVE the TX button uses (operator, 2026-09-12: "i
     * would like the cycle progress bar and counter above to change colour to
     * the same as the TX ON AIR").
     *
     * They describe the same 120 s window the burst occupies, so during a
     * transmission they ARE the progress of that transmission - and one colour
     * saying "on air" in every place that means it is easier to read at a
     * glance than a single orange button elsewhere on the page.
     *
     * Change-detected: an identical style set still costs LVGL an invalidate,
     * and this runs every tick. */
    {
        char tj[48];
        bool on_air = wspr_tx_get_status(tj, sizeof(tj), NULL) == WSPR_TX_ACTIVE;
        static int s_bar_on_air = -1;               /* -1 = never painted */
        if ((int)on_air != s_bar_on_air) {
            s_bar_on_air = (int)on_air;
            lv_obj_set_style_bg_color(s_bar_cycle,
                lv_color_hex(on_air ? UI_COLOR_TX_ACTIVE : UI_COLOR_PRIMARY),
                LV_PART_INDICATOR);
            lv_obj_set_style_text_color(s_lbl_cycle,
                lv_color_hex(on_air ? UI_COLOR_TX_ACTIVE : UI_COLOR_PRIMARY_BORDER), 0);
        }
    }

    char c[48];
    /* ⭐ THE BAND, beside the cycle clock. Roy KI0ER, 2026-08-31: "Band could be
     * indicated in the section banner along with UTC." It goes here rather than
     * in the MODE title because this line already refreshes every second, and
     * with band hopping on the answer CHANGES - a band printed once when the
     * page was built would be wrong for most of the session, which is worse
     * than absent. Blank if the dial matches no WSPR band. */
    SETTINGS_ON_HEAP(bs); settings_load_all(bs);
    const char *bn = wspr_band_name_for_dial(bs->wspr_dial_hz);
    if (bn) snprintf(c, sizeof(c), "%sm   cycle  %d:%02d / 2:00", bn, into / 60, into % 60);
    else    snprintf(c, sizeof(c), "cycle  %d:%02d / 2:00", into / 60, into % 60);
    lv_label_set_text(s_lbl_cycle, c);

    /* status straight from the slot loop - change-detected, because writing an
     * identical string still costs LVGL an invalidate. */
    /* Recovery first, so the status below reports the outcome of this tick
     * rather than the previous one. A no-op unless the receiver is faulted and
     * the memory it was refused has since arrived. */
    wspr_rx_retry_if_faulted();

    /* ⛔ "receiver stopped" IS THE WRONG WORDING FOR A FAILURE, and it was the
     * only wording available: the out-of-memory status was written by the task
     * and then discarded, because the same wspr_rx_running() test that chose
     * the message was false. John W5JSS, 2026-10-18, spent a session on a page
     * whose receiver had died on entry and was never told. */
    const char *fault = wspr_rx_fault();
    const char *st = wspr_rx_running() ? wspr_rx_status()
                   : fault             ? fault
                                       : "receiver stopped";
    if (strncmp(st, s_last_status, sizeof(s_last_status)) != 0) {
        snprintf(s_last_status, sizeof(s_last_status), "%s", st);
        lv_label_set_text(s_lbl_status, s_last_status);
    }

    /* Waiting for the next cycle boundary: dim the stale carpet and say so.
     * Change-detected on the SECOND, not written every tick - an identical
     * string still costs LVGL an invalidate, and this sits over a 944x250
     * canvas. */
    if (s_wf_wait_lbl && s_wf_canvas) {
        int wsec = wspr_rx_waiting_secs();

        /* ⛔ A TRANSMIT CYCLE IS A STALE CARPET TOO, AND IT WAS THE ONE CASE
         * THIS DID NOT COVER. The operator, 2026-09-12: "the wf should stop
         * when we TX - why show it - any reason?" There is none.
         *
         * The receiver genuinely IS stood down for the whole burst - wspr_rx.c
         * publishes no rows at all during a TX cycle, on this operator's own
         * instruction of 2026-09-02 ("I need it to not move at all"). But
         * wspr_rx_waiting_secs() only describes the waiting-for-boundary
         * window; the TX cycle takes a different path out of the slot loop and
         * never touches s_wait_secs, so it reported -1 and the carpet stayed at
         * full brightness for ~110 s showing the PREVIOUS cycle's picture.
         * Frozen and bright is exactly the "indistinguishable from a page that
         * has died" state the waiting dim was added to fix - same fault, one
         * state along.
         *
         * Dimmed rather than blanked, for the reason the waiting case already
         * gives: what is on screen is real data from the last cycle and is
         * still worth reading. -3 as the change-detect key because -2 already
         * means "never painted". */
        char tj[48];
        bool tx_now = wspr_tx_get_status(tj, sizeof(tj), NULL) == WSPR_TX_ACTIVE;
        int key = tx_now ? -3 : wsec;

        if (key != s_wf_wait_shown) {
            s_wf_wait_shown = key;
            if (tx_now) {
                lv_label_set_text(s_wf_wait_lbl,
                                  "transmitting - not receiving this cycle");
                lv_obj_clear_flag(s_wf_wait_lbl, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(s_wf_wait_lbl);
                lv_obj_set_style_opa(s_wf_canvas, LV_OPA_40, 0);
            } else if (wsec >= 0) {
                char w[64];
                snprintf(w, sizeof(w), "waiting for the next cycle - %d s", wsec);
                lv_label_set_text(s_wf_wait_lbl, w);
                lv_obj_clear_flag(s_wf_wait_lbl, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(s_wf_wait_lbl);
                lv_obj_set_style_opa(s_wf_canvas, LV_OPA_40, 0);
            } else {
                lv_obj_add_flag(s_wf_wait_lbl, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_style_opa(s_wf_canvas, LV_OPA_COVER, 0);
            }
        }
    }

    /* the captured window, repainted only when a new one has landed */
    uint32_t seq = wspr_rx_waterfall_seq();
    if (seq != s_wf_seen && s_wf_canvas) {
        if (!s_wf_data)
            s_wf_data = heap_caps_malloc(WSPR_WF_HIST_ROWS * WSPR_WF_COLS,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_wf_data && wspr_rx_get_waterfall(s_wf_data)) {
            s_wf_seen = seq;
            repaint_waterfall();
        }
    }
    /* ⭐ A NEW LETTER MUST NOT WAIT FOR THE CARPET. The marks are drawn from
     * inside repaint_waterfall(), which above is driven only by a new row
     * landing - so a decode publishing mid-row would sit invisible until the
     * carpet next moved, and during the decode-only stretch of a cycle that
     * could be the whole point of publishing early. Cheap: this fires a few
     * times per cycle, once per decode, not per frame. */
    else if (s_wf_canvas && s_wf_data && wspr_rx_marks_seq() != s_marks_seq_seen) {
        s_marks_seq_seen = wspr_rx_marks_seq();
        repaint_waterfall();
    }

    /* Repainted when a spot was ADDED - not when the COUNT changed. The count
     * saturates at the ring size and then never moves again, which froze this
     * list and the header below for five hours of the 2026-08-24 overnight run
     * while the receiver decoded normally throughout. */
    int n = (int)wspr_spots_seq();
    /* ⭐ A UNIT CHANGE IS A REASON TO REPAINT, and the sequence number is not
       the only thing that makes the rows wrong. This guard exists so a quiet
       band does not rebuild an unchanged list every second - but it also meant
       that switching to miles converted nothing already on screen until the
       next decode arrived, which on WSPR can be two minutes away or, on a dead
       band, never. Reported straight after the heading was fixed: "decoded data
       does not change either".

       Generalise it: a change-detected repaint must key on everything the
       render READS, not just on the data it lists. */
    const bool mi_now = wspr_dist_in_miles();
    /* ⛔ AND THE MARKS ARE A THIRD THING THE ROWS READ (#360), which the rule
     * stated immediately above would have caught if I had applied it to my own
     * new column. Spots are filed DURING the decode loop, so wspr_spots_seq()
     * moves and the list rebuilds - and marks_publish() only happens at the END
     * of that cycle's decode, a moment later. So the rows were built before any
     * letter existed and the S column came out blank on every row, while the
     * carpet above showed A and B perfectly. Caught on the bench 2026-09-08 in
     * the first cycle that decoded anything. */
    const uint32_t mk_now = wspr_rx_marks_seq();
    /* ⛔ AND THE TX STATE IS A FOURTH (Mark N8MH, 2026-12-06, photo): the empty
     * list below reads it to choose "Transmitting - not receiving this cycle",
     * but the guard did not key on it. When a burst ended with no new spot, the
     * text stayed for a whole receive cycle, until the next decode moved the
     * marks sequence - "it cleared next round". */
    char tjs[48];
    const bool tx_now = wspr_tx_get_status(tjs, sizeof(tjs), NULL) == WSPR_TX_ACTIVE;
    if (n == s_last_spot_count && mi_now == s_rows_miles && mk_now == s_rows_marks_seq &&
        tx_now == s_rows_tx)
        return;
    s_rows_miles = mi_now;
    s_rows_marks_seq = mk_now;
    s_rows_tx = tx_now;
    s_last_spot_count = n;

    /* BOTH numbers, because one of them alone is misread. "Heard 12 stations"
     * over a list showing 18 rows reads as a bug - the operator asked whether
     * the header was wrong within minutes of the list first working. It was
     * not: the header counts DISTINCT CALLSIGNS and the list has one row per
     * DECODE, so a station heard in four cycles is four rows and one station.
     *
     * "spots" is the WSPR word for a decode, so this is also the vocabulary
     * every other WSPR tool and wsprnet itself uses - saying both makes the
     * relationship obvious instead of leaving it to be worked out.
     *
     * ⚠ Neither figure is a session total. The ring holds WSPR_SPOT_RING (256)
     * entries, roughly eight cycles of a busy band, and older spots fall off
     * the end - so this is a rolling window, hours on a quiet band and about a
     * quarter of an hour on a crowded one. */
    int uniq = wspr_spots_unique_calls();
    int held = wspr_spots_count();
    char h[64];
    if (uniq == 0) snprintf(h, sizeof(h), "Heard nothing yet");
    else snprintf(h, sizeof(h), "%d station%s / %d spot%s",
                  uniq, uniq == 1 ? "" : "s", held, held == 1 ? "" : "s");
    lv_label_set_text(s_lbl_heard, h);

    /* ⛔ `held`, NOT `n`. `n` is the SEQUENCE - the name s_last_spot_count is a
     * fossil from when it really was a count - so after Clear it is whatever it
     * had climbed to and this test was simply never true with an empty ring.
     * The rows then fell through to the render below, which with nothing to
     * list writes nothing into a STATIC buffer and hands back its previous
     * contents. Tapping Clear looked like it did nothing at all until the next
     * decode overwrote the buffer. Operator, twice: "it does not clear it until
     * it rewrites at the next decode cycle". */
    if (held == 0) {
        /* ⭐ NOT "Listening..." WHILE THE RADIO IS KEYED (Roy KI0ER, 2026-09-01:
         * "while TX ON AIR is showing, over in the empty decodes list, it still
         * says listening ...").
         *
         * He filed it as cosmetic. It is not quite: during a transmit cycle the
         * receiver really is stood down - wspr_rx.c skips the capture entirely
         * and the status line says "transmitting" - so "Listening" was the one
         * part of the screen making a false statement, and it was doing it next
         * to a button reading TX ON AIR. Say what the radio is actually doing. */
        lv_label_set_text(s_lbl_rows,
            tx_now ? "Transmitting - not receiving this cycle" : "Listening...");
        return;
    }

    /* Static, never the stack - and in PSRAM, because it is read once per
     * second by a list rebuild and internal RAM is what the OTA verify runs
     * out of. colmap/rowmap above stay internal deliberately: colmap is read
     * once per PIXEL of a repaint. */
    EXT_RAM_BSS_ATTR static wspr_spot_t snap[VIEW_ROWS];
    int got = wspr_spots_get(snap, VIEW_ROWS);

    /* Grouped under the cycle each burst was heard in - the whole reason this
     * is a log and not a live list. */
    /* ⛔ STATIC AND IN PSRAM, NOT A STACK LOCAL. At 12 rows this was 1.5 KB on
     * the stack and got away with it; at 64 it is ~7.3 KB on taskLVGL, whose
     * stack is about 8 KB - and CLAUDE.md carries a list of crashes from
     * exactly this (the v0.20.1 pounce crash was an 11 KB array on this very
     * task, and the compiler reserves the frame at the prologue whether the
     * code path is taken or not). Safe as a static because this runs only on
     * taskLVGL, the same reasoning snap[] above uses. */
    EXT_RAM_BSS_ATTR static char buf[VIEW_ROWS * 120 + 256];
    /* ⛔ TERMINATE IT FIRST. It is static, so an early exit from the loop below
     * would otherwise publish the previous rebuild's text - see the note on the
     * `held == 0` test above, which is the same trap reached by a shorter
     * route. */
    buf[0] = 0;
    size_t off = 0;
    int64_t last_cycle = 0;
    for (int i = 0; i < got && off < sizeof(buf) - 96; i++) {
        /* The cycle time is the row FIRST COLUMN, printed once per cycle and
         * blank for the rest. It used to be a line of its own preceded by a
         * blank line - two lines per cycle to carry five characters, which on
         * a pane this size was most of the log. A 3-spot cycle went 5 -> 3. */
        char utc[8] = "";
        if (snap[i].cycle_utc != last_cycle) {
            last_cycle = snap[i].cycle_utc;
            cycle_label(utc, sizeof(utc), last_cycle);
        }
        char row[224];   /* grew with the BND column - -Werror=format-truncation */
        fmt_row(row, sizeof(row), &snap[i], utc);
        off += snprintf(buf + off, sizeof(buf) - off, "%s\n", row);
    }
    lv_label_set_text(s_lbl_rows, buf);
}
