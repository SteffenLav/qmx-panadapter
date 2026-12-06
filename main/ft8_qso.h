#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "ft8_tx.h"
#include "storage/settings.h"   // ft8_filters_t

// v0.13.0: FT8 QSO state machine — auto search-and-pounce + CQ-run.
//
// Driven from two call sites:
//   ft8_qso_start()       – LVGL task (core 0): arm TX1, enter WAIT_RPT (pounce)
//   ft8_qso_start_cq()    – LVGL task (core 0): arm CQ, enter CQ (run)
//   ft8_qso_advance()     – ft8_decode_task (core 1): after each RX slot, scan
//                           decodes, decide the next message, time out / retry
//   ft8_qso_on_tx_complete() – ft8_task (core 1): right after a burst ends,
//                           re-arm the current outgoing message for the next
//                           matching slot (CQ loop cadence + exchange retries)
//
// Two roles share one machine:
//   POUNCE  (we answered their CQ): TX1 grid → WAIT_RPT → R-rpt → WAIT_RR73 → 73
//   CQ-RUN  (they answered our CQ): CQ → answer → report → WAIT_ROGER → RR73
//
// The "current outgoing message" is re-armed every TX slot until the expected
// reply is heard (progress) or QSO_TIMEOUT_SLOTS consecutive RX slots pass with
// none (timeout). This is what keeps us patiently re-sending instead of going
// silent after one transmission.

typedef enum {
    FT8_QSO_IDLE = 0,
    FT8_QSO_CQ,          // CQ loop: re-arm CQ every TX slot until answered or cancelled
    FT8_QSO_WAIT_RPT,    // POUNCE: TX1 (grid) sent; listening for their signal report
    FT8_QSO_WAIT_ROGER,  // CQ-RUN: our report sent; listening for their R<report>
    FT8_QSO_WAIT_RR73,   // POUNCE: R<report> sent; listening for RR73/73
    FT8_QSO_WAIT_DONE,   // final (73 or RR73) sent; wrapping up
    FT8_QSO_DONE,        // QSO complete  (shown for one slot, then auto-IDLE)
    FT8_QSO_TIMEOUT,     // no response within timeout  (sticky until next start)
} ft8_qso_state_t;

void ft8_qso_init(void);

// Start a continuous CQ loop: arm the CQ request immediately and re-arm it
// after every TX slot. When a station answers, automatically send them a
// signal report and run the exchange to completion. If the worked station
// stops responding the machine returns to calling CQ (it does not give up
// the frequency). Stops only when the operator cancels via ft8_qso_abort().
bool ft8_qso_start_cq(const ft8_tx_request_t *cq_req, char *err, size_t err_len);

// Arm TX1 and enter the QSO machine (pounce — we are answering their CQ).
// tx1_req: the pre-built, pre-encoded TX1 request produced by ft8_tx_build_request().
//   target_call and audio_freq_hz are read from it for the rest of the exchange.
// Returns false + err string if the arm is refused.
bool ft8_qso_start(const ft8_tx_request_t *tx1_req, char *err, size_t err_len);

// Called from the decode task after each successful RX slot.
// slot_sec: UTC second the RX slot started (used to match decoded messages
// to this slot and not stale ones from previous slots).
void ft8_qso_advance(int64_t slot_sec);

/* Second look at a slot whose advance already ran EARLY (ft8_test.c advances
 * the moment a decode addressed to us appears, which used to spend the slot's
 * only look at the band). Call once, after the candidate list is finished,
 * with the complete decode table: it refreshes the pile-up and, if and only
 * if the machine is still calling CQ, re-runs the answer picker so the
 * strongest caller wins rather than the first decoded.
 *
 * It is NOT a second advance - it never steps an exchange. Safe to call from
 * either decode task; it keeps its own once-per-slot guard. */
void ft8_qso_slot_late_look(int64_t slot_sec);

/* Look at a slot again after the WSJT-X piece pass added rows to it (issue
 * #33): the pile-up, the two resume checks (a dropped partner's sign-off or
 * comeback) and, in CQ, the answer scan. Like the late look it never steps an
 * exchange, and it arms a transmission only through the re-call and CQ-answer
 * paths the advance already uses. Call once per slot that gained decodes,
 * from the decode task. */
void ft8_qso_piece_look(int64_t slot_sec);

