// Spots lane rendering. Contract and layout rationale in spots_lane.h.

#include "spots_lane.h"
#include "feat/olivia_mode.h"   /* rtty_variant */
#include "ui.h"
#include "ui_mode.h"
#include "ui_theme.h"
#include "net/spots.h"
#include "adif/adif_log.h"
#include "storage/settings.h"
#include "cat.h"
#include "util/bandplan.h"
#include "display/display.h"
#include "rtty_screen_view.h"

#include "esp_heap_caps.h"
#include "esp_log.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "spots_ui";

// Object pool sizes. Lines are cheap (a 2 px rect), labels are not - each is an
// LVGL label with its own text buffer - so there are deliberately more lines
// than labels: at high density this degrades to "a line for every spot, names on
// the ones worth naming" rather than dropping spots entirely.
#define MAX_TICKS   40
#define MAX_LABELS  16

/* How many spots the lane will DRAW in one window, newest first. See the long
 * comment at the selection site for the measurement and for what is NOT
 * claimed about it. MAX_LABELS above caps how many get a NAME; this caps how
 * many exist on screen at all. */
#define SPOTS_LANE_MAX_VISIBLE 30

// Vertical layout (operator's, 2026-08-05): the block of callsigns is CENTRED on
// the middle of the spectrum, and each line drops from its own label DOWNWARDS to
// the frequency axis at the bottom - so the line points at the frequency it
// marks. An earlier version ran the line upwards from the label to the top of the
// spectrum, which pointed at nothing.
//
// The block is centred rather than started at the middle so the lowest row still
// has room for a usable line: with three rows beginning at mid, row 2 had only
// 25 px left to reach the axis.
//
// The label pass therefore has to run BEFORE the line pass, since where the line
// starts depends on which row the name landed in.
#define SPOT_FONT   (&lv_font_montserrat_22)
#define ROW_H       25    // montserrat_22 plus a little breathing room
#define LABEL_ROWS   3    // see pick_row()
#define LABEL_PAD    5    // horizontal clearance between two labels in a row
#define LABEL_EXT_CLICK 10  // fingertip margin around a label's hit area

// Off-screen counters. Inset from the screen border because a target flush
// against the edge is awkward to hit - your fingertip runs out of glass - and
// backed by a dedicated hit rectangle roughly a fingertip and a half in size.
// A big ext_click_area on the label could not work: LVGL clips it to the parent,
// and the label already sits at the parent's bottom edge, so it could only grow
// upwards. That is why the first attempt still felt unhittable.
#define EDGE_INSET   6
#define EDGE_HIT_W   140
#define EDGE_HIT_H   80

// The line is drawn at the SAME opacity as its callsign (operator's request), so
// the two read as one object and a faint spot is faint in both. See-through comes
// from the line being 2 px wide, not from dimming it. The label's dark backing is
// what keeps bright text legible where it crosses a strong signal.
#define LABEL_BG_OPA  120     // of 255, behind the text only

#define FONT_H        22      // montserrat_22, for the geometry helpers below

// Age fades the spot out: a POTA spot is a claim about *now*, and an hour-old
// one pointing at an empty frequency is worse than no spot at all.
// Gone at SPOT_MAX_AGE_S, the age the store drops a spot at (spots.h), with
// the same shape as before: full for the first sixth, half at the midpoint.
// Was 5/15/30 minutes until 2026-11-29; now 100 s / 5 min / 10 min.
#define AGE_GONE_S   (SPOT_MAX_AGE_S)
#define AGE_FULL_S   (SPOT_MAX_AGE_S / 6)
#define AGE_HALF_S   (SPOT_MAX_AGE_S / 2)

// Colours are semantic, not decorative:
//   amber = POTA activation, green = RBN skimmer, grey = already worked on this
//   band. Grey is the important one - it answers "do I need this station?"
//
// Deliberately BRIGHT (operator's request): these sit over a live spectrum with
// a vivid green trace, so a mid-tone would disappear into it. Worked-before is
// the only muted one, and even that is light enough to read - it needs to be
// legible but not to compete for attention.
// Shared with the settings-drawer checkboxes now (spots_lane.h) - see that
// header's own comment. #define'd here to the same names so nothing else in
// this file has to change.
#define COL_POTA    SPOTS_COL_POTA
#define COL_RBN     SPOTS_COL_RBN
#define COL_WORKED  0xC0C0C0
// An activation spot the RBN independently heard on the same frequency. The
// duplicate entry is gone (spots.c folds it in), so this colour is the only
// remaining sign that two sources agree - and agreement is worth showing: it
// separates "somebody says they are there" from "a receiver copied them just
// now". Deliberately a brighter POTA amber rather than a new hue, because it
// is the same KIND of spot, only better evidenced.
#define COL_CONFIRMED 0xFFF0B0

// Declared in spots.h and shared with the web path - see there for why. The
// Tab5 and the browser must classify a mode identically or their lanes differ.
spot_mode_t spot_mode_from_cat(const char *m)
{
    if (!m || !m[0]) return SPOT_MODE_OTHER;
    if (strstr(m, "CW"))  return SPOT_MODE_CW;
    if (strstr(m, "USB") || strstr(m, "LSB")) return SPOT_MODE_SSB;
    if (strstr(m, "DIG") || strstr(m, "DiGi") || strstr(m, "FT") ||
        strstr(m, "RTTY")) return SPOT_MODE_DIGI;
    return SPOT_MODE_OTHER;
}

// Two letters for the "showing everything" case: CW / SB / FT. Short on
// purpose - the lane is horizontally tight and every character a label grows
// is a character that pushes a neighbouring callsign off the row.
static const char *spot_mode_tag(spot_mode_t m)
{
    switch (m) {
    case SPOT_MODE_CW:   return "CW";
    case SPOT_MODE_SSB:  return "SB";
    case SPOT_MODE_DIGI: return "FT";
    default:             return NULL;
    }
}

// Operator, 2026-09-16 (same colour-scheme cleanup as spot_map_view.c's
// source_color()): the tag says the spot's MODE, not which network reported
// it, so it now uses ui_theme.h's shared mode palette instead of inheriting
// COL_POTA/COL_RBN - the callsign it's attached to still does, via
// s_w->colour[si] at the CALLSIGN label's own colour (see the two-label
// split in the render loop below - s_labels[]/s_tag_labels[]). LVGL 9 has no
// inline multi-colour text (the old "#RRGGBB text#" recolour markup was
// removed; the replacement is lv_span_group, a different widget this file's
// tap/drag geometry is not built around), so getting two colours on one row
// needs two label objects, not one. Chosen over the simpler "colour the
// whole label by mode" alternative because that made the tick (still
// source-coloured) disagree with its own label - shown to the operator as a
// side-by-side mockup, 2026-09-16, "Option 1" picked.
//
// spot_mode_t has one SSB bucket for both sidebands (spot_mode_from_cat()
// above never distinguishes USB/LSB), so UI_COLOR_MODE_USB stands in for
// "SB" - no worse a choice than the other, and consistent with how the
// band-plan strip's own single "Phone" colour already treats both alike.
static uint32_t spot_mode_color(spot_mode_t m)
{
    switch (m) {
    case SPOT_MODE_CW:   return UI_COLOR_MODE_CW;
    case SPOT_MODE_SSB:  return UI_COLOR_MODE_USB;
    case SPOT_MODE_DIGI: return UI_COLOR_MODE_DIGI;
    default:              return UI_COLOR_MODE_CW;   // unreachable: spot_mode_tag() already returns NULL for this case
    }
}

static lv_obj_t *s_lane;
static lv_obj_t *s_ticks[MAX_TICKS];
static lv_obj_t *s_labels[MAX_LABELS];
// Mode tag, positioned right after its callsign in s_labels[] - see
// spot_mode_color()'s own comment for why this is a second label object
// rather than coloured text inside the first. Not itself a tap target: the
// callsign label already is one (label_gesture_cb), and duplicating that
// onto a 2-letter tag would just be two overlapping hit areas for one spot.
static lv_obj_t *s_tag_labels[MAX_LABELS];
static lv_obj_t *s_edge_l, *s_edge_r;
static lv_obj_t *s_edge_l_hit, *s_edge_r_hit;   // generous invisible tap targets

