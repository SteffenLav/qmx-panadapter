// TX tone picker - see ft8_tone_modal.h for why this exists.
//
// The design point that matters: a bare number entry is useless here. Asked to
// "pick a better frequency", an operator cannot know what is better without
// seeing what the band is actually doing (operator, 2026-07-28). So the modal
// leads with a live OCCUPANCY STRIP across the whole 200-2800 Hz FT8 passband,
// built from the very same bitmask ft8_find_clear_tone_hz_near() uses to make
// its automatic choice (ft8_tx_get_tone_occupancy) - so what you see is
// literally what the picker thinks, never a second opinion that could disagree.
// Free slots are also spelled out as numbers underneath, because "which ones
// are free" is a fair question to want answered in words.
//
// Three ways to land on a tone: tap the strip, -50/+50 nudge, or let "Find
// clear slot" choose. There is deliberately NO numeric entry: the whole system
// works on a 50 Hz grid (ft8_find_clear_tone_hz_near only ever returns
// FT8_TX_TONE_MIN_HZ + n*50, and guard bands are +/-1 slot), so the 52 cells of
// the strip ARE every meaningful choice - a typed 1437 is a value nothing else
// in the firmware reasons about. A plain-Hz mode was built for the app's
// frequency pad and then reverted (2026-07-28): it needed changes to shared
// ui.c code that the top-bar keypad and memory modal also depend on, which is
// real regression risk for zero added reach over tapping a cell.

#include "ft8_tone_modal.h"
#include "ft8_wf.h"
#include "esp_heap_caps.h"
#include "ui_theme.h"
#include "ui.h"
#include "ft8_qso.h"
#include "ft8_tx.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static const char *TAG = "ft8_tone_modal";

// Strip geometry. 52 slots at 21 px = 1092, and the panel is sized to exactly
// that plus its 24 px padding (1140) so the strip - and everything else laid
// out relative to it - is centred in the window with no per-element offsets.
// Cells are deliberately as wide as that allows: this is a finger target in the
// field, and at the original 16 px they were too fine to hit confidently. Rough
// taps are recoverable anyway via -50/+50 once the marker shows where you landed.
#define STRIP_SLOTS_MAX  64
#define STRIP_CELL_W     21
#define STRIP_CELL_GAP    0
#define STRIP_H          56
#define MARKER_W          5
#define MARKER_H         14

// Palette lives in the header now - the FT8 pane's mini strip draws the same
// data and must use the same colours (see ft8_tone_modal.h).
#define COL_FREE      FT8_TONE_COL_FREE
#define COL_BUSY      FT8_TONE_COL_BUSY
#define COL_UNKNOWN   FT8_TONE_COL_UNKNOWN
#define COL_PICK      FT8_TONE_COL_PICK
#define COL_PARTNER   FT8_TONE_COL_PARTNER
// Light grey while a finger is down and dragging: "you are moving this, nothing
// is committed yet". Deliberately far from COL_UNKNOWN's dark grey so a drag
// can't be mistaken for an unknown slot. Kept light grey by the operator's
// explicit decision (2026-07-29) after COL_PICK became white - do not "fix"
// this to a contrasting hue; the marker also grows while dragging, so size
// carries the state even where the two greys read as similar.
#define COL_DRAG      0xD0D4DA

static lv_obj_t *s_modal      = NULL;
static lv_obj_t *s_panel      = NULL;
static lv_obj_t *s_strip      = NULL;
// Two rows, EVEN above ODD, ALWAYS both (Roy KI0ER 2026-08-07): the picker used
// to show one strip - our window when armed, the union before - which left the
// operator choosing blind exactly when the choice is made (BEFORE arming). The
// tone picked is still ONE value; the rows just tell the truth about both
// windows it might land in.
static lv_obj_t *s_cells_e[STRIP_SLOTS_MAX];
static lv_obj_t *s_cells_o[STRIP_SLOTS_MAX];
static lv_obj_t *s_readout    = NULL;   // button: shows the tone, opens the freq pad
static lv_obj_t *s_readout_lbl = NULL;
static lv_obj_t *s_partner    = NULL;
static lv_obj_t *s_freelist   = NULL;   // "Free: 250, 300, ..." in words
static lv_obj_t *s_hint       = NULL;
static lv_obj_t *s_apply_btn  = NULL;
static lv_obj_t *s_apply_lbl  = NULL;   // carries the value: "Apply 1450 Hz"
static lv_obj_t *s_cancel_btn = NULL;
static lv_obj_t *s_marker     = NULL;   // amber pointer above the picked cell
static lv_obj_t *s_hold_cb    = NULL;   // "TX Hold" - WSJT-X's Hold Tx Freq
static lv_obj_t *s_hold_note  = NULL;   // spells out what the checkbox will do

/* The FT8 pane's waterfall rows, drawn under the strip on the same Hz axis. */
#define TWF_ROW_PX   2
#define TWF_H        (FT8_WF_ROWS * TWF_ROW_PX)
#define TWF_TICK_MS  200
static lv_obj_t *s_wf = NULL, *s_wf_mine = NULL, *s_wf_partner = NULL;
static uint16_t *s_wf_px = NULL;          // PSRAM
static uint32_t  s_wf_stride = 0;         // pixels
static int       s_wf_w = 0;
static uint32_t  s_wf_drawn = UINT32_MAX; // row count painted
static lv_timer_t *s_wf_tick = NULL;

static int  s_sel_hz   = FT8_TX_CQ_DEFAULT_FREQ_HZ;  // the value being edited
static bool s_sel_hold = false;   // hold state being edited (committed by Apply)
static int  s_n_slots  = 0;
static bool s_dragging = false;   // finger down on the strip right now