/* Close a QSO whose final message has finished transmitting, without waiting
 * for the next slot to be decoded.
 *
 * ⛔ WHY THIS EXISTS: ft8_qso_advance() runs once per slot, so a completed
 * exchange used to stay "busy" for a whole extra cycle after our 73 left the
 * air - the operator could not start anyone else in the meantime (Bruce N9JCV,
 * POTA, 2026-10-13). Poll this from an idle context instead.
 *
 * Cheap when there is nothing to do (one lock, one state read). When there IS,
 * it writes the ADIF record synchronously - measured at 31-342 ms - so call it
 * only where that is affordable, never from the LVGL timer or the TX path. */
void ft8_qso_poll_finish(void);


// Called by ft8_task immediately after ft8_tx_run() returns. Re-arms the
// current outgoing message for the next matching slot, so the re-arm happens
// at T+12.7 s (TX end), not at T+19 s (after decode) which would be too late
// for the capture task's slot-boundary check. Drives both the CQ loop cadence
// and the exchange retry cadence.
void ft8_qso_on_tx_complete(void);

// Abort QSO and disarm any pending TX. No-op when IDLE.
void ft8_qso_abort(void);

/* Give up on the station being worked and go back to answering - WITHOUT
 * standing the robot down (Randy N4OPI, 2026-10-21).
 *
 * Two cases he named, and one button covers both: a CQ that was never for us
 * ("CQ DX", "CQ <a state I am not in>"), and a station that keeps calling CQ
 * while we call it, because QRP it cannot hear us. Both waste whole slots.
 *
 * ⛔ IT IS NOT ft8_qso_abort(). Every UI cancel path pairs abort with
 * ft8_robot_stand_down("you cancelled a transmission"), which is right for a
 * cancel - the operator is stopping to do something else - and is exactly why
 * Randy could not skip a caller without leaving Auto-answer mode. This
 * deliberately leaves robot_en alone.
 *
 * ⛔ IT IS NOT ft8_qso_pause_next_tx() either. That skips ONE transmission and
 * keeps the exchange; this ends the exchange and keeps the MODE.
 *
 * Three things have to happen together or the button does nothing useful:
 *   1. the exchange ends and TX is disarmed (ft8_qso_abort's job);
 *   2. the station is grey-listed BY HAND (ft8_greylist_skip_now), or the
 *      robot answers its very next CQ a slot later;
 *   3. the resume record for that call is dropped, or the "resume?" offer
 *      invites the operator straight back into what they just abandoned.
 *
 * On success *skipped (if non-NULL) gets the callsign, for the toast.
 * Returns false + err when there is no exchange to skip - calling CQ with
 * nobody answering yet is not a skippable exchange. */
bool ft8_qso_skip_exchange(char *skipped, size_t skipped_len,
                           char *err, size_t err_len);

/* ---- the sticky timeout expires by itself ---------------------------------
 *
 * FT8_QSO_TIMEOUT is deliberately sticky so an unanswered call is noticed, but
 * sticky is also BLOCKING - the machine is not IDLE, so nothing new starts
 * until it is cleared. Operator, 2026-09-02: "it blocks new processes."
 *
 * ft8_qso_timeout_expire_check() clears it once it is 20 s old and returns
 * whether it did. Safe from any task and idempotent, so it can be called from
 * both the 1 Hz UI timer (which gives it second accuracy) and the decode task's
 * advance() (which covers a browser-only session). Tapping still clears it at
 * once.
 *
 * ft8_qso_timeout_secs_left() is for showing the wait; -1 when not timed out. */
bool ft8_qso_timeout_expire_check(void);
int  ft8_qso_timeout_secs_left(void);

/* A band change ends any QSO in progress AND stands the robot down. Use this
 * from every band-change path - ft8_robot_stand_down() alone leaves a running
 * exchange transmitting on the new band (Randy N4OPI, 2026-08-31). */
void ft8_band_change_stand_down(const char *why);

// Mark the QSO just started as ROBOT-initiated (call right after a successful
// ft8_qso_start from the auto-answer picker). Changes one behaviour: a robot
// pick that turns out to be mid-QSO with somebody else is abandoned so the
// robot can choose another CQ caller, where a human pounce holds and waits -
// a deliberate pounce means the operator wants THAT station (Roy KI0ER).
void ft8_qso_mark_robot_started(void);