static int       s_lane_h;         // = SPECTRUM_H; the overlay's own height
static int       s_lane_y;         // the overlay's top edge in SCREEN coords
static uint32_t  s_view_lo, s_view_hi;
static uint32_t  s_drawn_lo, s_drawn_hi;
static uint32_t  s_drawn_version = 0xFFFFFFFFu;
static bool      s_visible;

// Repaint scratch, allocated ONCE in PSRAM at build time.
//
// This must not live on the stack or in .bss. repaint() runs from an LVGL timer
// and from a touch handler, i.e. on taskLVGL's ~8 KB stack - the same path that
// took down v0.20.0 when ft8_qso_start() put an 11 KB snapshot array in its
// frame. And .bss would be internal RAM, the scarcest pool on this board (the
// watermark already reaches 0 KB). At SPOTS_MAX=200 this table is ~12 KB, so
// either mistake would be a real one.
typedef struct {
    spot_t   buf[SPOTS_MAX];
    uint16_t idx[SPOTS_MAX];      // index into buf, visible only, sorted by x
    int16_t  x[SPOTS_MAX];        // screen x, parallel to idx
    uint16_t order[SPOTS_MAX];    // index into idx, naming priority order
    uint32_t colour[SPOTS_MAX];   // per-spot, parallel to buf
    uint8_t  worked[SPOTS_MAX];   // per-spot, parallel to buf
    lv_opa_t opa[SPOTS_MAX];      // per-spot, parallel to buf
    int8_t   row[SPOTS_MAX];      // label row per VISIBLE index, -1 = unnamed
} work_t;
static work_t *s_w;

// What each drawn callsign points at, so a tap can act on it. The label carries
// its index here in user_data (stored +1, so 0 means "nothing").
/* The callsign rides along so a tap can record WHO is being worked, not just
 * where - the manual log window pre-fills from it (operator, 2026-10-27). */
typedef struct { uint32_t freq_hz; uint8_t mode; uint32_t colour; int16_t x;
                 char call[16]; } tap_target_t;
static tap_target_t s_label_target[MAX_LABELS];
static int          s_label_n = 0;      // how many labels are currently drawn

// Press-drag-release selection, the same gesture the FT8 decode list and the CW
// memory buttons use: press lights one up, dragging re-snaps to whichever
// callsign is nearest the finger, lifting acts on it (operator, 2026-08-05).
//
// The press must START on a label. That is what keeps the overlay click-through
// for the spectrum's own tap-to-tune, pan and pinch - only the callsigns are hit
// targets - and LVGL keeps delivering PRESSING and RELEASED to the object that
// took the press even once the finger has moved off it, which is exactly the
// behaviour this needs.
static int  s_sel  = -1;        // index into s_label_target / s_labels, -1 = none
static bool s_drag = false;     // a selection gesture is in progress

// Nearest OFF-screen spot on each side, within the current band. Drives the
// "<3" / "5>" counters, which are tappable: they are the only way to reach a
// spot you cannot see. 0 = nothing that side.
static tap_target_t s_off_l, s_off_r;

// ---- helpers ---------------------------------------------------------------

static int freq_to_x(uint32_t hz)
{
    if (s_view_hi <= s_view_lo) return -1;
    double span = (double)s_view_hi - (double)s_view_lo;
    /* Across the DRAWN view, which the CW page narrows to clear its keyer pane.
     * The lane sits on top of the spectrum, so it has to use the trace's
     * mapping - a spot 320 px from where its signal is drawn is worse than no
     * spot at all. ui_spec_x0() is 0 everywhere else, so the panadapter and
     * the host self-test below are unchanged. */
    const int x0 = ui_spec_x0();
    const int vw = DISPLAY_H_RES - x0;
    return x0 + (int)(((double)hz - (double)s_view_lo) / span * (double)vw);
}

// Full opacity while fresh, linearly down to half at AGE_HALF_S, hidden past
// AGE_GONE_S. An unparseable timestamp (heard_unix == 0) counts as fresh rather
// than ancient - suppressing a spot we simply could not date would hide real
// activity, which is the worse error.
static lv_opa_t age_opa(int64_t heard_unix, int64_t now)
{
    if (heard_unix <= 0) return LV_OPA_COVER;
    int64_t age = now - heard_unix;
    if (age < 0)          return LV_OPA_COVER;   // clock skew between us and the spotter
    if (age <= AGE_FULL_S) return LV_OPA_COVER;
    if (age >= AGE_GONE_S) return LV_OPA_TRANSP;
    if (age <= AGE_HALF_S) {
        // COVER -> 50% across [AGE_FULL_S, AGE_HALF_S]
        int32_t t = (int32_t)(age - AGE_FULL_S);
        int32_t d = AGE_HALF_S - AGE_FULL_S;
        return (lv_opa_t)(LV_OPA_COVER - (LV_OPA_COVER / 2) * t / d);
    }
    // 50% -> 15% across [AGE_HALF_S, AGE_GONE_S], so it visibly dies before it
    // vanishes instead of blinking out at full strength.
    int32_t t = (int32_t)(age - AGE_HALF_S);
    int32_t d = AGE_GONE_S - AGE_HALF_S;
    return (lv_opa_t)(LV_OPA_COVER / 2 - (LV_OPA_COVER / 2 - 38) * t / d);
}

// Ranking for which spots get a NAME when there is not room for all of them.
// Lower sorts first. Unworked beats worked (that is the whole point of looking
// at spots), and within a class the fresher one wins.
static int name_priority(int i, int64_t now)
{
    const spot_t *sp = &s_w->buf[i];
    int age_s = (sp->heard_unix > 0 && now > sp->heard_unix) ? (int)(now - sp->heard_unix) : 0;
    return (int)s_w->worked[i] * 100000 + age_s;
}

// Greedy row assignment. Pure, so the self-test can drive it directly: returns
// the row a label of width w starting at x can use, or -1 if every row is taken.
// row_end[] carries the right edge of the last label placed in each row and is
// advanced on success.
//
// THREE rows, raised from two when the font went 14 -> 22: the wider labels
// collided far more often, and a real 4-spot cluster on the 20 m CW POTA
// frequencies was getting only 2 names. The old argument against a third row was
// that it cost waterfall pixels - void now that this is an overlay, with free
// vertical space between the middle of the spectrum and its bottom edge.
static int pick_row(int x, int w, int row_end[LABEL_ROWS])
{
    for (int r = 0; r < LABEL_ROWS; r++) {
        if (x >= row_end[r] + LABEL_PAD) { row_end[r] = x + w; return r; }
    }
    return -1;
}

// ---- vertical geometry (pure, so the self-test can check it) ---------------

// Top of the label block, centred on the middle of the spectrum.
static int label_block_top(int h)
{
    int t = h / 2 - (LABEL_ROWS * ROW_H) / 2;
    return t < 2 ? 2 : t;
}

static int label_row_y(int h, int row) { return label_block_top(h) + row * ROW_H; }

// Where a spot's line starts: just under its own label, running to the axis.
// Only ever called for a NAMED spot - a line with no callsign above it says
// "something is here" without saying what, which just clutters the trace
// (operator's call, 2026-08-05). No label, no line.
static int line_top_y(int h, int row) { return label_row_y(h, row) + ROW_H; }

static void hide_all(void)
{
    for (int i = 0; i < MAX_TICKS; i++)  if (s_ticks[i])  lv_obj_add_flag(s_ticks[i],  LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < MAX_LABELS; i++) if (s_labels[i]) lv_obj_add_flag(s_labels[i], LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < MAX_LABELS; i++) if (s_tag_labels[i]) lv_obj_add_flag(s_tag_labels[i], LV_OBJ_FLAG_HIDDEN);
    if (s_edge_l) lv_obj_add_flag(s_edge_l, LV_OBJ_FLAG_HIDDEN);
    if (s_edge_r) lv_obj_add_flag(s_edge_r, LV_OBJ_FLAG_HIDDEN);
    // The tap targets go with them - an invisible live target over empty
    // spectrum would swallow tap-to-tune for nothing.
    if (s_edge_l_hit) lv_obj_add_flag(s_edge_l_hit, LV_OBJ_FLAG_HIDDEN);
    if (s_edge_r_hit) lv_obj_add_flag(s_edge_r_hit, LV_OBJ_FLAG_HIDDEN);
}