static int slot_to_hz(int slot)
{
    return FT8_TX_TONE_MIN_HZ + slot * FT8_TX_TONE_STEP_HZ;
}

static int hz_to_slot(int hz)
{
    int s = (hz - FT8_TX_TONE_MIN_HZ) / FT8_TX_TONE_STEP_HZ;
    if (s < 0) s = 0;
    if (s_n_slots > 0 && s >= s_n_slots) s = s_n_slots - 1;
    return s;
}

/* ⛔ THE OCCUPANCY ON SCREEN WENT STALE THE MOMENT THE PANEL OPENED.
 *
 * Randy N4OPI, 2026-10-02: "if I go to check for an open time slot, the TX Tone
 * pop-up window doesn't update in real time, whereas in the WebUI if I keep the
 * TX Tone panel open it will update at the end of each 15 second slot... I see
 * the slots change in the background but have to close the popup and reopen it
 * to get the latest slot utilization and make a fully informed selection."
 *
 * He is right and the cause was simple: refresh_view() ran on open and on a
 * tap, and this file had no timer at all. The web UI polls, which is why it
 * was right there and wrong here. Picking a tone off a frozen picture is
 * exactly the decision this panel exists to get right.
 *
 * The one thing the tick must not do is wipe a message the operator is still
 * reading: refresh_view() writes its own verdict for the selected slot, so the
 * two one-off hints (the "nothing clearer nearby" scan result and an apply
 * error) hold the tick off for a few seconds rather than being overwritten
 * within one. */
#define TONE_TICK_MS        1000
#define HINT_HOLD_MS        4000
static uint32_t s_hint_hold_until = 0;
static lv_timer_t *s_tick = NULL;

static void hint_hold(void) { s_hint_hold_until = lv_tick_get() + HINT_HOLD_MS; }

static void hint_set(const char *msg, uint32_t colour)
{
    if (!s_hint) return;
    lv_label_set_text(s_hint, msg ? msg : "");
    lv_obj_set_style_text_color(s_hint, lv_color_hex(colour), 0);
}

