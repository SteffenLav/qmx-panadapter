// FT8 robot: unattended auto-answer of other stations' CQs. See ft8_robot.h
// for the design rationale. This file is purely the "who do we call" decision;
// the QSO itself runs on the existing ft8_qso state machine.

#include "ft8_robot.h"
#include "ft8_greylist.h"
#include "ft8_hound.h"   // Fox/Hound: a Fox is never a robot target
#include "ft8_directed_cq.h"   // decline a CQ aimed at a group we are not in
#include "ft8_qso.h"
#include "ft8_tx.h"
#include "ft8_status.h"
#include "ft8_test.h"   // ft8_op_mode_slot_ms() - FT8 vs FT4 slot grid
#include "ui/ft8_screen.h"
#include "storage/settings.h"
#include "adif/adif_log.h"
#include "util/maidenhead.h"
#include "cat/cat.h"
#include "ui/ui.h"       // ui_toast - standing auto-answer down must be VISIBLE
#include <stdio.h>
#include <time.h>

#include <string.h>

#include "esp_log.h"

static const char *TAG = "ft8_robot";

// True while the QSO machine is busy with a QSO *we* (the robot) started, so we
// know to clear a sticky pounce TIMEOUT and keep going unattended (a human-
// started QSO that times out is left sticky for the operator to see/clear).
static bool s_robot_qso = false;

// Great-circle distance (km) between two grids. Returns -1 if either is
// unusable, so callers can treat "unknown distance" as lowest priority.
static double grid_distance_km(const char *a, const char *b)
{
    double la1, lo1, la2, lo2;
    if (!maidenhead_to_latlon(a, &la1, &lo1)) return -1.0;
    if (!maidenhead_to_latlon(b, &la2, &lo2)) return -1.0;
    return haversine_km(la1, lo1, la2, lo2);
}

// ---------------------------------------------------------------------------
// Target selection
// ---------------------------------------------------------------------------

// Parity-alternation state for the run-limiter in ft8_robot_tick(). See the
// comment there for why hunting drifts onto one slot window and stays.
#define ROBOT_PARITY_RUN_MAX 3
static int s_last_parity = -1;   // parity of our last pounce (-1 = none yet)
static int s_parity_run  = 0;    // consecutive pounces on that same parity

// Is `text` a general CQ (starts with the "CQ" token)? We only auto-answer
// CQs, never tail-end someone else's exchange.
static bool is_cq(const char *text)
{
    return text[0] == 'C' && text[1] == 'Q' &&
           (text[2] == ' ' || text[2] == '\0');
}

// Higher = preferred. Encodes the operator's ranking choice into a single
// comparable score; SNR is in dB (already small ints), distance in km.
static double rank_score(const ft8_call_t *c, ft8_robot_priority_t pri,
                         const char *my_grid)
{
    switch (pri) {
        case FT8_ROBOT_PRI_WEAKEST:
            return (double)(-c->last_snr_db);
        case FT8_ROBOT_PRI_DISTANT: {
            double d = grid_distance_km(my_grid, c->last_grid);
            return (d < 0) ? -1.0 : d;   // unknown grid -> lowest
        }
        case FT8_ROBOT_PRI_STRONGEST:
        default:
            return (double)c->last_snr_db;
    }
}

bool ft8_robot_occupancy_ready(void)
{
    int slot_s = ft8_op_mode_slot_ms() / 1000;
    if (slot_s <= 0) slot_s = 15;
    int64_t e = ft8_last_rx_utc_for_parity(true);
    int64_t o = ft8_last_rx_utc_for_parity(false);
    if (e <= 0 || o <= 0) return false;          // never heard one of them at all
    // Each window comes round every SECOND slot, so hearing both inside four
    // slot periods is Roy's "wait two full cycles" expressed as a condition
    // rather than a timer - which also covers startup, a decoder backlog, or
    // any other gap, not just a band change.
    int64_t now = (int64_t)time(NULL);
    int64_t max_age = (int64_t)slot_s * 4;

    // ⛔ A window we were TRANSMITTING in is not a window we failed to map.
    //
    // Roy KI0ER, v1.8.7: after a QSO the robot sat out a cycle or two before
    // answering the next CQ - "it waits 30 seconds, by then the POTA CQ station
    // has likely moved on" - while both occupancy strips on his screen were
    // freshly mapped with green slots. His log shows exactly that: every
    // "auto-answer holding: both transmit windows not mapped yet" follows OUR OWN
    // transmission, two of them 30 s apart right after a completed QSO.
    //
    // The cause is that we cannot receive in a window we are transmitting in, so
    // our own TX made that parity look unheard and this gate read it as "the band
    // is not mapped". It is the right test at STARTUP, which is what #142 added
    // it for, and the wrong one after a QSO. The strips he was looking at are
    // built from the same accumulated data and quite correctly still showed it.
    //
    // So a window counts as known if we heard it recently OR we were the one
    // using it recently. Deliberately NOT a blanket relaxation of max_age: a
    // window that is genuinely quiet still holds the robot off, which is the
    // safety property #142 exists for.
    int64_t tx_e = ft8_last_tx_utc_for_parity(true);
    int64_t tx_o = ft8_last_tx_utc_for_parity(false);
    bool e_known = (now - e) <= max_age || (tx_e > 0 && (now - tx_e) <= max_age);
    bool o_known = (now - o) <= max_age || (tx_o > 0 && (now - tx_o) <= max_age);
    return e_known && o_known;
}