// ---- repaint ---------------------------------------------------------------

static void repaint(void)
{
    if (!s_lane || !s_visible || !s_w) return;

    // Never rebuild under a finger: a selection gesture is in progress, and
    // re-laying the labels out would move the thing being pointed at (and leave
    // s_sel indexing a different station). The picture is at most one second
    // stale, which is nothing next to yanking the target away mid-drag.
    if (s_drag) return;

    // Opting out simply draws nothing. Now that this is an overlay rather than a
    // strip it costs no layout height either way, so there is nothing to reflow.
    // ⛔ NOT settings_load_all(): this runs on the `render` task, and the stack
    // guard in settings.c caught it here with ~1.9 KB left against a 916 B
    // struct plus whatever the rest of this function needs. Three fields is all
    // it ever used.
    struct { uint8_t bandplan_region; bool spots_mode_filter; char my_grid[8]; } st;
    settings_get_spots_lane(&st.bandplan_region, &st.spots_mode_filter,
                            st.my_grid, sizeof(st.my_grid));
    if (!spots_any_source_enabled()) { hide_all(); return; }

    // Scope to the band we are ON, the same range /api/status uses. Taking the
    // whole table meant the Tab5 and the browser were counting different pools -
    // the off-screen arrows disagreed, and the two never showed the same
    // overview (operator, 2026-08-09). It is also what the arrows always claimed
    // to mean: "more spots this way ON THIS BAND", never on another one.
    //
    // ⛔ ui_get_dial_freq_hz(), NOT cat_get_frequency(), and NO wide-open
    // fallback. Both were wrong in the same place and for the same reason.
    //
    // cat_get_frequency() returns 0 whenever the radio is off, unplugged or
    // silent, while the Tab5 goes on displaying the band it was last tuned to.
    // The old `dial ? ... : 0` then left lo/hi at 0..0xFFFFFFFF, so the query
    // took the WHOLE store - every band at once. Measured on a bench build with
    // no radio attached: "lane: 0 visible, 0 drawn off L0 R35", 35 being the
    // entire store, spread over nine bands (160/80/40/30/20/17/15/12/10 m). The
    // arrows were offering to tune to a 160 m spot from a 20 m display.
    //
    // ui_get_dial_freq_hz() is the frequency the DISPLAY is working from, which
    // is the band the arrows are talking about. webserver.c's own spot payload
    // already used it (and said so in its comment) - this file was the instance
    // that never got updated, which is why the Tab5 and the browser disagreed
    // again: "< spots (15)" against "< spots (2)" on the same feed, same minute.
    //
    // When even that resolves to no band - never tuned since boot - the lane
    // draws nothing. "More spots this way ON THIS BAND" has no reading without
    // a band, and counting across all of HF is not a weaker answer, it is a
    // wrong one. Same rule as webserver.c, which omits the spots array entirely
    // in that case rather than sending the whole store. An empty lane here is
    // not a broken feed: a quiet band draws exactly the same nothing, and the
    // spectrum beside it keeps rendering.
    uint32_t lo_hz = 0, hi_hz = 0;
    {
        const bp_seg_t *segs = NULL;
        uint32_t dial = ui_get_dial_freq_hz();
        bandplan_region_t reg = bandplan_effective_region(
            (bandplan_region_t)st.bandplan_region, st.my_grid);
        int nseg = dial ? bandplan_get_segments(dial, reg, &segs) : 0;
        if (nseg > 0 && segs) { lo_hz = segs[0].lo_hz; hi_hz = segs[nseg - 1].hi_hz; }
    }
    if (hi_hz <= lo_hz) { hide_all(); return; }   // no band -> nothing to point at
    int n = spots_get_in_range_wait(s_w->buf, SPOTS_MAX, lo_hz, hi_hz, 20);
    if (n < 0) return;                 // lock busy: keep the current picture

    // Drop spots you cannot work in the mode you are actually in.
    //
    // Michael KZ4LY, 2026-08-10: "I was wandering through CW spots and
    // accidentally clicked on a digi spot and was suddenly accidentally
    // listening to the dulcet tones of FT8." Tapping a spot sets the MODE as
    // well as the frequency - which is the right behaviour, and exactly what
    // makes an unfiltered lane a trap rather than a convenience.
    //
    // Filtered here, at ingest, so everything downstream agrees: the labels,
    // the tick lines, and the off-screen "< spots (3)" counts. Filtering only
    // at draw time would leave those counts promising stations that are not
    // there when you jump to them.
    //
    // The mode is already on the spot - it has to be, since the tap uses it -
    // so this shows nothing new, it just stops offering what you did not ask
    // for. With the filter OFF the label carries a mode suffix instead (see
    // the label pass), because THEN the lane is genuinely ambiguous.
    if (st.spots_mode_filter) {
        spot_mode_t want = spot_mode_from_cat(cat_get_mode_str());
        if (want != SPOT_MODE_OTHER) {
            int keep = 0;
            for (int i = 0; i < n; i++)
                if (s_w->buf[i].mode == want || s_w->buf[i].mode == SPOT_MODE_OTHER)
                    s_w->buf[keep++] = s_w->buf[i];
            n = keep;
        }
    }

    /* Hard page rule, NOT the optional filter above: CW-only, not CW+DiGi.
     * First cut (2026-11-09 earlier) kept DIGI too, reasoning that the Digi
     * sub-band is reachable from here - true, but reachability and SPOT
     * SELECTION are different questions. Tapping a DIGI spot sets the mode to
     * DIGI (tune_to_spot() -> cat_mode_for_spot()), which takes the operator
     * OFF the CW page's own mode entirely - "no DiGi mode to be selected by
     * choosing a FT spot" (operator, 2026-11-09). The Digi sub-band itself
     * stays in reach for CW operation there (ui_page_range_hz(),
     * ui_cw_tune_clamp_hz() still allow it) - only FT8/FT4 ACTIVITY spots are
     * hidden, because a CW page has no business advertising a digital QSO to
     * tune into. SPOT_MODE_OTHER (unknown) is dropped too - an unlabelled spot
     * might be SSB or DIGI, and the page cannot afford to guess. */
    if (ui_mode_get() == UI_MODE_CW) {
        int keep = 0;
        for (int i = 0; i < n; i++)
            if (s_w->buf[i].mode == SPOT_MODE_CW)
                s_w->buf[keep++] = s_w->buf[i];
        n = keep;
    }
    /* Same rule on the RTTY page (operator, 2026-11-12: "spots the same way
     * if they exist"): only spots whose feed said RTTY. FT8/FT4 are DIGI too
     * and would otherwise fill the lane with signals this page cannot read. */
    if (ui_mode_get() == UI_MODE_RTTY) {
        int keep = 0;
        for (int i = 0; i < n; i++)
            if (s_w->buf[i].rtty)
                s_w->buf[keep++] = s_w->buf[i];
        n = keep;
        /* NavTex and WeFax are not ham bands: no spot belongs there. */
        if (rtty_variant() == RTTY_VAR_NAVTEX || rtty_variant() == RTTY_VAR_WEFAX ||
            rtty_variant() == RTTY_VAR_SSTV) n = 0;
    }

    hide_all();
    s_sel = -1;             // labels are about to be reassigned
    s_label_n = 0;

    int64_t now = (int64_t)time(NULL);

    // Per-spot properties computed ONCE. adif_log_contains_call_on_band() is a
    // linear scan of the worked-call cache, so calling it from both the colour
    // and the priority helper (as the first cut did) meant hundreds of scans per
    // second on the LVGL thread for nothing.
    for (int i = 0; i < n; i++) {
        s_w->worked[i] = (s_w->buf[i].call[0] &&
                          adif_log_contains_call_on_band(s_w->buf[i].call, s_w->buf[i].freq_hz)) ? 1 : 0;
        s_w->colour[i] = s_w->worked[i] ? COL_WORKED
                       : (s_w->buf[i].source == SPOT_SRC_RBN ? COL_RBN
                       : (s_w->buf[i].rbn_confirmed ? COL_CONFIRMED : COL_POTA));
        s_w->opa[i]    = age_opa(s_w->buf[i].heard_unix, now);
    }

    // The off-screen counts are scoped to the BAND we are looking at (on the CW
    // page, to its CW + DiGi range - see ui_page_range_hz()), not to all
    // of HF. Counting globally (the first cut) reported things like "51 <" while
    // every one of those spots was on 40 m and 80 m - an arrow inviting the
    // operator to tune somewhere that has nothing to do with where they are.
    // "Just outside this window, on this band" is the only reading that earns a
    // direction arrow.
    s_off_l.freq_hz = 0;
    s_off_r.freq_hz = 0;

    uint32_t band_lo = 0, band_hi = 0xFFFFFFFFu;
    {
        uint32_t mid = s_view_lo + (s_view_hi - s_view_lo) / 2;
        uint32_t lo, hi;
        /* The PAGE's range, not merely the band's: on the CW page that is the
         * CW + DiGi segments the tune clamp allows, and a counter pointing past
         * it invites a jump the page will refuse. */
        if (ui_page_range_hz(mid, &lo, &hi)) { band_lo = lo; band_hi = hi; }
    }

    // Split into visible / off-screen-left / off-screen-right.
    int vis_n = 0, off_l = 0, off_r = 0, vis_capped = 0;
    for (int i = 0; i < n; i++) {
        if (s_w->opa[i] == LV_OPA_TRANSP) continue;
        uint32_t f = s_w->buf[i].freq_hz;
        // Off-screen: count it, and remember the NEAREST one so the counter can
        // be tapped to jump there.
        if (f < s_view_lo) {
            if (f >= band_lo) {
                off_l++;
                if (f > s_off_l.freq_hz) { s_off_l.freq_hz = f; s_off_l.mode = (uint8_t)s_w->buf[i].mode; s_off_l.colour = s_w->colour[i]; }
            }
            continue;
        }
        if (f > s_view_hi) {
            if (f <= band_hi) {
                off_r++;
                if (!s_off_r.freq_hz || f < s_off_r.freq_hz) { s_off_r.freq_hz = f; s_off_r.mode = (uint8_t)s_w->buf[i].mode; s_off_r.colour = s_w->colour[i]; }
            }
            continue;
        }
        int x = freq_to_x(s_w->buf[i].freq_hz);
        if (x < ui_spec_x0() || x >= DISPLAY_H_RES) continue;
        s_w->idx[vis_n] = (uint16_t)i;
        s_w->x[vis_n]   = (int16_t)x;
        vis_n++;
    }

    /* ⛔ A CEILING ON WHAT THE LANE DRAWS, so band density stops mattering.
     *
     * Measured on bench1 2026-11-19. A spot tap walked the dial into the CW
     * segment and the lane went to `81 visible` in a 24 kHz window; the
     * panadapter ran at 3.4 fps with frames of `min 11 mean 284 max 881` - the
     * operator's "1 sec and run .2 sec". Cutting the feed (RBN FT8 dropped,
     * fbd9467e) took it to 19 visible and 9.4 fps.
     *
     * ⚠ WHAT IS NOT CLAIMED: that drawing the spots is the cost. draw ms was
     * 79-86 at 81 visible and 76-81 at 19 - essentially UNCHANGED. The frame
     * mean fell 284 -> 105 ms entirely in the NON-DRAW part. So this cap is
     * known to help and the mechanism is NOT understood. Do not write one in
     * later from memory of this comment.
     *
     * The cap exists because the feed cut alone leaves band density in charge:
     * a contest weekend can put 80 CW skimmer spots in one window with no FT8
     * involved, and we would be back. 30 is above the 19-26 seen in ordinary
     * use and well below the 81 that broke it.
     *
     * Newest kept, by heard_unix. Partial selection rather than a full sort:
     * 30 passes over at most 200, no allocation, and the x-sort below reorders
     * whatever survives. The off-screen counters are deliberately NOT capped -
     * they still report what is out there. */
    if (vis_n > SPOTS_LANE_MAX_VISIBLE) {
        for (int k = 0; k < SPOTS_LANE_MAX_VISIBLE; k++) {
            int best = k;
            for (int j = k + 1; j < vis_n; j++)
                if (s_w->buf[s_w->idx[j]].heard_unix >
                    s_w->buf[s_w->idx[best]].heard_unix) best = j;
            if (best != k) {
                uint16_t ti = s_w->idx[k]; s_w->idx[k] = s_w->idx[best]; s_w->idx[best] = ti;
                int16_t  tx = s_w->x[k];   s_w->x[k]   = s_w->x[best];   s_w->x[best]   = tx;
            }
        }
        vis_capped = vis_n - SPOTS_LANE_MAX_VISIBLE;
        vis_n = SPOTS_LANE_MAX_VISIBLE;
    }

    // Sort visible by x (insertion sort - the feed arrives roughly
    // frequency-ordered, so this is near-linear in practice).
    for (int i = 1; i < vis_n; i++) {
        int16_t xi = s_w->x[i]; uint16_t ii = s_w->idx[i];
        int j = i - 1;
        while (j >= 0 && s_w->x[j] > xi) { s_w->x[j+1] = s_w->x[j]; s_w->idx[j+1] = s_w->idx[j]; j--; }
        s_w->x[j+1] = xi; s_w->idx[j+1] = ii;
    }

    // Which visible spots deserve a name: best-priority first, capped by the
    // label pool.
    for (int i = 0; i < vis_n; i++) s_w->row[i] = -1;
    for (int i = 0; i < vis_n; i++) s_w->order[i] = (uint16_t)i;
    for (int i = 1; i < vis_n; i++) {
        uint16_t oi = s_w->order[i];
        int pi = name_priority(s_w->idx[oi], now);
        int j = i - 1;
        while (j >= 0 && name_priority(s_w->idx[s_w->order[j]], now) > pi) {
            s_w->order[j+1] = s_w->order[j]; j--;
        }
        s_w->order[j+1] = oi;
    }

    // Greedy row packing, best-priority first. Past LABEL_ROWS the display would
    // be an unreadable wall of text, so extra spots keep their line and lose only
    // their name.
    int row_end[LABEL_ROWS];
    for (int r = 0; r < LABEL_ROWS; r++) row_end[r] = -10000;
    int used = 0;
    for (int k = 0; k < vis_n && used < MAX_LABELS; k++) {
        int i  = s_w->order[k];
        int si = s_w->idx[i];
        const spot_t *sp = &s_w->buf[si];
        if (!sp->call[0]) continue;

        lv_obj_t *lb = s_labels[used];
        if (!lb) break;
        lv_obj_t *tg = s_tag_labels[used];
        // Only tag the mode when the lane is showing more than one. With the
        // filter on, every label is your mode and a tag would be noise on every
        // single one - the sleekest indicator is the one that is not drawn.
        const char *tag = st.spots_mode_filter ? NULL : spot_mode_tag(sp->mode);
        if (tag && sp->rtty) tag = "RY";   /* not "FT": the DIGI bucket also holds RTTY */
        lv_label_set_text(lb, sp->call);
        lv_obj_update_layout(lb);
        int call_w = lv_obj_get_width(lb);

        // Two labels, not one recoloured string - see spot_mode_color()'s
        // comment above for why (LVGL 9 dropped inline multi-colour text).
        int tag_w = 0;
        if (tag && tg) {
            lv_label_set_text(tg, tag);
            lv_obj_update_layout(tg);
            tag_w = lv_obj_get_width(tg);
        }
        int gap = (tag && tg) ? 4 : 0;
        int w = call_w + gap + tag_w;                   // combined block width
        int x = s_w->x[i] - w / 2;                      // centre the BLOCK on its tick
        if (x < ui_spec_x0()) x = ui_spec_x0();
        if (x + w > DISPLAY_H_RES) x = DISPLAY_H_RES - w;

        int row = pick_row(x, w, row_end);
        if (row < 0) continue;                          // no room: line only

        int y = label_row_y(s_lane_h, row);
        lv_obj_set_pos(lb, x, y);
        lv_obj_set_style_text_color(lb, lv_color_hex(s_w->colour[si]), 0);
        lv_obj_set_style_text_opa(lb, s_w->opa[si], 0);
        lv_obj_set_style_bg_opa(lb, (lv_opa_t)((int)LABEL_BG_OPA * s_w->opa[si] / 255), 0);
        // The callsign label is the tap target (the container cannot be, or it
        // would eat every spectrum gesture). It carries an index into
        // s_label_target[] rather than a bare frequency, because a tap has to
        // set the MODE too.
        s_label_target[used].freq_hz = sp->freq_hz;
        s_label_target[used].mode    = (uint8_t)sp->mode;
        s_label_target[used].colour  = s_w->colour[si];
        s_label_target[used].x       = (int16_t)s_w->x[i];   // the tick, for drag-snap
        snprintf(s_label_target[used].call, sizeof(s_label_target[used].call),
                 "%s", sp->call);
        lv_obj_set_user_data(lb, (void *)(uintptr_t)(used + 1));
        lv_obj_clear_flag(lb, LV_OBJ_FLAG_HIDDEN);

        if (tag && tg) {
            lv_obj_set_pos(tg, x + call_w + gap, y);
            lv_obj_set_style_text_color(tg, lv_color_hex(spot_mode_color(sp->mode)), 0);
            lv_obj_set_style_text_opa(tg, s_w->opa[si], 0);
            lv_obj_set_style_bg_opa(tg, (lv_opa_t)((int)LABEL_BG_OPA * s_w->opa[si] / 255), 0);
            lv_obj_clear_flag(tg, LV_OBJ_FLAG_HIDDEN);
        }

        s_w->row[i] = (int8_t)row;          // the line pass needs this
        used++;
        s_label_n = used;
    }

    // Lines: from just under each spot's own label DOWN to the frequency axis, so
    // the line points at the frequency it marks.
    //
    // ONLY for spots that got a name. A line with no callsign above it marks a
    // frequency without saying whose it is, which is clutter rather than
    // information - and on screen it read as a leftover from a label that had
    // just aged out. So: no label, no line.
    int tick_n = 0;
    for (int i = 0; i < vis_n && tick_n < MAX_TICKS; i++) {
        if (s_w->row[i] < 0) continue;          // unnamed: draw nothing at all
        int si = s_w->idx[i];
        lv_obj_t *t = s_ticks[tick_n];
        if (!t) break;
        int top = line_top_y(s_lane_h, s_w->row[i]);
        int len = s_lane_h - top;
        if (len < 4) len = 4;
        lv_obj_set_pos(t, s_w->x[i], top);
        lv_obj_set_size(t, 2, len);
        lv_obj_set_style_bg_color(t, lv_color_hex(s_w->colour[si]), 0);
        // Same opacity as the callsign, so line and name read as one object.
        lv_obj_set_style_bg_opa(t, s_w->opa[si], 0);
        lv_obj_clear_flag(t, LV_OBJ_FLAG_HIDDEN);
        tick_n++;
    }

    // ⛔ THESE COUNT OFF-SCREEN SPOTS ONLY, AND THAT IS NOT AN OVERSIGHT.
    //
    // On 2026-09-10 they were changed to include in-view spots that lost their
    // label to a full row - which is a real gap, since MAX_LABELS (16) over
    // LABEL_ROWS (3) drops plenty and they get no line either. It was reverted
    // the same evening, by the operator: "the edge counters should always show
    // what will be available when you click on it".
    //
    // He is right, and the reason is one line below: edge_l_click_cb() calls
    // tune_to_spot(&s_off_l), i.e. tapping the counter TUNES to the nearest
    // spot beyond that edge. The number is the label on a navigation control,
    // so it has to mean what the control does. An in-view spot is not somewhere
    // the tap can take you - you are already there.
    //
    // If the dropped-label gap is worth surfacing, it needs its own indicator
    // with its own action, not a second meaning bolted onto this one.
    //
    // Off-screen counts, so the lane says "there is more, that way" instead of
    // silently implying the band is empty outside the window.
    // Spelled out as "spots (N)" rather than a bare "<N": a lone number against the
    // edge of the spectrum gives no clue what it counts or that it can be tapped
    // (operator's request). The arrow still says which way they are.
    char b[24];
    // ⛔ THE LEFT COUNTER MUST FOLLOW ui_spec_x0(), AND IT IS RE-ALIGNED EVERY
    // REPAINT, NOT ALIGNED ONCE AT BUILD. The lane object is full width, so
    // LV_ALIGN_BOTTOM_LEFT means the screen's left edge - which on the CW page
    // is 256 px underneath the keyer pane. Operator-reported 2026-09-11: on the
    // CW page only "spots (n) >" was visible, never "< spots (n)". The right
    // one was fine because it anchors to the right edge, which no pane covers.
    // Build-time alignment cannot work here: the pane appears and disappears as
    // the operator swipes between pages, so the inset has to be re-applied -
    // which is also why the right label has always been re-aligned below.
    // Everything else in this file already respected x0 (freq_to_x(), the tick
    // clip, the label clamp); these two objects were the gap.
    const int ex0 = ui_spec_x0();      // CW page's keyer pane width; 0 elsewhere
    if (off_l > 0 && s_edge_l) {
        snprintf(b, sizeof(b), "< spots (%d)", off_l);
        lv_label_set_text(s_edge_l, b);
        // Coloured like the spot it will take you to, so it reads as part of the
        // same picture rather than as chrome (operator's request).
        lv_obj_set_style_text_color(s_edge_l, lv_color_hex(s_off_l.colour ? s_off_l.colour : COL_POTA), 0);
        lv_obj_align(s_edge_l, LV_ALIGN_BOTTOM_LEFT, ex0 + EDGE_INSET, -EDGE_INSET);
        lv_obj_clear_flag(s_edge_l, LV_OBJ_FLAG_HIDDEN);
        if (s_edge_l_hit) {
            lv_obj_align(s_edge_l_hit, LV_ALIGN_BOTTOM_LEFT, ex0, 0);
            lv_obj_clear_flag(s_edge_l_hit, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (off_r > 0 && s_edge_r) {
        snprintf(b, sizeof(b), "spots (%d) >", off_r);
        lv_label_set_text(s_edge_r, b);
        lv_obj_set_style_text_color(s_edge_r, lv_color_hex(s_off_r.colour ? s_off_r.colour : COL_POTA), 0);
        lv_obj_align(s_edge_r, LV_ALIGN_BOTTOM_RIGHT, -EDGE_INSET, -EDGE_INSET);
        lv_obj_clear_flag(s_edge_r, LV_OBJ_FLAG_HIDDEN);
        if (s_edge_r_hit) lv_obj_clear_flag(s_edge_r_hit, LV_OBJ_FLAG_HIDDEN);
    }

    s_drawn_lo = s_view_lo;
    s_drawn_hi = s_view_hi;
    s_drawn_version = spots_version();

    // Log only when the picture actually changes. The lane is on a display this
    // session cannot screenshot (the bench is behind a hotel subnet), so this is
    // how the mapping and the row packing get verified at all - and because it is
    // change-gated it stays silent while the view is still, instead of adding a
    // line a second to the diag ring.
    static int l_vis = -1, l_named = -1, l_l = -1, l_r = -1, l_cap = -1;
    if (vis_n != l_vis || used != l_named || off_l != l_l || off_r != l_r ||
        vis_capped != l_cap) {
        l_vis = vis_n; l_named = used; l_l = off_l; l_r = off_r; l_cap = vis_capped;
        /* capped is printed only when it bites, so its presence in a capture is
         * itself the evidence that band density reached the ceiling. */
        if (vis_capped)
            ESP_LOGI(TAG, "lane: %d visible (%d CAPPED, oldest dropped), %d drawn "
                          "(name+line) off L%d R%d | window %lu-%lu Hz",
                     vis_n, vis_capped, used, off_l, off_r,
                     (unsigned long)s_view_lo, (unsigned long)s_view_hi);
        else
            ESP_LOGI(TAG, "lane: %d visible, %d drawn (name+line) off L%d R%d | window %lu-%lu Hz",
                     vis_n, used, off_l, off_r,
                     (unsigned long)s_view_lo, (unsigned long)s_view_hi);
    }
}

// 1 Hz is enough: the feed refreshes once a minute and the only other thing
// that changes on its own is age. View changes repaint immediately via
// spots_lane_set_view(), so tuning does not wait for this tick.
static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_visible) return;
    repaint();
}

// ---- tap to tune -----------------------------------------------------------

// Tapping a CALLSIGN tunes to it. The tap target is the label itself, never the
// container: a transparent container over the whole spectrum would swallow
// tap-to-tune, the one-finger pan and pinch-zoom, all of which live there. Tiny
// targets are also why each label gets a generous ext_click_area.
// The CAT mode a spot should be worked in. NULL means "leave the mode alone" -
// an unknown mode is not a reason to change the radio out from under the
// operator. SSB splits at 10 MHz by the usual convention (LSB below, USB above).
static const char *cat_mode_for_spot(uint8_t mode, uint32_t hz)
{
    switch ((spot_mode_t)mode) {
    case SPOT_MODE_CW:   return "CW";
    case SPOT_MODE_DIGI: return "DIGI";
    case SPOT_MODE_SSB:  return hz >= 10000000u ? "USB" : "LSB";
    default:             return NULL;
    }
}

// Tune to a spot: frequency AND mode. Frequency alone is not much use - landing
// on a CW activation while the radio is in USB just gives you a whistle
// (operator's point, 2026-08-05).
//
// Bandwidth is deliberately NOT set here. The QMX keeps a filter per mode and
// reloads it on a mode CHANGE, so the right width follows from the mode by
// itself - and forcing one would collide with the hard-won SSB filter dance
// (MMSSB|Filter RX + MMSSB|Bandwidth + FW; suppression, see CLAUDE.md).
static void tune_to_spot(const tap_target_t *t, const char *what)
{
    if (!t->freq_hz) return;
    /* ⛔ This call BYPASSES ui_tune_commit() - it writes cat_set_frequency_forced()
     * directly, below - and was the one gesture that still could walk the CW page
     * out of its own band segment (operator, 2026-11-09: "the spots can ALSO send
     * the RX far outside the band plan"). ui_cw_tune_clamp_hz() is a no-op outside
     * CW mode, so this costs nothing anywhere else. */
    uint32_t hz = ui_cw_tune_clamp_hz(t->freq_hz);
    if (hz != t->freq_hz) {
        ESP_LOGI(TAG, "%s: %lu Hz is outside the CW page's range -> %lu Hz",
                 what, (unsigned long)t->freq_hz, (unsigned long)hz);
    }
    const char *mode = cat_mode_for_spot(t->mode, hz);
    ESP_LOGI(TAG, "%s -> %lu Hz mode=%s", what, (unsigned long)hz,
             mode ? mode : "(unchanged)");
    /* The still display must re-frame on this rather than hold: the operator
     * picked this signal, so it belongs on screen and not at an edge (Roy
     * KI0ER). Before the tune - the flag is consumed by the update it causes. */
    ui_note_frequency_jump();
    if (ui_mode_get() == UI_MODE_RTTY) {
        /* RTTY page: a spot's frequency is the station's MARK, which is what
         * Freq shows here - so the orange lines land on its two tones. The
         * mode is left alone: the page keeps the radio in its own mode. */
        rtty_screen_view_tune_mark_hz(hz);
        spots_note_pick(t->call, t->mode, hz);
        return;
    }
    cat_set_frequency_forced(hz);   // deliberate user action, bypass the rate limiter
    ui_update_frequency(hz);        // optimistic, same as tap-to-tune on the spectrum
    // Via the poll task: the LVGL thread must never write the CDC pipe directly
    // (it races the FA/MD/FW poll and the QMX answers '?;').
    if (mode) cat_request_mode(mode);
    /* Remember WHO, so the manual log window opens with the callsign already
     * in it. Kept in spots.c rather than here because the pick outlives this
     * lane - the operator tunes, works the station, then opens the log. */
    spots_note_pick(t->call, t->mode, hz);
}

void spots_lane_tune(const char *call, uint8_t mode, uint32_t freq_hz)
{
    tap_target_t t = {0};
    t.freq_hz = freq_hz;
    t.mode = mode;
    snprintf(t.call, sizeof t.call, "%s", call);
    tune_to_spot(&t, "list tap");
}

// Highlight: the callsign inverts - its own colour becomes the fill and the text
// goes dark. Unmistakable at a glance, and the same "invert to emphasise" idiom
// the FT8 decode list already uses for own-call rows.
static void set_highlight(int idx, bool on)
{
    if (idx < 0 || idx >= MAX_LABELS || !s_labels[idx]) return;
    lv_obj_t *lb = s_labels[idx];
    if (on) {
        lv_obj_set_style_bg_color(lb, lv_color_hex(s_label_target[idx].colour), 0);
        lv_obj_set_style_bg_opa(lb, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(lb, lv_color_hex(0x101010), 0);
    } else {
        lv_obj_set_style_bg_color(lb, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(lb, LABEL_BG_OPA, 0);
        lv_obj_set_style_text_color(lb, lv_color_hex(s_label_target[idx].colour), 0);
    }
}

// Nearest DRAWN callsign to a screen x. Unbounded on purpose: once the gesture
// has started on a spot, the finger is committed to picking one of them, so
// dragging past the last label should hold that label rather than select nothing.
static int nearest_label(int px)
{
    int best = -1, best_d = 0;
    for (int i = 0; i < s_label_n; i++) {
        if (!s_labels[i] || lv_obj_has_flag(s_labels[i], LV_OBJ_FLAG_HIDDEN)) continue;
        int d = px > s_label_target[i].x ? px - s_label_target[i].x
                                        : s_label_target[i].x - px;
        if (best < 0 || d < best_d) { best = i; best_d = d; }
    }
    return best;
}

static void select_at_point(void)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int idx = nearest_label(p.x);
    if (idx < 0 || idx == s_sel) return;
    if (s_sel >= 0) set_highlight(s_sel, false);
    s_sel = idx;
    set_highlight(s_sel, true);
}

static void label_gesture_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        lv_obj_t *lb = lv_event_get_target(e);
        int idx = (int)(uintptr_t)lv_obj_get_user_data(lb) - 1;
        if (idx < 0 || idx >= MAX_LABELS) return;
        s_drag = true;                 // freezes repaint - see repaint()
        if (s_sel >= 0 && s_sel != idx) set_highlight(s_sel, false);
        s_sel = idx;
        set_highlight(s_sel, true);
    } else if (code == LV_EVENT_PRESSING) {
        if (s_drag) select_at_point();
    } else if (code == LV_EVENT_RELEASED) {
        int idx = s_sel;
        if (s_sel >= 0) set_highlight(s_sel, false);
        s_sel  = -1;
        s_drag = false;
        if (idx >= 0) tune_to_spot(&s_label_target[idx], "spot pick");
    } else if (code == LV_EVENT_PRESS_LOST) {
        // Finger left the screen area or LVGL took the press away: abandon the
        // selection rather than tuning somewhere the operator did not confirm.
        if (s_sel >= 0) set_highlight(s_sel, false);
        s_sel  = -1;
        s_drag = false;
    }
}