// Repaint the strip + the free-slot list + the readout from the CURRENT
// occupancy. Called on every show and after every change, so the picture can't
// drift from the band while the modal sits open.
static void refresh_view(void)
{
    int n_slots = 0, n_stations = 0;
    uint64_t occ_e = 0, occ_o = 0;
    ft8_tx_get_tone_occupancy_split(&occ_e, &occ_o, &n_slots, &n_stations);
    if (n_slots > STRIP_SLOTS_MAX) n_slots = STRIP_SLOTS_MAX;
    s_n_slots = n_slots;
    // The mask the automatic verdict/free-list still runs on: our window when
    // knowable, the union when not - unchanged semantics.
    bool our_even = false;
    bool parity_known = ft8_tx_get_parity_lock(&our_even);
    uint64_t occ = parity_known ? (our_even ? occ_e : occ_o) : (occ_e | occ_o);

    int sel_slot     = hz_to_slot(s_sel_hz);
    int partner_hz   = 0;
    int partner_slot = -1;
    if (ft8_qso_get_priority_freq(&partner_hz) && partner_hz > 0)
        partner_slot = hz_to_slot(partner_hz);

    // Free-slot list, in words. Capped: all 52 would neither fit nor help, so
    // show the ones nearest the current pick - those are the ones you'd
    // actually consider moving to.
    char freebuf[256];
    int  fb = 0, n_free = 0;
    freebuf[0] = '\0';

    const int row_h = (STRIP_H - 8) / 2 - 1;
    for (int i = 0; i < n_slots; i++) {
        bool busy_any = ((occ >> i) & 1ULL);
        for (int row = 0; row < 2; row++) {
            lv_obj_t *cell = row ? s_cells_o[i] : s_cells_e[i];
            if (!cell) continue;
            bool busy = ((row ? occ_o : occ_e) >> i) & 1ULL;
            uint32_t col;
            if (i == sel_slot)           col = s_dragging ? COL_DRAG : COL_PICK;
            else if (i == partner_slot && parity_known && ((row == 0) != our_even))
                                         col = COL_PARTNER;   // partner lives in the OTHER window
            else if (n_stations == 0)    col = COL_UNKNOWN;
            else                         col = busy ? COL_BUSY : COL_FREE;
            lv_obj_set_style_bg_color(cell, lv_color_hex(col), 0);
            // The picked column grows to full row height in BOTH rows - the
            // selection is one tone, whichever window it ends up in.
            bool pick = (i == sel_slot);
            lv_obj_set_size(cell, STRIP_CELL_W - 2, pick ? row_h + 3 : row_h);
            lv_obj_set_pos(cell, i * (STRIP_CELL_W + STRIP_CELL_GAP) + 1,
                           (row ? 3 + row_h + 2 : 3) - (pick ? 1 : 0));
            // The picked cells - the white block - are the grabbable handle, and
            // the only part of the strip the pointer reports. Set only on a
            // change: this runs over every cell on every repaint.
            if (pick != lv_obj_has_flag(cell, LV_OBJ_FLAG_CLICKABLE)) {
                if (pick) lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
                else      lv_obj_clear_flag(cell, LV_OBJ_FLAG_CLICKABLE);
            }
        }
        if (!busy_any) n_free++;
    }

    // Pointer above the strip, centred on the picked cell. Goes grey and grows
    // while dragging, so the whole selection reads as "in hand" until release.
    if (s_marker) {
        int cx = sel_slot * (STRIP_CELL_W + STRIP_CELL_GAP) + STRIP_CELL_W / 2;
        int w  = s_dragging ? MARKER_W + 4 : MARKER_W;
        lv_obj_set_size(s_marker, w, MARKER_H);
        lv_obj_set_style_bg_color(s_marker,
            lv_color_hex(s_dragging ? COL_DRAG : COL_PICK), 0);
        lv_obj_set_pos(s_marker, cx - w / 2, 70 - MARKER_H - 2);
    }

    // Second pass for the text list so it's ordered outward from the pick.
    if (n_stations == 0) {
        snprintf(freebuf, sizeof(freebuf),
                 "Nothing decoded yet - occupancy unknown, so every slot shows grey");
    } else {
        // Say WHICH window the picture is for. Occupancy is filtered to our own
        // TX parity whenever that's known (see build_tone_occupancy), so a slot
        // busy only in the other window shows free - true, but worth stating,
        // since the same slot can look different a moment later when a reply
        // fixes our parity (Roy KI0ER asked exactly this, 2026-07-29).
        fb = parity_known
             ? snprintf(freebuf, sizeof(freebuf), "%d of %d free in your %s TX window: ",
                        n_free, n_slots, our_even ? "EVEN" : "ODD")
             : snprintf(freebuf, sizeof(freebuf),
                        "%d of %d free in BOTH windows (your TX window is not fixed yet): ",
                        n_free, n_slots);
        int listed = 0;
        for (int r = 0; r < n_slots && listed < 10; r++) {
            for (int sgn = (r == 0 ? 0 : -1); sgn <= 1 && listed < 10; sgn += 2) {
                int i = sel_slot + (r * sgn);
                if (r == 0) i = sel_slot;
                if (i < 0 || i >= n_slots) continue;
                if ((occ >> i) & 1ULL) continue;
                int used = snprintf(freebuf + fb, sizeof(freebuf) - fb,
                                    "%s%d", listed ? ", " : "", slot_to_hz(i));
                if (used <= 0 || (size_t)(fb + used) >= sizeof(freebuf)) { listed = 10; break; }
                fb += used;
                listed++;
                if (r == 0) break;   // centre slot has no mirror
            }
        }
        if (listed == 0)
            snprintf(freebuf, sizeof(freebuf), "No clear slot anywhere - band is packed");
    }
    if (s_freelist) lv_label_set_text(s_freelist, freebuf);

    bool sel_busy   = (n_stations > 0) && ((occ >> sel_slot) & 1ULL);
    bool sel_busy_e = (n_stations > 0) && ((occ_e >> sel_slot) & 1ULL);
    bool sel_busy_o = (n_stations > 0) && ((occ_o >> sel_slot) & 1ULL);

    if (s_readout_lbl) {
        char rb[24];
        snprintf(rb, sizeof(rb), "%d Hz", s_sel_hz);
        lv_label_set_text(s_readout_lbl, rb);
        // Colour the readout by whether the operator's own choice is clear -
        // the single most useful bit of feedback in this whole modal.
        lv_obj_set_style_border_color(s_readout,
            lv_color_hex(sel_busy ? 0xFF4010 : COL_PICK), 0);
    }

    // Say the verdict in words as well as colour. Colour alone fails exactly
    // the operator who most needs this - outdoors, in sunlight, or colour-blind.
    if (n_stations == 0)
        hint_set("Nothing heard yet - can't tell if this slot is clear", 0xFFA040);
    else if (parity_known) {
        // Our window decides; the other window is stated, not judged.
        if (sel_busy) hint_set(LV_SYMBOL_WARNING " Someone is on this slot in your TX window - pick a green one", 0xFF6020);
        else          hint_set(LV_SYMBOL_OK " Clear in your TX window", 0x40C060);
    } else {
        // No window fixed yet - the whole point of the two rows (Roy KI0ER):
        // say where it is clear, so the operator can choose window AND tone.
        if      (!sel_busy_e && !sel_busy_o) hint_set(LV_SYMBOL_OK " Clear in both windows", 0x40C060);
        else if (!sel_busy_e)                hint_set("Clear in EVEN - busy in ODD", 0x8AB4F8);
        else if (!sel_busy_o)                hint_set("Clear in ODD - busy in EVEN", 0xFFA040);
        else                                 hint_set(LV_SYMBOL_WARNING " Busy in both windows - pick a green slot", 0xFF6020);
    }

    // Put the value ON the confirm button, so committing is an explicit
    // "apply THIS frequency" rather than a generic Apply you have to trust.
    if (s_apply_lbl) {
        char ab[28];
        snprintf(ab, sizeof(ab), "Apply %d Hz", s_sel_hz);
        lv_label_set_text(s_apply_lbl, ab);
    }

    // Say what the checkbox will actually DO, in words, and keep it in step with
    // the tone being edited - "hold" is meaningless without naming the value
    // being held.
    if (s_hold_note) {
        char nb[96];
        if (s_sel_hold)
            snprintf(nb, sizeof(nb), "Every CQ and reply goes out on %d Hz", s_sel_hz);
        else
            snprintf(nb, sizeof(nb), "TX takes any free slot");
        lv_label_set_text(s_hold_note, nb);
    }

    if (s_partner) {
        if (partner_hz > 0) {
            char pb[48];
            snprintf(pb, sizeof(pb), "Partner (purple) is on %d Hz", partner_hz);
            lv_label_set_text(s_partner, pb);
        } else {
            lv_label_set_text(s_partner, "");
        }
    }
}