// Manually override the next outgoing message during an active exchange.
//   FT8_TX_KIND_REPLY    → re-arm the current message unchanged (re-send)
//   FT8_TX_KIND_ROGER_RPT → force-send RR73 and advance to WAIT_DONE
//   FT8_TX_KIND_73        → force-send 73 and advance to WAIT_DONE
// Only valid during WAIT_RPT / WAIT_ROGER / WAIT_RR73. Returns false + err
// if there is no active exchange or the arm is refused.
bool ft8_qso_override_next(ft8_tx_kind_t kind, char *err, size_t err_len);

// Skip the NEXT transmission - one only - so the operator can hear whether their
// transmit slot is still clear, then carry on with the same message. Unlike
// ft8_qso_abort() this does not break the exchange (Randy N4OPI).
//
// Valid while calling CQ as well as during WAIT_RPT / WAIT_ROGER / WAIT_RR73:
// skipping one CQ call to listen is the manual form of the automatic
// cq_listen_every slot. Returns false + err when nothing is transmitting.
//
// The flag is consumed by rearm_current() and cleared by ft8_qso_abort(), so it
// can never leak into the next contact.
bool ft8_qso_pause_next_tx(char *err, size_t err_len);

// True while a pause is armed and has not yet been spent, i.e. the next
// transmission will be skipped. Goes false the moment it is consumed. The FT8
// screen lights the Pause button from this - without it the button looks
// identical whether it worked or not, which is how it first read as doing
// nothing at all.
bool ft8_qso_pause_pending(void);

ft8_qso_state_t ft8_qso_get_state(void);

// True while the running contact is being worked as a HOUND (Fox/Hound
// DXpedition mode): we called from up-band, we QSY onto the Fox to answer, and
// its RR73 ends the contact with no 73 from us. See ft8_hound.h for the protocol
// and ft8_qso.c's s_hound_active for the four behaviours it changes. The UI uses
// this to say so, since it changes where the operator's signal is going.
bool ft8_qso_is_hound_active(void);

/* Stations the Tab5 will call again BY ITSELF (issue #27, Dan AD8LV): dropped
 * as busy, inside the 5-minute window. Without this nothing on either screen
 * said the radio might key for a station minutes after the last tap. */
typedef struct {
    char call[16];
    int  secs_left;
} ft8_qso_recall_t;
int  ft8_qso_recall_list(ft8_qso_recall_t *out, int max);
/* Forget a pending recall; NULL or "" forgets all. Returns how many. A stop,
 * never interlocked (CLAUDE.md: stops are never refused). */
int  ft8_qso_recall_cancel(const char *call);
void            ft8_qso_get_target(char *buf, size_t len);

/* A finished QSO with no received report is HELD, not logged, until the
 * partner's report arrives or the hold runs out (ft8_rcvd_hold.h).
 * ft8_qso_done_log_held(): the QSO now in DONE went to the hold - say so
 * instead of "complete". ft8_qso_hold_event(): text of the last hold outcome
 * ("logged (report -12)" / "NOT logged"); the return value changes on every
 * new outcome, so a caller shows it on the edge. */
bool            ft8_qso_done_log_held(void);
uint32_t        ft8_qso_hold_event(char *buf, size_t len);

// Which station's rows should be held at the top of the decode list, or "" for
// none. Don WB0LQW: while working someone, "there is no station that I am as
// interested in", and their replies were sorting down-screen where he had to go
// looking for them mid-exchange.
//
// Answers for both routes into a contact: a live engine-driven exchange
// (pounce or an answer to our CQ), and a hand-typed reply where the state machine
// never took over - the latter bounded by the same MANUAL_TARGET_TTL_S the pileup
// exemption uses, so the two cannot disagree about who we are working.
//
// Deliberately empty once a QSO completes: their closing 73 is addressed to us, and
// messages containing our own callsign are already sorted to the top.
void            ft8_qso_get_pinned_call(char *buf, size_t len);

// CQ auto-stop progress: CQ bursts already transmitted in the current CQ
// sequence, or -1 when no CQ run is in progress. The armed/on-air call is
// therefore number (sent+1). The limit itself is the cq_max_calls setting.
int             ft8_qso_get_cq_calls_sent(void);