void ft8_robot_stand_down(const char *reason)
{
    SETTINGS_ON_HEAP(qs);
    settings_load_all(qs);
    if (!qs->ft8_filters.robot_en) return;        // already off - say nothing

    ft8_filters_t f = qs->ft8_filters;
    f.robot_en = false;
    settings_set_ft8_filters(&f);
    s_robot_qso = false;
    ESP_LOGW(TAG, "auto-answer switched OFF: %s", reason ? reason : "startup");
    if (reason) {
        char b[64];
        snprintf(b, sizeof(b), "Auto-answer off: %s", reason);
        ui_toast(b);
    }
}

void ft8_robot_tick(int64_t slot_sec)
{
    SETTINGS_ON_HEAP(qs);
    settings_load_all(qs);
    const ft8_filters_t *f = &qs->ft8_filters;

    if (!f->robot_en) { s_robot_qso = false; return; }

    // Never transmit into a band we have not listened to yet. Straight after a
    // band change or a startup the occupancy map is empty, so the tone would be
    // chosen from no information at all - and the strip the operator is looking
    // at is blank for the same reason (Roy KI0ER). Throttled log, because this
    // is normal for the first couple of cycles and should not fill the ring.
    if (!ft8_robot_occupancy_ready()) {
        static int64_t last_log;
        int64_t now = (int64_t)time(NULL);
        if (now - last_log >= 15) {
            last_log = now;
            ESP_LOGI(TAG, "auto-answer holding: both transmit windows not mapped yet");
        }
        ft8_status_set("Auto-answer: listening before first call");
        return;
    }

    ft8_qso_state_t st = ft8_qso_get_state();

    // A robot-started pounce that timed out goes sticky TIMEOUT; clear it so we
    // keep going unattended. A human QSO's timeout (s_robot_qso==false) is left
    // for the operator.
    if (st == FT8_QSO_TIMEOUT) {
        if (s_robot_qso) { ft8_qso_abort(); s_robot_qso = false; }
        return;
    }
    // Busy with any QSO (ours or a human's) — don't interfere.
    if (st != FT8_QSO_IDLE) return;

    // Reached IDLE: any prior robot QSO has ended.
    s_robot_qso = false;

    if (!qs->my_callsign[0] || !qs->my_grid[0]) return;  // can't TX without identity

    // Scan the live decode list for CQ callers heard in THIS slot (so the
    // reply parity is the next slot and the data is fresh), apply the filters,
    // and keep the best-ranked survivor.
    ft8_call_t snap[FT8_CALL_TABLE_SIZE];
    int n = 0;
    ft8_screen_get_all(snap, FT8_CALL_TABLE_SIZE, &n);

    // Deliberately let the OTHER slot window have a turn now and then.
    //
    // Every candidate in a single tick necessarily shares one parity (the loop
    // below only accepts stations heard in THIS slot), so the choice is never
    // within a slot - it is across them. And it is biased: an exchange takes a
    // fixed number of slots, so completing a QSO tends to drop us back to idle on
    // the SAME parity every time, and we can sit on one window for a long stretch.
    // Roy KI0ER (2026-08-05) saw exactly that, and pointed out the cost: the
    // occupancy picture for the window we never transmit in is never refreshed,
    // so the automatic tone picker is working from a stale half of the band.
    //
    // After ROBOT_PARITY_RUN_MAX consecutive pounces on one parity, give up ONE
    // slot so the next tick lands on the other one. Bounded on purpose: the run
    // counter resets on the skip, so we can never skip twice running and go deaf.
    const int64_t period_ms = ft8_op_mode_slot_ms();
    int this_parity = (int)((((int64_t)slot_sec * 1000 + period_ms / 2) / period_ms) % 2);
    if (s_parity_run >= ROBOT_PARITY_RUN_MAX && this_parity == s_last_parity) {
        ESP_LOGI(TAG, "yielding this %s slot after %d pounces on it - sampling the other window",
                 this_parity ? "odd" : "even", s_parity_run);
        s_parity_run = 0;
        return;
    }

    const bool hound_on = ft8_hound_enabled(ft8_hound_mode());

    int    best_idx   = -1;
    double best_score = 0;
    for (int i = 0; i < n; i++) {
        if (snap[i].last_utc != slot_sec)        continue;  // not this slot
        if (!is_cq(snap[i].last_text))           continue;  // not a CQ
        if (!snap[i].call[0])                    continue;
        if (strcmp(snap[i].call, qs->my_callsign) == 0) continue;  // our own echo
        if (f->excl_worked_before &&
            adif_log_contains_call_on_band(snap[i].call, cat_get_frequency())) continue;
        // ...and never inside the recently-worked grace window, checkbox or not.
        // The decode list greys a worked station UNCONDITIONALLY, so calling it
        // again is the machine contradicting its own screen - reported twice
        // (BD4AHS 2026-08-06, Gyula HA3HZ 2026-08-28: "his callsign turns gray,
        // he calls again shortly after - as if there was no previous completed
        // QSO"). Beyond the window the checkbox rules exactly as before, so an
        // operator who wants a later re-work still gets one.
        if (ft8_qso_worked_recently(snap[i].call, cat_get_frequency())) continue;
        // Grey-listed after repeated failed pounces - stop re-calling them
        // every time their CQ reappears (gated by the same greylist_en the
        // timeout tracker uses).
        /* A HAND skip is not gated on greylist_en. The operator pressed Skip
         * on this station; re-answering its next CQ because "Allow
         * grey-listing" happens to be off is the complaint, not the fix
         * (Randy N4OPI). ft8_greylist_skip_now() marks these forced. */
        if (ft8_greylist_skipped_by_hand(snap[i].call)) continue;
        if (qs->greylist_en && ft8_greylist_contains(snap[i].call)) continue;
        if (!ft8_filter_match(snap[i].last_text, f)) continue;   // include/exclude terms
        /* A CQ aimed at a group we are demonstrably not in (Randy N4OPI).
         * Off by default; the classifier reports MAYBE whenever it cannot be
         * sure, so this only ever drops a caller a human would also pass over.
         * Logged with the reason - a caller silently missing from the robot's
         * choices is exactly the kind of thing that is undiagnosable later. */
        if (f->robot_skip_directed_cq) {
            char why[96];
            if (ft8_cq_direction(snap[i].last_text, snap[i].call,
                                 qs->my_callsign, qs->my_state, why, sizeof why)
                    == FT8_CQ_NOT_FOR_US) {
                ESP_LOGI(TAG, "passing over %s: %s", snap[i].call, why);
                continue;
            }
        }
        // A Fox belongs to the Hound path, never to the robot. A Fox calls CQ, so
        // it passes every test above - but an ordinary pounce at one cannot
        // complete: it never QSYs onto the Fox's frequency, so our R-report is
        // sent where the Fox is not listening and the contact dies one message
        // short, having transmitted for nothing. ft8_hound_tick() runs first and
        // takes it if automatic mode is on; in guided mode the operator taps it.
        if (hound_on && ft8_hound_looks_like_fox(&snap[i])) continue;

        double score = rank_score(&snap[i], (ft8_robot_priority_t)f->robot_priority, qs->my_grid);
        if (best_idx < 0 || score > best_score) {
            best_idx   = i;
            best_score = score;
        }
    }
    if (best_idx < 0) return;   // nobody eligible this slot

    const ft8_call_t *t = &snap[best_idx];

    // Remember which window this pounce used, for the run-limiter above.
    if (this_parity == s_last_parity) s_parity_run++;
    else { s_last_parity = this_parity; s_parity_run = 1; }

    // Build the opening message through the SAME function the manual
    // decode-list tap uses, rather than a second copy of the decision.
    //
    // ⛔ IT WAS A SECOND COPY, AND THE TWO DISAGREED. This built TX1 with
    // extra=NULL unconditionally - a grid - so "Skip TX1" was honoured on a
    // manual tap and silently ignored by the robot. The comment here even said
    // "exactly like the manual row_activate() path" while doing something else.
    // Routing through ft8_qso_build_manual_reply() makes that true, and brings
    // JS8 with it: JS8 has no locator field in a Directed frame, so its opening
    // message IS the report, and that rule now lives in one place.
    //
    // Safe for this caller by construction: the ladder-advance branch inside
    // that function needs the heard message to be addressed to US, and the scan
    // above admits only is_cq() rows. So it reduces to exactly the Field Day
    // gate plus the report-or-grid choice - and `is_fresh_grid` is always true
    // here, which is why it is not read.
    //
    // Our reply still goes on a clear tone (not the caller's own) with parity
    // derived from their last_utc, and still honours TX hold like every other
    // TX path - all of that is inside ft8_tx_build_request(), unchanged.
    int reply_freq_hz = ft8_tx_pick_tone_hz();
    ft8_tx_request_t req;
    char err[64];
    if (!ft8_qso_build_manual_reply(t, reply_freq_hz, &req, NULL, err, sizeof(err))) {
        ESP_LOGW(TAG, "robot build_request(%s) failed: %s", t->call, err);
        return;
    }
    if (ft8_qso_start(&req, err, sizeof(err))) {
        // Robot-started QSOs abandon a busy target instead of holding for it -
        // the robot picked from a list, so there is nothing to be loyal to.
        ft8_qso_mark_robot_started();
    } else {
        ESP_LOGW(TAG, "robot ft8_qso_start(%s) refused: %s", t->call, err);
        return;
    }
    s_robot_qso = true;
    ESP_LOGI(TAG, "robot answering CQ from %s (pri=%d score=%.0f, %d heard this slot)",
             t->call, f->robot_priority, best_score, n);
    ft8_status_set("Robot: answering %s", t->call);
}