static void wf_marker(lv_obj_t *m, int hz)
{
    if (!m) return;
    if (hz < FT8_TX_TONE_MIN_HZ) { lv_obj_add_flag(m, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(m, LV_OBJ_FLAG_HIDDEN);
    const int span = FT8_TX_TONE_MAX_HZ - FT8_TX_TONE_MIN_HZ;
    lv_obj_set_x(m, (hz - FT8_TX_TONE_MIN_HZ) * s_wf_w / span);
    lv_obj_set_width(m, ft8_wf_signal_hz() * s_wf_w / span);
}

static void wf_paint(void)
{
    if (!s_wf || !s_wf_px) return;
    const uint32_t seq = ft8_wf_seq();
    int partner = 0;
    if (!ft8_qso_get_priority_freq(&partner)) partner = 0;
    wf_marker(s_wf_mine, s_sel_hz);
    wf_marker(s_wf_partner, partner);
    if (seq == s_wf_drawn) return;
    s_wf_drawn = seq;

    static uint8_t levels[FT8_WF_COLS];
    for (int r = 0; r < FT8_WF_ROWS; r++) {
        uint16_t *line = s_wf_px + (size_t)r * TWF_ROW_PX * s_wf_stride;
        uint8_t flags = 0;
        if (seq <= (uint32_t)r || !ft8_wf_row(seq - 1 - r, &flags, levels)) {
            memset(line, 0, (size_t)s_wf_stride * TWF_ROW_PX * sizeof(uint16_t));
            continue;
        }
        for (int x = 0; x < s_wf_w; x++)
            line[x] = ft8_wf_colour(levels[x * FT8_WF_COLS / s_wf_w]);
        for (int k = 1; k < TWF_ROW_PX; k++)
            memcpy(line + k * s_wf_stride, line, (size_t)s_wf_w * sizeof(uint16_t));
        if (flags & FT8_WF_EDGE)
            for (int x = 0; x < s_wf_w; x++)
                if ((x & 7) < 3) line[x] = lv_color_to_u16(lv_color_hex(0x8890a0));
    }
    lv_obj_invalidate(s_wf);
}

static void wf_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_modal && !lv_obj_has_flag(s_modal, LV_OBJ_FLAG_HIDDEN)) wf_paint();
}

static void set_sel(int hz)
{
    if (hz < FT8_TX_TONE_MIN_HZ) hz = FT8_TX_TONE_MIN_HZ;
    if (hz > FT8_TX_TONE_MAX_HZ) hz = FT8_TX_TONE_MAX_HZ;
    s_sel_hz = hz;
    refresh_view();
    wf_paint();
}

// Map the live touch point to a slot and select it. One handler on the
// container with an x->slot map rather than 52 per-cell handlers, so a drag
// across cell boundaries is continuous rather than a series of separate hits.
static void strip_pick_from_touch(void)
{
    if (!s_strip) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t a;
    lv_obj_get_coords(s_strip, &a);
    int rel  = p.x - a.x1;
    int slot = rel / (STRIP_CELL_W + STRIP_CELL_GAP);
    if (slot < 0) slot = 0;
    if (s_n_slots > 0 && slot >= s_n_slots) slot = s_n_slots - 1;
    // Dragging past either end pins to the edge rather than doing nothing, so a
    // sloppy sweep still lands somewhere sensible.
    set_sel(slot_to_hz(slot));   // refresh_view() sets the clear/busy verdict
}

// Touch down -> pick goes grey and follows the finger; release -> it commits
// back to amber. Nothing is sent to the radio here: Apply is still the commit.
// PRESS_LOST is handled identically to RELEASED so a finger sliding off the
// strip (or an interrupting gesture) can't strand the selection in drag state.
static void strip_touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    switch (code) {
        case LV_EVENT_PRESSED:
            s_dragging = true;
            strip_pick_from_touch();
            break;
        case LV_EVENT_PRESSING:
            if (s_dragging) strip_pick_from_touch();
            break;
        case LV_EVENT_RELEASED:
        case LV_EVENT_PRESS_LOST:
            s_dragging = false;
            refresh_view();   // repaint committed colours (amber, normal marker)
            break;
        default:
            break;
    }
}

static void step_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    set_sel(s_sel_hz + delta);
}

static void find_clear_cb(lv_event_t *e)
{
    (void)e;
    // Scan outward from the current pick, not from the 1500 Hz default -
    // "something clear NEAR HERE" is what you want when you're deliberately
    // working a corner of the passband.
    int hz = ft8_find_clear_tone_hz_near(s_sel_hz);
    bool stuck = (hz == s_sel_hz);
    set_sel(hz);
    // After set_sel, so it isn't overwritten by refresh_view()'s verdict - and
    // only when the scan genuinely had nowhere to go, which is the one case the
    // verdict alone wouldn't explain.
    if (stuck) { hint_set("Nothing clearer nearby - this is the best around here", 0xFFA040); hint_hold(); }
}

/* Repaint from the live occupancy while the panel is open. Cheap: the same
 * work the panel already does on every tap, once a second, and only while it
 * is actually on screen. */
static void tone_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_modal || lv_obj_has_flag(s_modal, LV_OBJ_FLAG_HIDDEN)) return;
    if ((int32_t)(lv_tick_get() - s_hint_hold_until) < 0) return;
    refresh_view();
}

static void hold_cb(lv_event_t *e)
{
    s_sel_hold = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    refresh_view();   // restate the consequence in words
}