// The off-screen counters are tappable: they are the only route to a spot that
// is not on screen, and tuning to it brings it into view.
static void edge_l_click_cb(lv_event_t *e) { (void)e; tune_to_spot(&s_off_l, "spot tap (off-screen left)"); }
static void edge_r_click_cb(lv_event_t *e) { (void)e; tune_to_spot(&s_off_r, "spot tap (off-screen right)"); }

// ---- build -----------------------------------------------------------------

/* One container holds every tick, label and hit zone, so the whole lane rides
 * the pan gesture by moving this single object - the same way s_label_bar and
 * the spectrum canvas do. Nothing is recomputed: the drag is whole pixels. */
void spots_lane_set_stroll_x(int off)
{
    if (s_lane) lv_obj_set_x(s_lane, off);
}

void spots_lane_build(lv_obj_t *parent, int y, int h)
{
    s_w = heap_caps_calloc(1, sizeof(work_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_w) {
        // Not fatal: the lane just stays empty. Better a missing strip than a
        // dead panadapter.
        ESP_LOGE(TAG, "no PSRAM for spots scratch (%u B) - lane disabled",
                 (unsigned)sizeof(work_t));
    }

    s_lane_h = h;
    s_lane_y = y;

    lv_obj_t *lane = lv_obj_create(parent);
    s_lane = lane;
    lv_obj_set_size(lane, DISPLAY_H_RES, h);
    lv_obj_align(lane, LV_ALIGN_TOP_LEFT, 0, y);
    // Fully transparent and NOT clickable: this sits on top of the whole
    // spectrum, so any background or any hit-testing here would either hide the
    // trace or eat tap-to-tune, the one-finger pan and pinch-zoom.
    lv_obj_set_style_bg_opa(lane, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(lane, 0, 0);
    lv_obj_set_style_radius(lane, 0, 0);
    lv_obj_set_style_pad_all(lane, 0, 0);
    lv_obj_clear_flag(lane, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(lane, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < MAX_TICKS; i++) {
        lv_obj_t *t = lv_obj_create(lane);
        // Size and position are set per-repaint (they depend on the label row);
        // this is just a starting shape.
        lv_obj_set_size(t, 2, h / 2);
        lv_obj_set_style_border_width(t, 0, 0);
        lv_obj_set_style_radius(t, 0, 0);
        lv_obj_set_style_pad_all(t, 0, 0);
        lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICKABLE);   // must not block the spectrum
        lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
        s_ticks[i] = t;
    }
    for (int i = 0; i < MAX_LABELS; i++) {
        lv_obj_t *lb = lv_label_create(lane);
        lv_obj_set_style_text_font(lb, SPOT_FONT, 0);
        lv_label_set_text(lb, "");
        // Dark backing so bright text stays readable where it crosses a strong
        // signal, kept translucent so the trace still shows through.
        lv_obj_set_style_bg_color(lb, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(lb, LABEL_BG_OPA, 0);
        lv_obj_set_style_pad_hor(lb, 2, 0);
        lv_obj_set_style_radius(lb, 2, 0);
        // The label is the gesture target. ext_click_area gives a fingertip
        // something to hit without making the drawn box any bigger; the press
        // only has to LAND on a callsign, after which dragging re-snaps to
        // whichever one is nearest (see label_gesture_cb).
        lv_obj_add_flag(lb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(lb, LABEL_EXT_CLICK);
        lv_obj_add_event_cb(lb, label_gesture_cb, LV_EVENT_PRESSED,    NULL);
        lv_obj_add_event_cb(lb, label_gesture_cb, LV_EVENT_PRESSING,   NULL);
        lv_obj_add_event_cb(lb, label_gesture_cb, LV_EVENT_RELEASED,   NULL);
        lv_obj_add_event_cb(lb, label_gesture_cb, LV_EVENT_PRESS_LOST, NULL);
        lv_obj_add_flag(lb, LV_OBJ_FLAG_HIDDEN);
        s_labels[i] = lb;

        // The mode tag, same backing/font, but NOT clickable - see its
        // pool's own comment above (the callsign label beside it is the tap
        // target; two overlapping hit areas for one spot would only confuse
        // label_gesture_cb about which one a drag started on).
        lv_obj_t *tg = lv_label_create(lane);
        lv_obj_set_style_text_font(tg, SPOT_FONT, 0);
        lv_label_set_text(tg, "");
        lv_obj_set_style_bg_color(tg, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(tg, LABEL_BG_OPA, 0);
        lv_obj_set_style_pad_hor(tg, 2, 0);
        lv_obj_set_style_radius(tg, 2, 0);
        lv_obj_add_flag(tg, LV_OBJ_FLAG_HIDDEN);
        s_tag_labels[i] = tg;
    }

    // Off-screen counts sit near the BOTTOM corners: the upper rows belong to the
    // callsigns, and the spectrum's top-right is the burger deadzone. Inset from
    // the very edge (EDGE_INSET) because a target flush against the screen border
    // is awkward to hit - your fingertip runs out of glass.
    //
    // Each gets a DEDICATED invisible hit rectangle rather than a big
    // ext_click_area on the label. ext_click_area is clipped to the parent, so on
    // a label already sitting at the parent's bottom edge it could only grow
    // upward - which is exactly why the first attempt still felt unhittable. The
    // rects are EDGE_HIT_W x EDGE_HIT_H, roughly a fingertip and a half, and they
    // are shown and hidden with their labels so an invisible live target never
    // sits over empty spectrum stealing tap-to-tune.
    s_edge_l_hit = lv_obj_create(lane);
    lv_obj_set_size(s_edge_l_hit, EDGE_HIT_W, EDGE_HIT_H);
    lv_obj_align(s_edge_l_hit, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_opa(s_edge_l_hit, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_edge_l_hit, 0, 0);
    lv_obj_set_style_pad_all(s_edge_l_hit, 0, 0);
    lv_obj_clear_flag(s_edge_l_hit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_edge_l_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_edge_l_hit, edge_l_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_edge_l_hit, LV_OBJ_FLAG_HIDDEN);

    s_edge_r_hit = lv_obj_create(lane);
    lv_obj_set_size(s_edge_r_hit, EDGE_HIT_W, EDGE_HIT_H);
    lv_obj_align(s_edge_r_hit, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_set_style_bg_opa(s_edge_r_hit, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_edge_r_hit, 0, 0);
    lv_obj_set_style_pad_all(s_edge_r_hit, 0, 0);
    lv_obj_clear_flag(s_edge_r_hit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_edge_r_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_edge_r_hit, edge_r_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_edge_r_hit, LV_OBJ_FLAG_HIDDEN);

    // Labels created AFTER the rects so they draw on top, and left NON-clickable
    // so the whole rect behaves as one uniform target.
    s_edge_l = lv_label_create(lane);
    lv_obj_set_style_text_font(s_edge_l, SPOT_FONT, 0);
    lv_obj_set_style_bg_color(s_edge_l, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_edge_l, LABEL_BG_OPA, 0);
    lv_obj_set_style_pad_hor(s_edge_l, 4, 0);
    lv_obj_set_style_radius(s_edge_l, 3, 0);
    lv_obj_clear_flag(s_edge_l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_edge_l, LV_ALIGN_BOTTOM_LEFT, EDGE_INSET, -EDGE_INSET);
    lv_obj_add_flag(s_edge_l, LV_OBJ_FLAG_HIDDEN);

    s_edge_r = lv_label_create(lane);
    lv_obj_set_style_text_font(s_edge_r, SPOT_FONT, 0);
    lv_obj_set_style_bg_color(s_edge_r, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_edge_r, LABEL_BG_OPA, 0);
    lv_obj_set_style_pad_hor(s_edge_r, 4, 0);
    lv_obj_set_style_radius(s_edge_r, 3, 0);
    lv_obj_clear_flag(s_edge_r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_edge_r, LV_ALIGN_BOTTOM_RIGHT, -EDGE_INSET, -EDGE_INSET);
    lv_obj_add_flag(s_edge_r, LV_OBJ_FLAG_HIDDEN);

    // Panadapter is the page the UI is built in; ui_apply_saved_mode() turns the
    // lane off afterwards if the saved page is FT8. Without this default the
    // lane would be built hidden and a boot straight into Panadapter would show
    // an empty strip.
    s_visible = true;

    lv_timer_create(tick_cb, 1000, NULL);
    ESP_LOGI(TAG, "spots overlay built over spectrum y=%d h=%d scratch=%uB", y, h,
             (unsigned)sizeof(work_t));
    spots_lane_selftest();
}

// ---- self-test -------------------------------------------------------------
//
// The lane is geometry, and geometry is exactly what cannot be checked by
// reading the code back. This bench has no way to see it either - the display is
// behind a subnet that blocks the screenshot endpoint - so the mapping and the
// row packing are verified the same way the CW copilot hints are: drive the real
// helpers with known inputs and assert the answers at boot. Cheap, and it runs
// on every unit, so a future refactor that breaks the mapping says so out loud
// instead of silently pointing callsigns at the wrong frequencies.

#define T_CHECK(cond, ...) do { if (!(cond)) { ESP_LOGE(TAG, "SELFTEST FAIL: " __VA_ARGS__); fails++; } } while (0)

// The overlay's height is passed in at build time, but the row geometry has to be
// checkable without it, so the test pins the value ui.c actually uses.
#define SPECTRUM_H_ASSUMED     200
/* ⛔ THESE THREE MUST TRACK ui.c's SPECTRUM_H_MIN / _DEF / _MAX (T216).
 * They are pinned here on purpose - the test has to be runnable without the
 * UI built - so a change to the drag range in ui.c has to be copied here. */
#define SPECTRUM_H_MIN_ASSUMED 100
#define SPECTRUM_H_MAX_ASSUMED 400

void spots_lane_selftest(void)
{
    int fails = 0;

    // --- x mapping. 48 kHz window, 1280 px wide.
    uint32_t save_lo = s_view_lo, save_hi = s_view_hi;
    s_view_lo = 14000000; s_view_hi = 14048000;

    int x_lo  = freq_to_x(14000000);
    int x_mid = freq_to_x(14024000);
    int x_hi  = freq_to_x(14048000);
    T_CHECK(x_lo == 0,               "left edge -> %d, want 0", x_lo);
    T_CHECK(x_mid == DISPLAY_H_RES / 2, "centre -> %d, want %d", x_mid, DISPLAY_H_RES / 2);
    T_CHECK(x_hi == DISPLAY_H_RES,   "right edge -> %d, want %d", x_hi, DISPLAY_H_RES);
    // A real one: 14.074 MHz (FT8) is 74/48 of the way past the low edge... i.e.
    // outside this window entirely, which must NOT silently clamp into view.
    T_CHECK(freq_to_x(14074000) > DISPLAY_H_RES, "14.074 should map off-screen right");
    // Quarter-window, the same fraction the axis labels use.
    T_CHECK(freq_to_x(14012000) == DISPLAY_H_RES / 4, "quarter -> %d", freq_to_x(14012000));

    // Zoomed in 8x (6 kHz span): 1 kHz must be ~213 px, so a tick can be told
    // apart from its neighbour 1 kHz away - the case the whole feature is for.
    s_view_lo = 14071000; s_view_hi = 14077000;
    int d = freq_to_x(14075000) - freq_to_x(14074000);
    T_CHECK(d > 200 && d < 226, "1 kHz at 8x -> %d px, want ~213", d);

    // --- age fade
    int64_t now = 1000000;
    T_CHECK(age_opa(now, now)              == LV_OPA_COVER,  "fresh spot not opaque");
    T_CHECK(age_opa(now - 60, now)         == LV_OPA_COVER,  "1 min old not opaque");
    T_CHECK(age_opa(0, now)                == LV_OPA_COVER,  "undated spot must stay visible");
    T_CHECK(age_opa(now + 120, now)        == LV_OPA_COVER,  "clock-skewed spot must stay visible");
    T_CHECK(age_opa(now - AGE_GONE_S, now) == LV_OPA_TRANSP, "SPOT_MAX_AGE_S old still drawn");
    T_CHECK(age_opa(now - AGE_GONE_S - 999, now) == LV_OPA_TRANSP, "ancient still drawn");
    lv_opa_t half = age_opa(now - AGE_HALF_S, now);
    T_CHECK(half > 100 && half < 140, "AGE_HALF_S old -> opa %d, want ~128", (int)half);
    // Monotonic: a spot must never get *more* solid as it ages.
    lv_opa_t prev = LV_OPA_COVER;
    for (int age = 0; age <= AGE_GONE_S; age += 30) {
        lv_opa_t o = age_opa(now - age, now);
        T_CHECK(o <= prev, "opacity rose at age %d (%d > %d)", age, (int)o, (int)prev);
        prev = o;
    }

    // --- two-row packing
    int re[LABEL_ROWS];
    for (int r = 0; r < LABEL_ROWS; r++) re[r] = -10000;
    T_CHECK(pick_row(100, 50, re) == 0, "first label should take row 0");
    T_CHECK(pick_row(100, 50, re) == 1, "overlapping label should fall to row 1");
    T_CHECK(pick_row(100, 50, re) == 2, "third overlapping label should fall to row 2");
    T_CHECK(pick_row(100, 50, re) == -1, "fourth overlapping label should be line-only");
    // Clear of all rows: back to row 0.
    T_CHECK(pick_row(400, 50, re) == 0, "well-separated label should return to row 0");
    // Exactly LABEL_PAD clear is allowed; one pixel less is not.
    int re2[LABEL_ROWS];
    for (int r = 0; r < LABEL_ROWS; r++) re2[r] = -10000;
    pick_row(0, 50, re2);
    T_CHECK(pick_row(50 + LABEL_PAD, 50, re2) == 0, "exactly LABEL_PAD clear should fit row 0");
    int re3[LABEL_ROWS];
    for (int r = 0; r < LABEL_ROWS; r++) re3[r] = -10000;
    pick_row(0, 50, re3);
    T_CHECK(pick_row(50 + LABEL_PAD - 1, 50, re3) == 1, "one px short should go to row 1");
    /* --- vertical geometry, AT EVERY HEIGHT THE DRAG CAN PRODUCE (T216).
     *
     * This used to check one pinned height because the spectrum had one. It
     * now has a range, and the row geometry is the part of this file most
     * likely to stop fitting at the short end - label_block_top() centres a
     * fixed LABEL_ROWS * ROW_H block, which cannot shrink. Checking only the
     * default would pass while the minimum pushed labels off the canvas. */
    static const int heights[] = { SPECTRUM_H_MIN_ASSUMED,
                                   SPECTRUM_H_ASSUMED,
                                   SPECTRUM_H_MAX_ASSUMED };
    for (unsigned hi = 0; hi < sizeof(heights) / sizeof(heights[0]); hi++) {
    const int H = heights[hi];
    // The label block is centred on the middle of the spectrum.
    int blk_top = label_block_top(H), blk_bot = blk_top + LABEL_ROWS * ROW_H;
    int blk_mid = (blk_top + blk_bot) / 2;
    T_CHECK(blk_mid > H / 2 - ROW_H && blk_mid < H / 2 + ROW_H,
            "H=%d: label block centre %d is not near mid-spectrum %d", H, blk_mid, H / 2);
    T_CHECK(blk_top >= 0, "H=%d: label block starts above the spectrum (%d)", H, blk_top);
    // Every row must fit, and its line must run DOWNWARDS with usable length.
    for (int r = 0; r < LABEL_ROWS; r++) {
        int ly = label_row_y(H, r);
        T_CHECK(ly + FONT_H < H, "H=%d: row %d text ends at %d, past the spectrum", H, r, ly + FONT_H);
        int top = line_top_y(H, r);
        T_CHECK(top > ly, "H=%d: row %d line starts at %d, ABOVE its own label at %d (must drop)", H, r, top, ly);
        T_CHECK(H - top >= 8, "H=%d: row %d line is only %d px to the axis", H, r, H - top);
    }
    // Rows must be ordered top to bottom.
    for (int r = 1; r < LABEL_ROWS; r++)
        T_CHECK(label_row_y(H, r) > label_row_y(H, r - 1), "H=%d: row %d is not below row %d", H, r, r - 1);
    }

    s_view_lo = save_lo; s_view_hi = save_hi;

    if (fails == 0) ESP_LOGI(TAG, "spots lane self-test: PASS");
    else            ESP_LOGE(TAG, "spots lane self-test: %d FAILURE(S)", fails);
}

lv_obj_t *spots_lane_obj(void) { return s_lane; }

int spots_lane_top_hit_y(void)
{
    if (!s_lane_h) return 0;        // not built yet
    return s_lane_y + label_block_top(s_lane_h) - LABEL_EXT_CLICK;
}

void spots_lane_set_geometry(int y, int h)
{
    if (!s_lane || h <= 0) return;
    if (y == s_lane_y && h == s_lane_h) return;
    s_lane_y = y;
    s_lane_h = h;
    lv_obj_set_size(s_lane, DISPLAY_H_RES, h);
    lv_obj_align(s_lane, LV_ALIGN_TOP_LEFT, 0, y);
    /* Ticks and labels are positioned per repaint from s_lane_h, so one
     * repaint is the whole update - nothing here needs to touch the pools. */
    if (s_visible) repaint();
}

void spots_lane_set_view(uint32_t lo_hz, uint32_t hi_hz)
{
    if (hi_hz <= lo_hz) return;
    if (lo_hz == s_view_lo && hi_hz == s_view_hi) return;
    s_view_lo = lo_hz;
    s_view_hi = hi_hz;
    if (s_visible) repaint();          // follow the VFO without waiting for the tick
}

void spots_lane_set_visible(bool visible)
{
    if (!s_lane) return;
    s_visible = visible;
    if (visible) {
        lv_obj_clear_flag(s_lane, LV_OBJ_FLAG_HIDDEN);
        repaint();
    } else {
        lv_obj_add_flag(s_lane, LV_OBJ_FLAG_HIDDEN);
    }
}