// True while a QSO exchange (CQ loop or any WAIT_* state) is active - i.e.
// ft8_qso_start()/ft8_tx_arm() of an unrelated message would clobber it.
// *target_buf (if non-NULL) is filled with the call being worked, or empty
// while just calling CQ with no answer yet. Used by the TX confirmation
// modal to refuse a competing Auto Pounce / Transmit tap instead of silently
// overwriting the in-progress exchange.
bool ft8_qso_is_busy(char *target_buf, size_t len);

// The state as a word, for log lines. Never NULL.
const char *ft8_qso_state_name(ft8_qso_state_t st);

/* Is this decoded message addressed to US, while a QSO is running?
 *
 * Exists for ONE caller: the decode loop's early-advance (see ft8_test.c). It
 * is deliberately cheap and deliberately narrow - it answers "would advancing
 * now be worth it", nothing more, and it must not be used to decide anything
 * about the QSO itself. */
bool ft8_qso_msg_is_for_us(const char *text);
// Extra field of the current outgoing message (grid / report / R-report / RR73 / 73).
// Empty string when IDLE or no message is armed.
void            ft8_qso_get_cur_extra(char *buf, size_t len);

// True while a CQ-originated session is active (calling CQ or working the
// station that answered). The decode-list UI uses this to hide other stations'
// CQ rows so replies to us stand out. Always false for pounce sessions.
bool ft8_qso_cq_filter_active(void);

// True when we're mid pounce-exchange and know exactly which audio tone the
// partner's next message will arrive on (their own tone — they reply on the
// same AF the whole exchange, standard FT8 convention). *freq_hz_out is set
// to that tone. This is THEIR tone, never ours: for a pounce we deliberately
// transmit on a clear slot away from them, so the two are different numbers -
// returning ours here was a real bug, see ft8_qso.c. False for CQ-run (the
// caller's tone differs from ours and isn't tracked after the initial answer),
// outside WAIT_RPT/WAIT_ROGER/WAIT_RR73, and when their tone isn't known —
// those callers should fall back to no frequency hint.
// Used by ft8_test.c to decode the message we're actually waiting for FIRST,
// so a busy band can't push our own QSO's reply past the reply-on-immediate-
// slot window (FT8_REPLY_TX_WINDOW_MS).
bool ft8_qso_get_priority_freq(int *freq_hz_out);

// OUR outgoing audio tone (Hz) for the running CQ or exchange; 0 when IDLE.
// Unlike ft8_tx_get_tone_hz() this is valid BETWEEN bursts too (the session's
// tone, not just an armed request's), which is what the FT8 screen's tone chip
// displays. Compare ft8_qso_get_priority_freq() for the partner's tone.
int ft8_qso_get_tx_tone_hz(void);

// Move our outgoing audio tone mid-session (Roy KI0ER: WSJT-X lets you retune
// your own TX and the partner doesn't care, because they track our SLOT, not
// our tone - only audio_freq_hz changes here, parity is preserved). Re-arms the
// current message at the new tone. Clamped to FT8_TX_TONE_MIN/MAX_HZ.
// Fails, with a reason in *err, when a burst is ACTIVE (never mid-burst - the
// change would half-apply) or when nothing is running to move.
bool ft8_qso_set_tx_tone_hz(int hz, char *err, size_t err_len);

// Format a coarse SNR (dB) into an FT8 report token ("-07", "+02"), clamped
// to the standard -24..+15 range. Same convention the QSO machine itself
// uses for cqrun_answer()/skip-TX1 reports.
void ft8_qso_fmt_report(int snr_db, char *out, size_t len);

// Build the correct NEXT manual-Transmit message for a tapped decode-list row,
// derived from what that station last sent us relative to our own call (WSJT-X
// double-click semantics): CQ/not-to-us -> TX1 grid; their grid -> our report;
// their report -> R+our report; their R-report -> RR73; their RR73/73 -> 73.
// The report value is OUR measured SNR of them (heard->last_snr_db), not an
// echo. reply_freq_hz is the audio tone for our TX. *is_fresh_grid (optional)
// is set true only for the TX1-grid case ("this answers a CQ", for logging -
// it is NOT the Auto Pounce gate; both surfaces sequence every kind but 73).
// Returns false + err on identity/encode failure. LVGL thread only.
bool ft8_qso_build_manual_reply(const ft8_call_t *heard, int reply_freq_hz,
                                ft8_tx_request_t *out, bool *is_fresh_grid,
                                char *err, size_t err_len);