static void apply_cb(lv_event_t *e)
{
    (void)e;
    // A running CQ/QSO is moved FIRST, because storing the preference after a
    // refusal would leave the modal half-committed. Nothing running is not a
    // failure - the chip is always on screen, so setting the tone for the NEXT
    // transmission is a perfectly ordinary thing to want.
    //
    // A move landing mid-burst is no longer a refusal either: the engine queues
    // it and applies it the instant the burst ends (Roy KI0ER - a burst covers
    // ~12.6 s of a 15 s slot, so refusing made the operator's choice depend on
    // their timing). Anything still returning false here is a real error.
    if (ft8_qso_get_state() != FT8_QSO_IDLE) {
        char err[64];
        if (!ft8_qso_set_tx_tone_hz(s_sel_hz, err, sizeof(err))) {
            // Stay open - re-opening and re-picking would be worse.
            ESP_LOGW(TAG, "TX tone %d Hz rejected: %s", s_sel_hz, err);
            hint_set(err, 0xFF6020);
            hint_hold();
            return;
        }
    }

    ft8_tx_set_tone_pref_hz(s_sel_hz);
    ft8_tx_set_tone_hold(s_sel_hold);
    ESP_LOGI(TAG, "TX tone applied: %d Hz (hold %s)", s_sel_hz, s_sel_hold ? "ON" : "off");
    if (s_modal) lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

static void cancel_cb(lv_event_t *e)
{
    (void)e;
    if (s_modal) lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *make_btn(lv_obj_t *parent, int w, int h, lv_align_t align,
                          int dx, int dy, uint32_t bg, const char *text,
                          const lv_font_t *font, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, align, dx, dy);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_center(l);
    return b;
}

static void add_axis_label(lv_obj_t *parent, int hz, int strip_w, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    char b[12];
    snprintf(b, sizeof(b), "%d", hz);
    lv_label_set_text(l, b);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    // Position proportionally along the strip, then nudge left by half the
    // label so it reads as centred on its tick rather than starting at it.
    int frac = ((hz - FT8_TX_TONE_MIN_HZ) * strip_w)
               / (FT8_TX_TONE_MAX_HZ - FT8_TX_TONE_MIN_HZ);
    int x = frac - 22;
    if (hz == FT8_TX_TONE_MIN_HZ) x = 0;
    if (hz == FT8_TX_TONE_MAX_HZ) x = strip_w - 48;
    lv_obj_set_pos(l, x, y);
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

    s_panel = lv_obj_create(s_modal);
    lv_obj_set_size(s_panel, 1240, 700);   // strip_w + 2*pad + border
    lv_obj_align(s_panel, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_panel, lv_color_hex(0x1c2128), 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_panel, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_width(s_panel, 2, 0);
    lv_obj_set_style_radius(s_panel, 10, 0);
    lv_obj_set_style_pad_all(s_panel, 24, 0);
    lv_obj_set_style_pad_hor(s_panel, 72, 0);   // room for EVEN/ODD right of the strip
    lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(s_panel);
    lv_label_set_text(title, "TX tone");
    lv_obj_set_style_text_color(title, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_partner = lv_label_create(s_panel);
    lv_label_set_text(s_partner, "");
    lv_obj_set_style_text_color(s_partner, lv_color_hex(COL_PARTNER), 0);
    lv_obj_set_style_text_font(s_partner, &lv_font_montserrat_24, 0);
    lv_obj_align(s_partner, LV_ALIGN_TOP_RIGHT, 0, 14);

    // ---- occupancy strip ----
    const int n_max   = (FT8_TX_TONE_MAX_HZ - FT8_TX_TONE_MIN_HZ) / FT8_TX_TONE_STEP_HZ;
    const int strip_w = n_max * (STRIP_CELL_W + STRIP_CELL_GAP);

    s_strip = lv_obj_create(s_panel);
    lv_obj_set_size(s_strip, strip_w, STRIP_H);
    lv_obj_align(s_strip, LV_ALIGN_TOP_LEFT, 0, 70);
    lv_obj_set_style_bg_color(s_strip, lv_color_hex(0x11141a), 0);
    lv_obj_set_style_border_color(s_strip, lv_color_hex(0x555555), 0);
    lv_obj_set_style_border_width(s_strip, 1, 0);
    lv_obj_set_style_radius(s_strip, 4, 0);
    lv_obj_set_style_pad_all(s_strip, 0, 0);
    lv_obj_clear_flag(s_strip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_strip, LV_OBJ_FLAG_CLICKABLE);
    // PRESSED/PRESSING/RELEASED rather than CLICKED: a plain tap is just a
    // press+release, so this covers tapping AND dragging with one path.
    lv_obj_add_event_cb(s_strip, strip_touch_cb, LV_EVENT_PRESSED,    NULL);
    lv_obj_add_event_cb(s_strip, strip_touch_cb, LV_EVENT_PRESSING,   NULL);
    lv_obj_add_event_cb(s_strip, strip_touch_cb, LV_EVENT_RELEASED,   NULL);
    lv_obj_add_event_cb(s_strip, strip_touch_cb, LV_EVENT_PRESS_LOST, NULL);
    // A track you drag, not a button - same call as the band-plan strip. The
    // marker below carries the report for this control.
    lv_obj_add_flag(s_strip, UI_FLAG_NOT_HOT);

    // Row geometry: two rows inside the same strip, 2 px seam. The x -> slot
    // touch map is unchanged and row-agnostic: tapping EITHER row picks that
    // tone, because the tone is one value - only its window differs.
    const int row_h = (STRIP_H - 8) / 2 - 1;
    for (int i = 0; i < n_max && i < STRIP_SLOTS_MAX; i++) {
        for (int row = 0; row < 2; row++) {
            lv_obj_t *c = lv_obj_create(s_strip);
            lv_obj_set_size(c, STRIP_CELL_W - 2, row_h);
            lv_obj_set_pos(c, i * (STRIP_CELL_W + STRIP_CELL_GAP) + 1,
                           3 + row * (row_h + 2));
            lv_obj_set_style_bg_color(c, lv_color_hex(COL_UNKNOWN), 0);
            lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(c, 0, 0);
            lv_obj_set_style_radius(c, 2, 0);
            lv_obj_set_style_pad_all(c, 0, 0);
            // Cells are decoration: clicks belong to the strip so the x->slot map
            // is the single source of truth for what got tapped. CLICKABLE is
            // therefore off here and refresh_view() turns it on for the PICKED
            // cells only - the white "your tone" block - so that block is what
            // the mouse pointer reports and what you can grab (operator, v1.8.0:
            // report the whole block, not just the mark above it).
            //
            // The drag callbacks are attached now, to every cell, because adding
            // them from refresh_view() would stack a fresh copy on every repaint.
            // They are harmless while CLICKABLE is off, and strip_touch_cb reads
            // the indev point against the STRIP's coords, so a press landing on a
            // cell behaves exactly as one landing on the strip.
            lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_event_cb(c, strip_touch_cb, LV_EVENT_PRESSED,    NULL);
            lv_obj_add_event_cb(c, strip_touch_cb, LV_EVENT_PRESSING,   NULL);
            lv_obj_add_event_cb(c, strip_touch_cb, LV_EVENT_RELEASED,   NULL);
            lv_obj_add_event_cb(c, strip_touch_cb, LV_EVENT_PRESS_LOST, NULL);
            if (row == 0) s_cells_e[i] = c; else s_cells_o[i] = c;
        }
    }

    // EVEN / ODD right of the strip, one per row, so no cell is covered.
    for (int row = 0; row < 2; row++) {
        lv_obj_t *tag = lv_label_create(s_panel);
        lv_obj_set_style_text_font(tag, &lv_font_montserrat_18, 0);
        lv_obj_set_style_text_color(tag, lv_color_hex(row ? 0xFFA040 : 0x8AB4F8), 0);
        lv_label_set_text(tag, row ? "ODD" : "EVEN");
        lv_obj_set_pos(tag, strip_w + 8, 70 + (row ? STRIP_H / 2 + 2 : 4));
    }

    // Selection pointer. Lives on the PANEL (not the strip) so it can sit just
    // above the strip's top edge; refresh_view() moves it.
    s_marker = lv_obj_create(s_panel);
    lv_obj_set_size(s_marker, MARKER_W, MARKER_H);
    lv_obj_set_style_bg_color(s_marker, lv_color_hex(COL_PICK), 0);
    lv_obj_set_style_bg_opa(s_marker, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_marker, 0, 0);
    lv_obj_set_style_radius(s_marker, 2, 0);
    lv_obj_set_style_pad_all(s_marker, 0, 0);
    lv_obj_clear_flag(s_marker, LV_OBJ_FLAG_SCROLLABLE);
    // The marker is the HANDLE: it takes the same drag callbacks as the strip, so
    // grabbing the thing that shows your tone works exactly like pressing the
    // strip does (strip_touch_cb reads the indev point against s_strip's own
    // coords, so it does not care which object received the press).
    //
    // This is also what makes the mouse pointer honest here: the strip itself is
    // UI_FLAG_NOT_HOT, being a track you drag rather than a button, so without a
    // grabbable marker nothing in the strip would report at all (operator asked
    // for "only the YOUR tone slider" to report).
    lv_obj_add_flag(s_marker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_marker, 10);
    lv_obj_add_event_cb(s_marker, strip_touch_cb, LV_EVENT_PRESSED,    NULL);
    lv_obj_add_event_cb(s_marker, strip_touch_cb, LV_EVENT_PRESSING,   NULL);
    lv_obj_add_event_cb(s_marker, strip_touch_cb, LV_EVENT_RELEASED,   NULL);
    lv_obj_add_event_cb(s_marker, strip_touch_cb, LV_EVENT_PRESS_LOST, NULL);

    // ---- waterfall under the strip, same x -> Hz; tap or drag it to pick ----
    s_wf_w = strip_w;
    const uint32_t stride = lv_draw_buf_width_to_stride(strip_w, LV_COLOR_FORMAT_RGB565);
    s_wf_stride = stride / sizeof(uint16_t);
    s_wf_px = heap_caps_aligned_calloc(64, 1, (size_t)stride * TWF_H, MALLOC_CAP_SPIRAM);
    if (s_wf_px) {
        s_wf = lv_canvas_create(s_panel);
        lv_canvas_set_buffer(s_wf, s_wf_px, strip_w, TWF_H, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(s_wf, 0, 130);
        lv_obj_add_flag(s_wf, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_wf, UI_FLAG_NOT_HOT);
        lv_obj_add_event_cb(s_wf, strip_touch_cb, LV_EVENT_PRESSED,    NULL);
        lv_obj_add_event_cb(s_wf, strip_touch_cb, LV_EVENT_PRESSING,   NULL);
        lv_obj_add_event_cb(s_wf, strip_touch_cb, LV_EVENT_RELEASED,   NULL);
        lv_obj_add_event_cb(s_wf, strip_touch_cb, LV_EVENT_PRESS_LOST, NULL);
        for (int i = 0; i < 2; i++) {
            lv_obj_t *m = lv_obj_create(s_wf);
            ft8_wf_style_marker(m, i ? COL_PICK : COL_PARTNER);
            lv_obj_set_height(m, TWF_H);
            if (i) s_wf_mine = m; else s_wf_partner = m;
        }
    }

    add_axis_label(s_panel, 200,  strip_w, 278);
    add_axis_label(s_panel, 1000, strip_w, 278);
    add_axis_label(s_panel, 1500, strip_w, 278);
    add_axis_label(s_panel, 2000, strip_w, 278);
    add_axis_label(s_panel, 2800, strip_w, 278);

    // Cyan MUST be in here. An earlier version listed only green/red/amber and
    // the operator immediately asked whether the cyan bar was their own tone -
    // it's the partner's. An unlabelled colour on a picker is a trap.
    lv_obj_t *legend = lv_label_create(s_panel);
    lv_label_set_text(legend, "white = YOUR tone      purple = partner's tone      "
                              "green = free      red = busy      "
                              "touch and drag to pick");
    lv_obj_set_style_text_color(legend, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(legend, &lv_font_montserrat_20, 0);
    lv_obj_align(legend, LV_ALIGN_TOP_LEFT, 0, 306);

    // ---- nudge / readout row ----
    // Row geometry derives from the strip width so it stays centred if the slot
    // count or cell width ever changes.
    const int row_y     = 340;
    const int nudge_w   = 140;
    const int readout_w = 400;
    const int readout_x = (strip_w - readout_w) / 2;

    // Nudges sit halfway between the readout and the ends of the strip rather
    // than hard against those ends: they belong to the readout they modify, and
    // at arm's length they read as unrelated controls.
    const int nudge_lx = (readout_x - nudge_w) / 2;
    const int nudge_rx = readout_x + readout_w + nudge_lx;
    make_btn(s_panel, nudge_w, 72, LV_ALIGN_TOP_LEFT, nudge_lx, row_y, UI_COLOR_PRIMARY,
             "-50", &lv_font_montserrat_32, step_cb,
             (void *)(intptr_t)(-FT8_TX_TONE_STEP_HZ));
    make_btn(s_panel, nudge_w, 72, LV_ALIGN_TOP_LEFT, nudge_rx, row_y,
             UI_COLOR_PRIMARY, "+50", &lv_font_montserrat_32, step_cb,
             (void *)(intptr_t)FT8_TX_TONE_STEP_HZ);

    // Plain readout, NOT a button: there's nothing to type (see the file
    // header). Its border still carries the busy/clear verdict for the current
    // pick, which is the most useful single signal in here.
    s_readout = lv_obj_create(s_panel);
    lv_obj_set_size(s_readout, readout_w, 72);
    lv_obj_align(s_readout, LV_ALIGN_TOP_LEFT, readout_x, row_y);
    lv_obj_set_style_bg_color(s_readout, lv_color_hex(0x263040), 0);
    lv_obj_set_style_bg_opa(s_readout, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_readout, lv_color_hex(COL_PICK), 0);
    lv_obj_set_style_border_width(s_readout, 2, 0);
    lv_obj_set_style_radius(s_readout, 8, 0);
    lv_obj_set_style_pad_all(s_readout, 0, 0);
    lv_obj_clear_flag(s_readout, LV_OBJ_FLAG_SCROLLABLE);
    s_readout_lbl = lv_label_create(s_readout);
    lv_label_set_text(s_readout_lbl, "-- Hz");
    lv_obj_set_style_text_color(s_readout_lbl, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(s_readout_lbl, &lv_font_montserrat_48, 0);
    lv_obj_center(s_readout_lbl);

    make_btn(s_panel, readout_w, 64, LV_ALIGN_TOP_LEFT, readout_x, 422,
             UI_COLOR_PRIMARY, "Find clear slot", &lv_font_montserrat_28,
             find_clear_cb, NULL);

    // "TX Hold" (WSJT-X's Hold Tx Freq), deliberately placed level with "Find
    // clear slot": they are the two halves of the same question - let the
    // firmware chase a free slot, or stay exactly where I put it. Construction
    // is the textless-checkbox-plus-separate-label pattern the filter modal
    // documents (giving lv_checkbox_set_text() real text makes LVGL render a
    // larger indicator), and the checkbox is positioned before the label is
    // aligned to it.
    {
        static lv_style_t st_ind, st_ind_chk;
        static bool st_inited = false;
        if (!st_inited) {
            lv_style_init(&st_ind);
            lv_style_set_bg_color(&st_ind, lv_color_hex(UI_COLOR_SURFACE_RAISED));
            lv_style_set_border_color(&st_ind, lv_color_hex(UI_COLOR_BORDER));
            lv_style_set_border_width(&st_ind, 2);
            lv_style_set_pad_all(&st_ind, 8);
            lv_style_init(&st_ind_chk);
            lv_style_set_bg_color(&st_ind_chk, lv_color_hex(UI_COLOR_PRIMARY));
            lv_style_set_border_color(&st_ind_chk, lv_color_hex(UI_COLOR_PRIMARY_BORDER));
            st_inited = true;
        }
        s_hold_cb = lv_checkbox_create(s_panel);
        lv_checkbox_set_text(s_hold_cb, "");
        lv_obj_add_style(s_hold_cb, &st_ind, LV_PART_INDICATOR);
        lv_obj_add_style(s_hold_cb, &st_ind_chk, LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_align(s_hold_cb, LV_ALIGN_TOP_LEFT, 0, 430);
        lv_obj_add_event_cb(s_hold_cb, hold_cb, LV_EVENT_VALUE_CHANGED, NULL);

        lv_obj_t *hl = lv_label_create(s_panel);
        lv_label_set_text(hl, "TX Hold");
        lv_obj_set_style_text_color(hl, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_text_font(hl, &lv_font_montserrat_28, 0);
        lv_obj_align_to(hl, s_hold_cb, LV_ALIGN_OUT_RIGHT_MID, 10, 0);

        s_hold_note = lv_label_create(s_panel);
        lv_label_set_text(s_hold_note, "");
        lv_label_set_long_mode(s_hold_note, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(s_hold_note, readout_x - 16);
        lv_obj_set_style_text_color(s_hold_note, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
        lv_obj_set_style_text_font(s_hold_note, &lv_font_montserrat_20, 0);
        lv_obj_align(s_hold_note, LV_ALIGN_TOP_LEFT, 0, 470);
    }

    // ---- free slots, in words ----
    s_freelist = lv_label_create(s_panel);
    lv_label_set_text(s_freelist, "");
    lv_label_set_long_mode(s_freelist, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_freelist, strip_w);
    lv_obj_set_style_text_color(s_freelist, lv_color_hex(UI_COLOR_TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(s_freelist, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_align(s_freelist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_freelist, LV_ALIGN_TOP_LEFT, 0, 516);

    // The verdict sits between Cancel (200 wide) and Apply (320 wide), centred
    // on that gap; the box keeps a two-line message centred on the buttons.
    lv_obj_t *hint_box = lv_obj_create(s_panel);
    lv_obj_remove_style_all(hint_box);
    lv_obj_set_size(hint_box, strip_w - 200 - 320 - 24, 72);
    lv_obj_align(hint_box, LV_ALIGN_BOTTOM_LEFT, 200 + 12, 0);
    lv_obj_remove_flag(hint_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(hint_box, LV_OBJ_FLAG_SCROLLABLE);
    s_hint = lv_label_create(hint_box);
    lv_label_set_text(s_hint, "");
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_hint, LV_PCT(100));
    lv_obj_set_style_text_font(s_hint, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_hint, lv_color_hex(UI_COLOR_TEXT_MUTED), 0);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_hint);

    s_cancel_btn = lv_btn_create(s_panel);
    lv_obj_set_size(s_cancel_btn, 200, 72);
    lv_obj_align(s_cancel_btn, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(s_cancel_btn, lv_color_hex(0x962020), 0);
    lv_obj_set_style_border_color(s_cancel_btn, lv_color_hex(0xc04040), 0);
    lv_obj_set_style_border_width(s_cancel_btn, 2, 0);
    lv_obj_set_style_radius(s_cancel_btn, 8, 0);
    lv_obj_add_event_cb(s_cancel_btn, cancel_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cl = lv_label_create(s_cancel_btn);
    lv_label_set_text(cl, "Cancel");
    lv_obj_set_style_text_color(cl, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_text_font(cl, &lv_font_montserrat_24, 0);
    lv_obj_center(cl);

    // Wider than Cancel: it carries the frequency, so this is the "commit THIS
    // value" button rather than a bare Apply.
    // Green, matching every other commit button in the app (identity/CQ Save,
    // the TX modal's Transmit) - this is the primary action here too.
    s_apply_btn = make_btn(s_panel, 320, 72, LV_ALIGN_BOTTOM_RIGHT, 0, 0,
                           UI_COLOR_SUCCESS, "Apply", &lv_font_montserrat_28,
                           apply_cb, NULL);
    lv_obj_set_style_border_color(s_apply_btn, lv_color_hex(UI_COLOR_SUCCESS_BORDER), 0);
    lv_obj_set_style_border_width(s_apply_btn, 2, 0);
    s_apply_lbl = lv_obj_get_child(s_apply_btn, 0);

    // Snap-on keyboard Enter/Esc is claimed in _show(), not here. Every other
    // modal claims it at build time, but those are all built eagerly at
    // ui_init; this one builds lazily on first open, so claiming here would
    // hand Enter/Esc over at an arbitrary moment (the first time the operator
    // ever taps the chip) and never give it back.

    ESP_LOGI(TAG, "TX tone modal built (%d slots, strip %d px)", n_max, strip_w);
}

void ft8_tone_modal_init(void)
{
    modal_build();
}

void ft8_tone_modal_show(void)
{
    modal_build();
    if (!s_modal) return;

    // Open on the tone actually in use, falling back to the stored preference
    // (which is what the chip shows while nothing is running) - never on a
    // constant, or the picker would appear to forget the operator's last choice.
    int cur = ft8_qso_get_tx_tone_hz();
    if (cur <= 0) cur = ft8_tx_get_tone_hz();
    if (cur <= 0) cur = ft8_tx_get_tone_pref_hz();
    if (cur <= 0) cur = FT8_TX_CQ_DEFAULT_FREQ_HZ;
    s_sel_hz   = cur;
    s_sel_hold = ft8_tx_get_tone_hold();
    if (s_hold_cb) {
        if (s_sel_hold) lv_obj_add_state(s_hold_cb, LV_STATE_CHECKED);
        else            lv_obj_remove_state(s_hold_cb, LV_STATE_CHECKED);
    }

    hint_set("", UI_COLOR_TEXT_MUTED);
    s_hint_hold_until = lv_tick_get();
    refresh_view();
    s_wf_drawn = UINT32_MAX;
    wf_paint();
    if (!s_wf_tick) s_wf_tick = lv_timer_create(wf_tick_cb, TWF_TICK_MS, NULL);
    if (!s_tick) s_tick = lv_timer_create(tone_tick_cb, TONE_TICK_MS, NULL);
    ui_kbd_set_buttons(s_apply_btn, s_cancel_btn);   // see modal_build()
    lv_obj_clear_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_modal);
}