// A manually-built closing message (RR73/73 via the TX modal's Transmit, with
// no machine QSO running) was just armed. Seeds the QSO machine's WAIT_DONE
// state so the existing completion path runs once the burst leaves the air:
// ADIF log entry, pileup removal, "QSO complete" status - the same wrap-up an
// auto QSO gets. Without this a fully-manual exchange was never logged, so
// worked-before knew nothing and the partner's trailing 73 re-entered the
// pileup. No-op if a machine QSO is already in progress (its own path logs).
// LVGL thread only.
// `final_extra` is the closing message's third field as the modal armed it -
// "RR73" or "73". It is what gets re-sent if the partner never decodes it, so
// passing the wrong one (or NULL, which means "73") answers them with a
// message that does not mean what ours did. See s_final_sent_kind in ft8_qso.c.
void ft8_qso_notify_manual_final(const char *target_call, const char *final_extra);

/* ---- The contact whose final has gone out but has not been acknowledged ---
 *
 * Don WB0LQW: his RR73 was missed and the controls vanished the instant it was
 * sent, because both surfaces show them only while s_state is one of the WAIT_*
 * values. The machine keeps watching for 300 s (FINAL_RESEND_WINDOW_SEC) and
 * re-sends on its own; these let the operator see that and act inside it.
 *
 * ft8_qso_final_watch() is true while any just-completed contact is still
 * inside its window, and names the most recent one. `resends`/`max` are what
 * the MACHINE has spent of its own budget, for a readout - both may be NULL.
 * Read-only: it never reaps an expired entry, because a display poll must not
 * decide when the watch ends.
 *
 * ft8_qso_final_resend_now() sends that final again because the operator
 * asked. It does not spend the machine's budget - see the comment at the
 * definition.
 *
 * ft8_qso_final_watch_clear() is the operator saying the contact is over:
 * every watch is dropped and the row comes down. Both surfaces call it from
 * their Cancel. */
bool ft8_qso_final_watch(char *call, size_t len, int *resends, int *max);
/* The watched final's third field - "RR73" or "73". "" when nothing is
 * watched. It is what a re-send would actually put on the air, so a button
 * that offers one must label itself from this and not from the kind it
 * assumes. */
void ft8_qso_final_extra(char *buf, size_t len);
bool ft8_qso_final_resend_now(char *err, size_t err_len);
void ft8_qso_final_watch_clear(void);
/* The operator's Cancel: drop every resume record, so neither the re-call
 * ("finished with the other station - calling again") nor the comeback
 * resume can key the radio after a cancel. Call after ft8_qso_abort(). */
void ft8_qso_resume_forget_all(void);

// Note the station the operator is working MANUALLY (called on every manual
// Transmit arm). Keeps the partner out of the pileup capture and lets the
// decode list show the amber "working" highlight during a hand-run exchange.
// Expires after ~5 min of no manual activity; cleared on QSO completion.
void ft8_qso_note_manual_target(const char *target_call);

// The station currently "being worked" for UI highlighting: the machine QSO's
// target when an exchange is active, else a fresh manual target (see above).
// Returns false (empty buf) if neither.
bool ft8_qso_get_working_target(char *buf, size_t len);

// True if a decoded message text passes the operator's include/exclude term
// filters (the same ft8_filters_t used by CQ-run auto-reply). Exposed so the
// robot (ft8_robot.c) applies the exact same matching as the manual paths.
// Note: this covers only the term filters; worked-before / plain-CQ toggles
// are enforced by the caller.
bool ft8_filter_match(const char *text, const ft8_filters_t *f);

// True if this callsign was worked on this band inside the recently-worked
// grace window (30 min, RAM-only, cleared by a reboot). The UNATTENDED pickers
// consult this regardless of the "Never auto-call worked-before" checkbox, because the
// decode list already greys such a station unconditionally and because the
// duplicate guard would refuse to LOG a repeat inside its own window - so
// working one would key the radio through a full exchange and discard it.
// Gyula HA3HZ 2026-08-28, and BD4AHS said the same on 2026-08-06.
bool ft8_qso_worked_recently(const char *call, uint32_t freq_hz);
