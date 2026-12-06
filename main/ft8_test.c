// ft8_test.c - Continuous FT8 slot loop with pooled, time-budgeted decode.
//
// Two tasks + a decode helper cooperate so every 15-second FT8 slot is decoded
// as fast as possible - aiming to finish the decode BEFORE the slot boundary,
// which a PC running WSJT-X never bothers to do (it idles until t=15 s).
//
//   ft8_task (capture + streaming STFT)
//     Owns the slot-boundary loop and TX logic. For each RX slot it claims a
//     free monitor_t from a small PSRAM pool, then captures audio AND builds
//     that monitor's waterfall block-by-block AS the audio arrives (streaming
//     STFT). An FT8 burst is only 12.64 s of a 15 s slot, so by the time the
//     signal ends the waterfall is already fully built - the STFT cost is
//     overlapped with capture instead of paid afterwards. It posts a
//     decode_job_t (the monitor index) and loops back without waiting.
//
//   ft8_decode_task (decode, core 1) + ft8_decode_worker_task (core 0)
//     The decode task pulls a job, runs candidate-search on the pre-built
//     waterfall, then fans the (independent, reentrant) LDPC candidate loop
//     across BOTH P4 cores: it takes the even-indexed candidates itself while
//     the core-0 helper takes the odd ones, joins on a completion semaphore,
//     merges results, records decodes, advances the QSO state machine, and
//     releases the monitor back to the pool.
//
// Pool + decode budget (carried over from v0.15.13's parity-skew fix): capture
// claims a monitor (s_buf_busy) and the decoder releases it, so capture never
// reuses a waterfall the decoder still owns. FT8_DECODE_BUDGET_MS bounds the
// per-worker candidate loop (strongest-first, so only the weakest tail is
// dropped on the busiest slots) - now a safety net rather than the usual path,
// since streaming STFT + dual-core decode keep a slot's work well under 15 s.
//
// TX slots: ft8_task runs ft8_tx_run() instead of capturing; no job is
// queued for that slot (the radio is transmitting, not receiving).
//
// Every other slot is captured - including the parity opposite an armed TX.
// A capture is exactly one slot long (15 s) and ends on the next boundary, so
// the armed burst still fires on time, and capturing the opposite slot is the
// only way to hear the station we're working (they transmit opposite us).

#include "ft8_test.h"
#include "ft8_hop.h"
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "ft8_slot_gate.h"
#include "ft8_subtract.h"
#include "ft8/osd.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"

#include "ft8/message.h"
#include "ft8/decode.h"
#include "ft8/constants.h"
#include "ft8/encode.h"
#include "ft8/js8_text.h"
#include "ft8/js8_reasm.h"
#include "js8_chat.h"
#include "js8_target.h"
#include "js8_alt.h"        /* T132 - the duty-cycled alternate submode */
#include "ft8/js8_message.h"
#include "common/monitor.h"

#include "esp_memory_utils.h"   /* T133 placement dump */
#include "util/mem_where.h"    /* mem_where() - LP SRAM is not L2. T133/T134 */
#include "dsp.h"
#include "wspr_rx.h"         /* wspr_rx_running() - see FT8_ALLOC_MAX_WAIT_TRIES */
#include "audio/audio.h"
#include "dsp/iq_balance.h"
#include "cat/cat.h"
#include "storage/settings.h"
#include "ui/ui_mode.h"
#include "ui/ft8_screen.h"
#include "ft8_pileup.h"
#include "ui/ft8_screen_view.h"
#include "ft8_tx.h"
#include "ft8_qso.h"
#include "ft8_robot.h"
#include "ft8_hound.h"
#include "net/pskreporter.h"
#include "ft8_hash.h"
#include "time_sync.h"
#include "ft8_status.h"
#include "ft8_wsjtx.h"   /* declarations only; see FT8_WSX_PIECES */
#include "ui/ui.h"
/* adif_log_band_for_freq() - the ONE band table, so the JS8 chat store files
 * a conversation under the same band string the log and the spot map use. */
#include "adif/adif_log.h"

static const char *TAG = "ft8_test";

/* Defined further down, beside the slot engine it belongs to; declared here
 * because ft8_op_mode_set() and ft8_op_mode_name() both ask it, and they sit
 * above it. */
static ftx_protocol_t proto_for_mode(void);
/* Defined with the rest of the T132 alternate-sub-mode machinery, further
 * down; declared here because free_capture_pool() sits above it and the two
 * pools have the same lifetime. */
static void free_alt_monitor(void);

#define SR_HZ                 12000
#define SLOT_SAMPLES          180000      // 15 s × 12 kHz - the FT8 slot, and ONLY
                                          // that. Used where FT8's own length is
                                          // meant (the self-test waveform).

/* ⛔ THE BUFFER SIZE IS NOT THE FT8 SLOT. THEY WERE THE SAME CONSTANT UNTIL
 * 2026-10-14 AND IT CORRUPTED THE HEAP.
 *
 * SLOT_SAMPLES was documented as "the FT8 slot; also the scratch-buffer / max
 * size", which held while every protocol was SHORTER than 15 s - FT4's 7.5 s
 * fits inside. JS8 Slow is 30 s. The slot loop handed
 * dsp_ft8_capture_begin() a capacity of period_ms x 12 = 360000 samples for a
 * buffer of 180000 floats, so the decimator wrote 1.44 MB into a 720 KB
 * allocation. ft8_dec then died jumping to address 0 with every register and
 * its whole stack zeroed - the signature of something else's memory being
 * overwritten, not of a fault in the decoder.
 *
 * This is the SECOND defect of the same shape in one change (the first was two
 * nfft-sized arrays on ft8_task's stack, monitor.h). The shape is: a buffer
 * sized from FT8's numbers, then handed another protocol's. So the maximum is
 * now its own constant, derived from the longest slot any protocol can select
 * rather than from whichever happened to be longest when it was written.
 *
 * Cost: 1.44 MB instead of 720 KB of PSRAM for the capture scratch, 720 KB
 * instead of 360 KB for the slot capture. Both PSRAM, which had 26 MB free at
 * boot. */
#define SLOT_SAMPLES_MAX      360000      // 30 s × 12 kHz - JS8 Slow, the longest
                                          // slot any selectable protocol has.
                                          // ⛔ RAISE THIS BEFORE ADDING A LONGER
                                          // ONE; nothing checks it at compile time
                                          // because the slot length is a runtime
                                          // protocol fact.
#define SLOT_TIMEOUT_MS       20000

// Per-protocol slot length. FT8 = 15 s, FT4 = 7.5 s. The slot loop derives the
// active sample count (period_ms × 12 samples/ms) and the UTC boundary grid
// from these at runtime, keyed off the FT8/FT4 sub-mode (ft8_op_mode_get()).
#define FT8_SLOT_MS           15000

// Below this much free internal RAM the per-slot line pays for a
// largest-free-block walk; above it, never. See the comment at the call site -
// that walk runs with interrupts off and is the documented cause of the
// full-screen cyan flash on this panel.
#define FT8_SLOT_LBLK_EMERGENCY_KB  24
#define FT4_SLOT_MS           7500
#define SNTP_WAIT_TIMEOUT_MS  30000
#define CAT_STATUS_UPDATE_MS  5000

// Operating sub-mode (FT8/FT4). Written from the LVGL thread (the preset
// dropdown's FT4 column), read from the ft8_task slot loop. A single-word
// store is atomic on RV32, so volatile is sufficient for this advisory flag -
// no mutex needed. See ft8_op_mode_set/get and the note in ft8_test.h.
static volatile ft8_op_mode_t s_op_mode = FT8_OP_MODE_FT8;
static volatile bool          s_op_mode_loaded = false;   // lazy NVS load, once

/* JS8 free-text reassembly state (J7). Touched ONLY from decode_slot's merge
 * point, which is single-threaded, and read by the status handler - see the
 * note at the merge for why it is not fed from the candidate loop. */
/* PSRAM: 2168 bytes of internal .bss, touched once per slot at the merge
 * and by the status handler. Nothing on a DMA or ISR path, and internal
 * RAM is this board's scarce resource - see the audio.c note. */
static EXT_RAM_BSS_ATTR js8_reasm_t s_js8_reasm;

void ft8_op_mode_set(ft8_op_mode_t m)
{
#if FT4_MODE_DISABLED
    m = FT8_OP_MODE_FT8;   // see FT4_MODE_DISABLED's comment in ft8_test.h
#endif
    /* ⛔ A sub-mode whose protocol this build cannot decode or transmit is
     * refused HERE, at the one door into the slot engine, rather than being
     * allowed in and checked at each use. JS8 is that case today.
     *
     * Refused loudly: a mode that silently behaves as FT8 would look like it
     * works, and the operator would be transmitting FT8 frames while the
     * screen said JS8. */
    if (m == FT8_OP_MODE_JS8 && !ftx_protocol_is_implemented(FTX_PROTOCOL_JS8)) {
        ESP_LOGW(TAG, "JS8 selected but not implemented in this build - staying on %s",
                 ftx_protocol_name(proto_for_mode()));
        return;
    }
    // Changing sub-mode invalidates everything already on screen: the two
    // protocols have different slot lengths, so rows decoded under the old
    // timing describe a band that no longer exists as far as the new engine is
    // concerned - and a stale row is tappable, i.e. a pounce at a station we
    // can no longer hear on this timing. The pileup goes with it for the same
    // reason. Done HERE rather than at the call site so a future way of
    // changing sub-mode can't forget it (apply_freq_preset() in
    // ft8_screen_view.c also clears, which additionally covers a plain band
    // change - the harmless overlap is deliberate).
    // Guarded on an ACTUAL change so re-selecting the current mode, or a
    // no-op coercion under FT4_MODE_DISABLED, doesn't wipe a live list.
    bool changed = (s_op_mode_loaded && s_op_mode != m);
    s_op_mode = m;
    s_op_mode_loaded = true;   // a deliberate set always wins over the lazy load
    settings_set_ft8_op_mode((uint8_t)m);   // sticky across reboot (debounced flush)
    ESP_LOGI(TAG, "operating sub-mode -> %s",
             m == FT8_OP_MODE_FT4 ? "FT4" : m == FT8_OP_MODE_JS8 ? "JS8" : "FT8");
    if (changed) {
        ft8_screen_clear();
        ft8_pileup_clear();
        /* The free-text runs go with them. A run is keyed by audio offset, and
         * an offset means something different under a different sub-mode - so
         * leaving them would show FT4 traffic as a JS8 station still sending,
         * the same class of mistake as leaving the decode list up. */
        js8_reasm_init(&s_js8_reasm);
        ESP_LOGI(TAG, "sub-mode changed - decode list, pileup and JS8 "
                      "free-text runs cleared");
    }
}

ft8_op_mode_t ft8_op_mode_get(void)
{
    // First call after boot: pull the persisted value before anyone (the
    // preset dropdown, the slot loop) reads the flag, so a saved FT4
    // selection survives a reboot without main.c needing to know this
    // module exists.
    if (!s_op_mode_loaded) {
        s_op_mode_loaded = true;
        qmx_settings_t cfg;
        settings_load_all(&cfg);
        /* Three-way now, and an unknown or unimplemented stored value falls
         * back to FT8 rather than to whatever the enum's first member is. A
         * device that stored JS8 before it worked must not come up in it. */
        if (cfg.ft8_op_mode == (uint8_t)FT8_OP_MODE_FT4) {
            s_op_mode = FT8_OP_MODE_FT4;
        } else if (cfg.ft8_op_mode == (uint8_t)FT8_OP_MODE_JS8 &&
                   ftx_protocol_is_implemented(FTX_PROTOCOL_JS8)) {
            s_op_mode = FT8_OP_MODE_JS8;
        } else {
            s_op_mode = FT8_OP_MODE_FT8;
        }
#if FT4_MODE_DISABLED
        // A device that had FT4 selected before this change must not come
        // back up in FT4 - see FT4_MODE_DISABLED's comment in ft8_test.h.
        s_op_mode = FT8_OP_MODE_FT8;
#endif
    }
    return s_op_mode;
}

const char *ft8_op_mode_name(void)
{
    return ftx_protocol_name(proto_for_mode());
}

int ft8_op_mode_slot_ms(void)
{
    /* Asked of the protocol rather than written as a two-way ternary here -
     * see the note at ftx_protocol_slot_ms(). JS8 Normal is 15 s like FT8, and
     * saying so explicitly is what stops the next sub-mode inheriting it. */
    return ftx_protocol_slot_ms(proto_for_mode());
}

// Max FT8 candidates considered per slot (matches the cands[] buffer in
// decode_slot) - also the upper bound on each worker's timing-sample array.
//
// MEASURED 2026-06-27: tried raising this 140 -> 300 because the per-slot
// diagnostic showed cand PINNED at the ceiling every slot (>140 sync
// candidates above FT8_FIND_MIN_SCORE exist on a busy band) with the decode
// budget ~85% idle. A controlled before/after on 20 m showed it was a CLEAN
// NEGATIVE: cand went to 300 (still pinned, so the band makes 300+ sync hits)
// but decodes did NOT rise (mean 12.6 vs 14.8 — within band variance), while
// decode CPU ~doubled (1.6s -> 3.0s). Candidates #141-300 are noise (score-5
// sync false-positives that correctly fail LDPC); the real decodable signals
// already live in the strongest ~140. So 140 is NOT clipping real signals and
// raising it only burns core-1 CPU that then competes with the next slot's
// capture STFT. Yield here is band-limited, not candidate-limited. Kept at 140.
//
// RE-MEASURED 2026-11-21 on the host corpus (22 WAVs, 362 truth messages,
// ft8_osd_proto_harness -DMAXC) WITH the subtract pass and OSD order 0 on:
// 140 -> 285 hits, 200 -> 287, 300 -> 287 plus one decode not in the truth.
// +2 at 200, no false decode, ~14 ms a slot on a host. Still not worth P4
// time; an off-device build with the cycles may set 200 with a -D.
#ifndef FT8_MAX_CANDIDATES
#define FT8_MAX_CANDIDATES    140
#endif

// Minimum Costas sync score for a candidate to be attempted. ft8_lib's demo
// uses 10; we lower it to 5 to attempt weaker candidates, spending the per-slot
// headroom freed by Stages 1+2 on a few more real decodes (most low-score
// candidates fail LDPC harmlessly).
#define FT8_FIND_MIN_SCORE    5

// Reply-on-the-immediate-slot window. A reply is decoded from the slot we hear
// the partner in, but that decode only finishes ~1-2 s into the NEXT (our-TX)
// slot - normally too late to arm in time, so the reply slips a full 15 s cycle.
// While capturing a slot, ft8_task polls for a freshly-armed reply during this
// opening window and, if one lands, aborts the (discardable) RX capture and
// fires the burst on THIS slot. A burst started this late is still inside
// ft8_lib's time-search range (~-1.6..+3.2 s) so the partner still decodes it.
// WSJT-X gets here by decoding in the 2.36 s dead-air gap; this is our equivalent.
//
// 2026-07-22: widened 2500 -> 2800 (Roy KI0ER field report - a hand-tapped
// pounce/Transmit often lands just past 2.5 s and slipped a full 30 s cycle).
// This is the hard ceiling: the decoder's own candidate time search is
// -10..+19 blocks = DT -1.6..+3.0 s (ft8_lib decode.c), and the burst's first
// tone fires ~TX-command latency after this window, so pushing past ~2.8 s
// would start transmitting outside the range the far end can decode - strictly
// worse than waiting for the next slot. Do NOT raise further without moving the
// decoder's +19-block search bound too.
/* ⛔ RETIRED - do not reinstate. 2800 ms was looser than EITHER protocol's
 * room (FT8 has 15000-12640 = 2360 ms, FT4 7500-5040 = 2460 ms), so a reply
 * fired at the window edge overran its own slot. It rarely bit only because
 * decodes usually land about a second in. The window is now derived per
 * protocol by ft8_gate_reply_window_ms() as slot - burst - margin: 2260 ms
 * for FT8, 2360 ms for FT4. Putting 2800 back is a caught mutation. */
/* #define FT8_REPLY_TX_WINDOW_MS 2800  - see ft8_slot_gate.h */

// Hold-for-decode gate (the "everything goes twice" fix). During an active
// QSO, the just-ended RX slot's decode is ALWAYS still running at the next
// boundary (capture deliberately runs TO the boundary; decode then takes
// ~1.5-1.9 s), so the partner's reply is found ~1.7 s AFTER our re-armed
// previous message has already gone on-air - every exchange step used to be
// transmitted twice. Instead of firing the ARMED request at the boundary, the
// slot loop now waits (mid-capture, via the FT8_REPLY_TX_WINDOW_MS machinery
// above) until ft8_qso_advance() has processed that decode and replaced the
// armed content with the fresh message, then fires it in THIS slot - a burst
// started ~2 s late is well inside every decoder's time-search range (see the
// reply-window comment above; validated on-air at +1032 ms). If the decode
// somehow hasn't landed by this deadline, fire whatever is armed - worst case
// is exactly the old resend behaviour, never a skipped slot. Must be < the
// FT8_REPLY_TX_WINDOW_MS poll cutoff or a late decode ends in NO TX at all.
/* #define FT8_TX_HOLD_DEADLINE_MS 2300  - now ft8_gate_hold_deadline_ms() */

// Early-decode (the "reply at dt~=0" path, WSJT-X-style). All the hold/reply
// machinery above ships the fresh reply ~1-2 s late for one reason: the
// partner's decode doesn't even START until the 15 s boundary (capture runs to
// the boundary, decode is then ~1.5-1.9 s). But the FT8 signal itself ends at
// ~12.64 s - the last 2.36 s of every slot is dead air. So mid-QSO, where the
// ONE station whose timing matters is our partner (who is dt~=0 and therefore
// fully inside that 12.64 s), we cut the capture a hair past the signal and
// queue the decode ~2 s early. The decode then finishes BEFORE the next
// boundary, ft8_qso_advance() arms the fresh reply in time, and the normal
// boundary TX path fires it at dt~=0 - no doubles, no cycle lost, and a low dt
// for every receiving station. If a busy-band decode still overruns the
// boundary the hold/reply machinery above catches it exactly as before (small
// positive dt, never a skipped slot). BOTH PROTOCOLS since the guard below was
// derived rather than tabulated - it was FT8-only, for no reason beyond the
// mode the original report came from. The cut lands one RX-latency guard past
// the signal end: 13.2 s of a 15 s FT8 slot, 5.6 s of a 7.5 s FT4 slot.
/* ⭐ DERIVED, NOT TABULATED - and that is what gave FT4 the same treatment.
 *
 * The old figure was FT8_DECODE_RESERVE_MS = 1800, cutting at 15000-1800 =
 * 13200 ms. Note what 13200 actually is: 12640 ms of burst plus 560 ms. The
 * "reserve" was never a free parameter - it was the signal end plus an RX
 * latency guard, written down from the FT8 end of the arithmetic and therefore
 * unusable for any other slot length. Expressed the other way round it applies
 * to both protocols unchanged:
 *
 *     cut = ft8_gate_burst_ms(is_ft4) + FT8_RX_LATENCY_GUARD_MS
 *     FT8: 12640 + 560 = 13200   <- bit-identical to the old constant
 *     FT4:  5040 + 560 =  5600
 *
 * The guard is a WALL-CLOCK quantity - our own audio-path latency plus however
 * late the other station is - so it does not scale with the slot. 560 ms in
 * both. */
#define FT8_RX_LATENCY_GUARD_MS 560

/* ---- WSJT-X piece pass (Tab5) --------------------------------------------
 *
 * After the base (ft8_lib) decode has been handed to the QSO logic AND the
 * hold-for-decode gate has opened, run WS 3.2.1's per-candidate demodulator
 * (ft8b: 5 metric passes, BP) on the strongest candidates ft8_lib FAILED.
 *
 * Measured 2026-11-21 (memory project_wsjtx_port_tab5_budget):
 *   host, 307 real slots, jt9 as referee: K20 = +10.4 % unique decodes.
 *   bench1 P4, core 1 otherwise idle: setup 470 ms + K20 ~2.1 s = ~2.6 s.
 *   base decode ends p50 -75 ms vs the boundary, so a piece decode lands
 *   ~+2.5 s - past the 1960 ms hold deadline in 99.9 % of slots. The operator
 *   accepted that (2026-11-21): piece decodes are SHOWN and SPOTTED late and
 *   answered a cycle later; they never advance the QSO and never arm TX.
 *
 * ⛔ It must run AFTER s_decode_jobs_done++ - inside decode_slot it would
 * hold every reply for the 2.6 s the pass costs.
 *
 * Off in a host build that runs the full port instead
 * (FT8_DECODER_WSJTX). */
#ifndef FT8_WSX_PIECES
#if defined(ESP_PLATFORM) && !defined(FT8_DECODER_WSJTX)
#define FT8_WSX_PIECES 1
#else
#define FT8_WSX_PIECES 0
#endif
#endif
#define FT8_WSX_PIECE_K          60     /* ft8_lib failures tried, strongest first. K20 -> K40 (BP): +491 -> +597 jt9-confirmed on 456 on-air slots. With OSD-0 depth 1 and the packed OSD, under the 6 s budget: K40 +848, K60 +919, K80 +922 (budget-bound). */
#define FT8_WSX_PIECE_BUDGET_MS  6000   /* wall-clock cap for one slot's pass */
#define FT8_WSX_PIECE_DT_SHIFT   0.67f  /* ft8_lib time - this = the DT ft8b is given. NOT 0.57: that was the mean over candidates that DECODED, i.e. those already inside ft8b's +-50 ms search. The failures sat +50..+150 ms late (p10..p90). K60 OSD-0 d1, 6 s budget, jt9 referee: 0.57 -> 0.67 = +919 -> +1294 (457 on-air slots), +273 -> +394 (130 busy), +715 -> +1043 (307-slot corpus of another day); 0.65..0.69 flat. Mechanism not established. */

// Monitor pool depth. Capture claims a free monitor each slot (holding it for
// the whole 15 s while it streams the STFT in) and the decoder releases it when
// done. At most TWO are ever in use - one capturing, one decoding - and decode
// now finishes in ~2 s (dual-core), long before the next capture needs a third,
// so 2 is sufficient. Each monitor's waterfall is ~166 KB (PSRAM), but its
// window+last_frame (~15 KB each) fall under the 16 KB spill threshold and land
// in INTERNAL RAM, so keeping the count minimal matters: 3 monitors left only
// ~9 KB internal free; 2 restores comfortable headroom.
#define FT8_NUM_BUFFERS       2
/* T132's alternate sub-mode pool - ONE monitor, and the reasoning for that is
 * at s_alt_pool. Up here only because DECODE_QUEUE_DEPTH below needs it. */
/* An #ifndef for the same reason as JS8_ALT_DUTY_EVERY: a build with RAM to
 * spare sets it to 3 and gets one monitor per OTHER sub-mode, so every JS8
 * speed that fits the primary slot is decoded (see alt_wanted()). At 1 the
 * single monitor follows the operator's choice, exactly as before. */
#ifndef FT8_NUM_ALT_BUFFERS
#define FT8_NUM_ALT_BUFFERS   1
#endif
/* ⛔ THE PRIMARY POOL PLUS THE ALTERNATE ONE. It was FT8_NUM_BUFFERS, with
 * the comment at the full-queue branch saying "shouldn't happen (queue depth
 * == pool size)" - which stopped being true when T132 added a second pool
 * that posts its own job from the same slot. One short and a busy slot drops
 * the alternate window, which is only a missed decode, but the invariant the
 * comment relies on is cheaper to keep than to re-reason about. */
#define DECODE_QUEUE_DEPTH    (FT8_NUM_BUFFERS + FT8_NUM_ALT_BUFFERS)

// Stuck-pipeline watchdog: consecutive idle-RX slots with candidates-but-zero-
// decodes before a soft audio+IQ reset. A genuinely wedged pipeline stays
// wedged forever, so a long dwell costs nothing to wait out; a merely quiet band
// recovers within a slot or two. Was 2 slots (far too twitchy - fired on any
// brief lull, and its reset empties the decode list + reconverges IQ, which
// glitched the display and disrupted in-progress QSOs).
//
// Expressed as WALL-CLOCK time, not a fixed slot count, so it dwells the same
// ~600 s (10 min) in both FT8 (15 s slots -> 40 slots) and FT4 (7.5 s slots -> 80 slots).
// A fixed 8-slot count fired after only ~60 s in FT4 - and since FT4 is far less
// populated than FT8, a blank decode list is routine there, so a spurious reset
// on a merely quiet band is too common. Extended to 10 min to almost never fire
// on normal band conditions. The effective per-mode threshold is FT8_STUCK_RESET_MS / slot_ms.
#define FT8_STUCK_RESET_MS 600000

/* ⛔ A TAB5 TOAST IS INVISIBLE FROM ANOTHER ROOM (Randy N4OPI, 2026-10-27:
 * the no-decodes warning showed on the glass and never in the browser).
 * The toast below also lands here, and /api/status hands it to the page,
 * so the two surfaces say the same thing. Cleared on the next decode by
 * the same branch that clears s_stuck_told. */
static char s_stuck_note[256];   /* same text as the stuck toast - widened with it */


// Wall-clock budget for one slot's decode (monitor_process + candidate loop,
// measured from the top of decode_slot). Candidates are processed strongest
// first, so hitting the budget drops only the weakest tail on the busiest
// slots. Must stay safely below the 15 s slot so the decoder can never fall
// behind indefinitely; ~11 s leaves ~4 s/slot of headroom to catch up.
#define FT8_DECODE_BUDGET_MS  11000

// Max LDPC/belief-propagation iterations per candidate, FT8 only. Lowered
// 60 -> 30 (v0.15.13), then 30 -> 15 (2026-06-29): bp_decode() only exits
// early on success (errors==0) or the degenerate all-zero case - a failing
// candidate (the majority on a busy band; cand=140 routinely hits
// FT8_MAX_CANDIDATES) always burns the FULL iteration count. On a
// continuing QSO this dec_ms tail eats into the ~15 s slot deadline for our
// own next reply (capture alone already runs ~15.1 s to the UTC boundary,
// leaving ~0 margin before dec_ms even starts) - every reply in a real QSO
// needed a resend because decode of the partner's message kept finishing
// after our next TX had already fired with stale content. Halving again
// trades a bit more weak-signal sensitivity for closing that gap.
//
// 2026-06-30: this constant was being applied to FT4 too (decode_slot()
// doesn't distinguish protocol) and it badly hurt FT4 decode - confirmed by
// field report immediately after release. FT4's slot is half FT8's (7.5 s
// vs 15 s) so the resend-timing pressure that motivated the FT8 cut doesn't
// even apply the same way, and FT4's LDPC code (different parity matrix)
// apparently needs more headroom to converge than FT8's. Split into a
// separate FT4 constant restored to the pre-cut value; decode_candidate_range()
// picks the right one off s_pool_proto at decode time.
// 2026-07-19 (#51): raised 15 -> 30. The 30->15 cut above was ONLY to shrink
// dec_ms so a QSO reply decoded before our next TX fired — a problem since made
// obsolete by the hold-for-decode TX gate (a4d8564), which holds the reply until
// the decode lands regardless of dec_ms. Meanwhile the decode budget runs ~85%
// idle (dec_ms ~1.8 s of an 11 s budget, dual-core split), so 15 iters was
// leaving weak-signal decodes on the table for no remaining benefit. bp_decode()
// only exits early on success, so marginal candidates that need 15-30 iterations
// to converge were being abandoned at 15. Yield-motivated; measure decodes/slot.
#define FT8_LDPC_MAX_ITERS    30
#define FT4_LDPC_MAX_ITERS    30

/* Subtract-and-repeat: total decode passes over one slot. 1 = off, and OFF IS
 * THE DEVICE DEFAULT - everything below compiles out at 1, so the Tab5 binary
 * is unchanged until somebody measures the cost on a P4.
 *
 * Worth, measured on the 22 ground-truth reference WAVs
 * (test/ft8_subtract_bench.c, 2026-11-20):
 *     1 pass   264 unique, 260 of 362 truth,  404 ms
 *     2 passes 285 unique, 280 of 362      , 1994 ms   = +21, +8.0 %
 *     3 passes 285 unique, 280 of 362      , 2413 ms   (nothing more)
 * About 90 ms a slot on a PC against FT8_DECODE_BUDGET_MS of 11000. The P4's
 * own decode is ~50x slower than that host, so the second pass there would be
 * seconds, not milliseconds - which is why this is not simply turned on.
 *
 * The sweep that led here also closed three doors: FT8_MAX_CANDIDATES,
 * FT8_FIND_MIN_SCORE and FT8_LDPC_MAX_ITERS are all NON-binding (140 -> 600
 * candidates moves the count not at all), so what we miss is underneath
 * stronger signals, not past a threshold. */
#ifndef FT8_SUBTRACT_PASSES
#define FT8_SUBTRACT_PASSES 1
#endif

#define EPOCH_SANE_MIN        1700000000  // 2023-11-14 - SNTP not synced if below this

// ---------------------------------------------------------------------------
// Decode queue + capture buffer pool
// ---------------------------------------------------------------------------

typedef struct {
    int      mon_idx;   // monitor pool slot to decode and release; -1 = termination sentinel
    /* ⛔ WHICH POOL mon_idx INDEXES. 0 = s_mon_pool (the primary capture),
     * 1 = s_alt_pool (T132's duty-cycled alternate sub-mode). The decode task
     * uses it to pick the monitor AND to clear the right busy flag; getting
     * that wrong leaks a monitor out of one pool and frees a live one in the
     * other. Zero is the primary, so the termination sentinel (mon_idx < 0,
     * tested before anything else) is unaffected. */
    uint8_t  pool;
    uint8_t  expect_mon;    // ftx_protocol_t the monitor was built for
    uint8_t  expect_mode;   // the OPERATING protocol when this was queued
    /* Alternate jobs only: the windows inside s_alt_audio to feed the alt
     * monitor, in samples, from js8_alt_slots_in_primary(). The STFT runs on
     * the DECODE task for these - see the note at s_alt_audio. */
    int      alt_n;
    int      alt_offs[JS8_ALT_MAX_WINDOWS];
    int64_t  slot_sec;  // UTC slot start
    int      slot_idx;
    int      cap_ms;    // capture wall-clock duration (incl. streaming STFT), for log
    int      stft_ms;   // STFT compute time, overlapped with capture (should be small)
    int      start_off_ms; // wall-clock at capture start minus the UTC slot
                           // boundary; should stay ~0, drift = the bug
    int      arm_backlog;  // diag: audio-ring backlog (pairs) discarded at arm;
                           // should stay small/flat — growth was the cliff bug
    int      drop_delta;   // diag: ring-full sample drops during this slot
} decode_job_t;

static QueueHandle_t  s_decode_queue = NULL;
static volatile bool  s_ft8_running  = false;
// Hold-for-decode gate bookkeeping (see FT8_TX_HOLD_DEADLINE_MS). queued is
// bumped by the capture task when it posts a decode_job_t; done is bumped by
// the decode task after decode_slot() (and therefore ft8_qso_advance() + the
// fresh re-arm inside it) has fully returned. queued != done means a decode
// whose result could supersede the ARMED request is still in flight. One
// writer each, single-word RV32 stores - volatile is sufficient.
static volatile uint32_t s_decode_jobs_queued = 0;
static volatile uint32_t s_decode_jobs_done   = 0;

/* ⭐ THE "RX: n decoded" LINE AND THE PIECE PASS (2026-11-22, operator on
 * the glass: "A LOT of stations decoded and streaming into the Tab5 screen -
 * but the text line in the pane is not following along").
 *
 * It is not an overrun and it is not a refresh problem. The line is written
 * ONCE per slot, at the end of decode_slot(), and wsx_piece_pass() runs AFTER
 * decode_slot() has returned - it must, so the TX hold never waits for it.
 * Every piece decode therefore arrives after the number was latched. The pane
 * already refreshes (the pass calls ft8_screen_view_request_refresh()), which
 * is exactly why the rows appear while the count does not move.
 *
 * MEASURED on bench1 over 4087 on-air slots: the pass adds 1.68 decodes a
 * slot, +12.5 %. So the glass was under-reporting by that much, every slot.
 *
 * Both of these are touched only by the decode task - decode_slot() and
 * wsx_piece_pass() run in the same loop of it - so no lock is needed. */
static int  s_rx_line_n = 0;           /* the count the line last showed */

/* ⭐ HAS ANY CYCLE DECODED YET?
 *
 * The one thing the capture task needs to know before it writes
 * "RX: capturing...": that message is shown only until the first cycle has
 * produced a count, because after that the count is the better text and the
 * two writers were racing for the same slot - see the comment at that write,
 * and 3f303fdd for the measurement.
 *
 * This briefly carried the last four cycles' counts as well, for a second
 * pane line ("last 2: 24  19", 6c27b9e0). The operator removed that line the
 * same day - "it does not add more information i think" - once the race was
 * fixed and the first line stopped losing its number. The history existed to
 * survive a fault that no longer happens; only this flag is still earned.
 *
 * Written by the decode task, read by the capture task, no lock: one
 * single-word RV32 store that only ever goes 0 -> 1. */
static volatile int s_cyc_valid = 0;

static char s_rx_line[48] = { 0 };     /* byte-for-byte what we wrote */
// True for the whole lifetime of one ft8_task (capture) instance. A fast
// Panadapter<->FT8 toggle could otherwise spawn a SECOND ft8_task before the
// first finished tearing down; the two clobber the shared s_decode_queue and
// one decode task ends up calling xQueueReceive(NULL) -> assert/reboot.
/* Up to ~15 s: wspr_rx frees on its next loop pass, measured at ~2.6 s, and a
 * WSPR cycle is 120 s so a pathological case wants room. */
#define FT8_ALLOC_TRIES    16
#define FT8_ALLOC_WAIT_MS 1000
/* ⛔ SWEPT FROM THE OTHER SIDE OF THE SAME BUG. wspr_rx.c's identical loop gave
 * up 1868 ms before THIS task released the memory it was waiting for (John
 * W5JSS, 2026-10-18 - the capture is quoted at WSPR_ALLOC_MAX_WAIT_TRIES). The
 * counting mistake is the same here and the direction is just reversed: 16
 * seconds is a guess at how long wspr_rx takes to let go, and wspr_rx_running()
 * is the fact. A second spent waiting for a receiver that is demonstrably still
 * up does not spend the budget; it spends this ceiling.
 *
 * Not measured against a real FT8-starved-by-WSPR case - unlike the WSPR side,
 * no log has shown this one firing. It is the sibling, fixed because it is the
 * same defect, not because it has bitten anyone yet. */
#define FT8_ALLOC_MAX_WAIT_TRIES 45   /* hard ceiling, held or not */

static volatile bool  s_ft8_task_alive = false;

// Timing error from the last decoded slot: positive = system clock is fast.
// Written by ft8_decode_task; read by the LVGL UI (ft8_time_modal).
// volatile int is sufficient — single writer, single reader, display hint only.
static volatile int      s_last_timing_ms    = 0;   // RAW measured offset (noisy on low-decode slots)
static volatile bool     s_last_timing_valid = false;
// The REAL correction actually pushed to the UTC clock this slot (0 = none:
// skipped because <MIN_SAMPLES decodes or <MIN_MS, or clamped to 0). This -
// not the raw measurement above - is what the time modal shows as the "nudge",
// so a +/-2 s single-station raw reading never looks like a 2 s clock jump.
static volatile int      s_last_applied_ms   = 0;
// How many DISTINCT STATIONS contributed timing samples to s_last_timing_ms.
// 1 means the consensus is one station's own offset, so "dt - consensus" is
// identically zero for that station and carries no information - the DT column
// must say so rather than print a confident +0.0 (Randy N4OPI, 2026-10-08).
static volatile int      s_last_timing_stations = 0;
// Bumped every time s_last_timing_ms is updated from a genuine decode, so
// the UI can detect "a new sync just happened" even though it polls at 1 Hz
// while decodes land roughly every 15 s.
static volatile uint32_t s_timing_seq        = 0;

bool ft8_get_last_timing_ms(int *out_ms)
{
    if (!s_last_timing_valid) return false;
    *out_ms = s_last_timing_ms;
    return true;
}

// The real per-slot correction actually applied to the clock (see s_last_applied_ms).
bool ft8_get_last_applied_ms(int *out_ms)
{
    if (!s_last_timing_valid) return false;
    if (out_ms) *out_ms = s_last_applied_ms;
    return true;
}

uint32_t ft8_get_timing_seq(void)
{
    return s_timing_seq;
}

int ft8_get_last_timing_stations(void)
{
    return s_last_timing_valid ? s_last_timing_stations : 0;
}

// Monitor pool. Allocated + monitor_init'd in ft8_task. A monitor is owned by
// capture from the moment it's claimed (s_buf_busy[i]=true) - capture streams
// the STFT into its waterfall over the whole slot - until the decoder releases
// it (=false) after fully consuming it. Capture is the only allocator and the
// decoder is the only releaser, so a plain volatile flag array is race-free
// without a mutex.
static monitor_t    *s_mon_pool[FT8_NUM_BUFFERS];
static volatile bool s_buf_busy[FT8_NUM_BUFFERS];
/* Set when a sub-mode rebuild is waiting for the decode queue to drain. While
 * it is set the slot loop claims NO new monitor, so the in-flight decodes
 * finish and nothing replaces them - see reinit_pool_if_mode_changed(). */
static volatile bool s_pool_quiesce;
// Protocol the pool is currently built for. The monitor's waterfall/block sizes
// are protocol-specific (FT8: 1920-sample blocks, 93/slot; FT4: 576, 156/slot),
// so switching FT8<->FT4 rebuilds the pool. -1 = not yet built.
static int           s_pool_proto = -1;   // ftx_protocol_t, or -1

/* ---- T132: the ALTERNATE sub-mode pool ---------------------------------
 *
 * A second, independent monitor for ONE other JS8 sub-mode, decoded out of
 * the audio the primary slot already captured. See js8_alt.h for why this is
 * a duty cycle and not simply "decode all four".
 *
 * ⛔ ONE MONITOR, NOT FT8_NUM_BUFFERS. The primary pool has two so a busy
 * decoder never costs a capture; an alternate job is optional by
 * construction, so when the one monitor is still in flight the right answer
 * is to SKIP this visit and log it, not to spend another waterfall of PSRAM
 * on a feature that runs one slot in five.
 *
 * ⛔ IT SHARES NOTHING WITH THE PRIMARY POOL. nfft is block_size * freq_osr
 * and block_size is the SYMBOL PERIOD in samples, so a Fast monitor's FFT is
 * a different size from a Normal one - the shared kiss-FFT config and the
 * shared STFT scratch (s_shared_fft_work, s_shared_stft_time/freq) are sized
 * for the primary and CANNOT be lent to it. build_alt_monitor() therefore
 * keeps monitor_init()'s own private buffers and only relocates them to
 * PSRAM. That independence is also what makes it safe for the DECODE task to
 * run monitor_process() on this monitor while the capture task runs it on a
 * primary one: the "capture-task-only, strictly sequential" rule at
 * s_shared_fft_work is a rule about the SHARED scratch, and this monitor
 * touches none of it. */
static monitor_t    *s_alt_pool[FT8_NUM_ALT_BUFFERS];
static volatile bool s_alt_busy[FT8_NUM_ALT_BUFFERS];
/* ⛔ -1 EXPLICITLY. A static array is zero-filled and 0 is a real protocol,
 * so without this the first reinit saw "a monitor for protocol 0" that never
 * existed and logged a teardown at boot. */
static int           s_alt_proto[FT8_NUM_ALT_BUFFERS] = { [0 ... FT8_NUM_ALT_BUFFERS - 1] = -1 };
/* The primary slot's audio, copied for the alternate decode.
 *
 * ⛔ A COPY, AND THE STFT RUNS ON THE DECODE TASK. The obvious shape is to
 * monitor_process() the alternate straight out of s_cap_scratch on the
 * capture task, right after the primary's block loop. It is wrong for a
 * timing reason, not a correctness one: the primary capture runs to the UTC
 * boundary, so work added after it lands in the NEXT slot. A Fast window's
 * STFT is 10/15 of Normal's measured 1872 ms, about 1.25 s, and the slot loop
 * re-anchors with `ms_to_boundary = period_ms - start_off_ms` - so one slot in
 * five would capture 13.75 s instead of 15 and lose the last ~8 symbols of
 * every signal in it. It would also poison the `woke` instrument, which
 * exists to catch exactly "the previous slot's work overrunning".
 *
 * So the capture task does a memcpy (~720 KB of PSRAM, a few ms) and the
 * decode task does the STFT. The copy is the WHOLE primary slot, not just the
 * window: the offsets js8_alt_slots_in_primary() returns are then usable
 * unchanged, which removes a class of off-by-one that produces silence rather
 * than an error. */
/* ONE COPY PER MONITOR. With more than one alternate, a shared copy would be
 * overwritten by the next slot while a slower monitor still reads it; each
 * busy flag guards exactly its own copy. */
static float        *s_alt_audio[FT8_NUM_ALT_BUFFERS];
static int           s_alt_audio_samples[FT8_NUM_ALT_BUFFERS];   /* capacity */

#if FT8_SUBTRACT_PASSES > 1
/* ---- the subtract pass's own three buffers -----------------------------
 *
 * ⛔ A PRIVATE MONITOR, BUILT LIKE THE ALTERNATE AND FOR THE SAME REASON.
 * monitor_process() on a POOL monitor is capture-task-only and strictly
 * sequential, because every one of them borrows s_shared_fft_work and the
 * s_shared_stft_* pair (see the note at those). The second pass re-runs the
 * STFT on the DECODE task, so it must touch none of them - which is exactly
 * what build_alt_monitor() already arranges for the alternate sub-mode, and
 * why its comment says a decode-task monitor_process() is safe.
 *
 * ⛔ AND A PRIVATE COPY OF THE AUDIO. s_cap_scratch belongs to the capture
 * task and is already being filled with the NEXT slot by the time decode
 * runs; the alternate path copies for the same reason. */
static monitor_t    *s_sub_mon = NULL;
static float        *s_sub_audio = NULL;        /* the slot, copied at capture */
static int           s_sub_audio_samples = 0;   /* valid samples in it */
static int           s_sub_audio_cap = 0;       /* its capacity */
static float        *s_sub_scratch = NULL;      /* ft8_subtract_signal's */
static int           s_sub_proto = -1;
#endif

/* Wall-clock cap for ONE alternate window's candidate loop. Shorter than the
 * primary's 11 s on purpose: an alternate decode is optional and must never be
 * the reason a primary slot's decode is late. A Fast window's measured decode
 * is ~1.9 s, so 4 s is headroom, not a limit. */
#define JS8_ALT_DECODE_BUDGET_MS  4000

// Slot-start UTC of the last slot we actually RECEIVED, per transmit window.
// Written only where a capture completed, read by the UI to tell "this window is
// free" from "we were transmitting into this window and have no idea".
static volatile int64_t s_last_rx_utc_even = 0;
static volatile int64_t s_last_rx_utc_odd  = 0;

// Slot-start UTC of the last slot we TRANSMITTED in, per window. The counterpart
// of the pair above, and it exists because their comment names a state nobody was
// recording: "we were transmitting into this window and have no idea".
//
// ⛔ Without this the auto-answer readiness gate could not tell "I have not heard
// this window" from "I was busy talking in it", and treated our own transmission
// as a failure to map the band. Roy KI0ER, v1.8.7: after every QSO the robot sat
// out a cycle or two before answering the next CQ, by which time a POTA activator
// had moved on - his "waits 30 seconds". See ft8_robot_occupancy_ready().
static volatile int64_t s_last_tx_utc_even = 0;
static volatile int64_t s_last_tx_utc_odd  = 0;

int64_t ft8_last_rx_utc_for_parity(bool even)
{
    return even ? s_last_rx_utc_even : s_last_rx_utc_odd;
}

int64_t ft8_last_tx_utc_for_parity(bool even)
{
    return even ? s_last_tx_utc_even : s_last_tx_utc_odd;
}

// Called from both TX paths in the slot loop. `slot_sec` is the slot's start UTC.
static void note_tx_slot(int64_t slot_sec, int slot_index)
{
    if ((slot_index % 2) == 0) s_last_tx_utc_even = slot_sec;
    else                       s_last_tx_utc_odd  = slot_sec;
}
// Single reusable capture scratch buffer (decimated 12 kHz audio). Consumed by
// the streaming STFT during capture; not needed once the waterfall is built, so
// one buffer serves every slot (capture is strictly sequential).
static float        *s_cap_scratch = NULL;


int ft8_js8_freetext_count(void) { return js8_reasm_active(&s_js8_reasm); }

bool ft8_js8_freetext_at(int i, ft8_js8_freetext_t *out)
{
    const js8_reasm_run_t *run = js8_reasm_at(&s_js8_reasm, i);
    if (!run || !out) return false;
    snprintf(out->sender, sizeof(out->sender), "%s", run->sender);
    out->freq_hz    = run->freq_hz;
    out->frames     = run->n_seen;
    out->secs       = (int)(run->last_slot - run->first_slot) + 15;
    out->compressed = run->compressed;
    out->truncated  = run->overflowed || run->text_full;
    snprintf(out->text, sizeof(out->text), "%s", run->text);
    return true;
}

/* ---- Slot-audio capture (M1: the JS8 reference corpus) ------------------
 *
 * See the long note in ft8_test.h for WHY this and not rxcap. Short version:
 * s_cap_scratch is the decoder's own input - 12 kHz, slot-aligned, the same
 * 180000 samples the FT8 reference WAVs in test/wav_reference hold - and
 * rxcap is the 48 kHz codec output after the AGC.
 *
 * Snapshot point: after the last monitor_process() of the slot, where the
 * buffer is complete INCLUDING the zero-padded dead-air tail. Taken before
 * the decode is queued, because the decode task is what reuses nothing here
 * but the next capture does, and the next capture arms ~1.7 s later. */
static int16_t      *s_slotcap      = NULL;   /* PSRAM, SLOT_SAMPLES_MAX int16 */
static uint32_t      s_slotcap_n    = 0;      /* samples actually held      */
static int64_t       s_slotcap_sec  = 0;      /* the slot's UTC boundary    */
static int           s_slotcap_peak = 0;   /* after normalising  */
static float         s_slotcap_fpeak = 0;  /* BEFORE normalising */
static const char   *s_slotcap_prot = "";
static uint32_t      s_slotcap_seq  = 0;
static volatile bool s_slotcap_en   = false;
static volatile bool s_slotcap_hold = false;

void ft8_slotcap_hold(bool on) { s_slotcap_hold = on; }
bool ft8_slotcap_enabled(void) { return s_slotcap_en; }

void ft8_slotcap_set_enabled(bool on)
{
    if (on == s_slotcap_en) return;
    s_slotcap_en = on;
    if (!on) {
        /* Keep the buffer: the operator almost always wants the LAST slot
         * after switching recording off, and 360 KB of PSRAM out of 13 MB is
         * not worth losing it over. Freed only on ft8_test teardown. */
        ESP_LOGW(TAG, "slotcap: OFF (last slot kept, seq=%u)",
                 (unsigned)s_slotcap_seq);
        return;
    }
    ESP_LOGW(TAG, "slotcap: ON - every complete slot is kept as 12 kHz PCM");
}

const int16_t *ft8_slotcap_data(uint32_t *n, int64_t *slot_sec, int *peak,
                                const char **proto, uint32_t *seq, float *fpeak)
{
    if (n)        *n        = s_slotcap_n;
    if (slot_sec) *slot_sec = s_slotcap_sec;
    if (peak)     *peak     = s_slotcap_peak;
    if (proto)    *proto    = s_slotcap_prot;
    if (seq)      *seq      = s_slotcap_seq;
    if (fpeak)    *fpeak    = s_slotcap_fpeak;
    return (s_slotcap && s_slotcap_n) ? s_slotcap : NULL;
}

/* THE SCALE IS THE WHOLE PROBLEM HERE, so it is written down.
 *
 * s_cap_scratch holds RAW int16 MAGNITUDES, not a +/-1.0 signal: dsp.c builds
 * it from audio_read_samples' int16 with a sign-flip mixer and a decimating
 * FIR, neither of which normalises (dsp.c:1187).
 *
 * monitor_process() is not scale-free. It converts each bin to dB and then
 * packs it as `2*db + 240`, CLAMPED to 0..255 - a window of -120..0 dB
 * (monitor.c:189). Anything above about +7.5 dB saturates to 255, and a
 * waterfall of 255s has no contrast for the Costas sync to find.
 *
 * So the corpus is written NORMALISED: the slot's own peak is scaled to
 * int16 full scale, and the WAV is divided by 32768 again on load, which puts
 * the harness in the +/-1.0 convention the 35 FT8 references already use.
 *
 * ⚠ WHAT THIS DOES NOT SETTLE. If the live float peak is large enough that
 * the board's own waterfall is clamping, then the corpus is KINDER than the
 * board and a harness pass would not mean the board can do it. That is why
 * `peak_float` is reported in /api/slot.json rather than thrown away - it is
 * the measurement that decides whether the live path has a saturation defect,
 * and it has NOT been measured yet. Do not assume either answer. */
static void slotcap_take(const float *src, uint32_t n, int64_t slot_sec,
                         const char *proto)
{
    if (!s_slotcap_en || s_slotcap_hold) return;
    if (n == 0 || n > SLOT_SAMPLES_MAX) return;
    if (!s_slotcap) {
        s_slotcap = heap_caps_malloc(SLOT_SAMPLES_MAX * sizeof(int16_t),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_slotcap) {
            s_slotcap_en = false;
            ESP_LOGE(TAG, "slotcap: no PSRAM for %d samples - disabled",
                     SLOT_SAMPLES_MAX);
            return;
        }
    }

    float fpeak = 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        float a = src[i] < 0.0f ? -src[i] : src[i];
        if (a > fpeak) fpeak = a;
    }
    /* A silent slot must stay silent rather than be amplified into noise, so
     * the gain is only applied when there is something to scale. */
    float gain = (fpeak > 1e-6f) ? (32767.0f / fpeak) : 0.0f;

    int peak = 0;
    for (uint32_t i = 0; i < n; i++) {
        float   x = src[i] * gain;
        int32_t v = (int32_t)(x < 0.0f ? x - 0.5f : x + 0.5f);
        if (v >  32767) v =  32767;
        if (v < -32768) v = -32768;
        s_slotcap[i] = (int16_t)v;
        int a = v < 0 ? -v : v;
        if (a > peak) peak = a;
    }
    s_slotcap_n     = n;
    s_slotcap_sec   = slot_sec;
    s_slotcap_peak  = peak;
    s_slotcap_fpeak = fpeak;
    s_slotcap_prot  = proto;
    s_slotcap_seq++;
    ESP_LOGI(TAG, "slotcap: slot UTC %lld kept (%lu smp, float peak %.1f = "
                  "%.1f dB, gain x%.3f, %s, seq=%u)",
             (long long)slot_sec, (unsigned long)n, fpeak,
             20.0f * log10f(fpeak > 1e-6f ? fpeak : 1e-6f), gain, proto,
             (unsigned)s_slotcap_seq);
}

// Shared kiss-FFT scratch, reused by EVERY monitor's STFT (monitor_process).
// monitor_process is called only from the capture task, one monitor at a time,
// strictly sequentially (captures never overlap; decode works on the pre-built
// waterfall and never touches the FFT), so a single shared config is race-free.
// Sharing was first made to force the hot FFT buffer into INTERNAL SRAM: with
// per-monitor buffers, only the first won the internal-RAM lottery and the
// second spilled to PSRAM, making its STFT ~10x slower (measured) on the
// monitor that spilled. ⚠ That reason no longer holds: since 7da2bd8e the
// shared buffer is ALWAYS PSRAM (an internal one crash-looped the boot - see
// build_monitor_pool()). The steady state was PSRAM on ~110 boots before that,
// STFT p50 ~1140 ms over 8328 slots on v2.1.2, inside the deadline. What the
// sharing still buys: every monitor gets the SAME memory, so no slot pays a
// different STFT cost, and one buffer instead of one per monitor.
static void         *s_shared_fft_work = NULL;
static kiss_fftr_cfg s_shared_fft_cfg  = NULL;
static bool          s_shared_fft_internal = false;  // diag: did it land internal?

/* The STFT scratch pair, shared on exactly the same terms and for the same
 * reason. It was two VLAs on ft8_task's stack until 2026-10-14, when JS8 Slow's
 * nfft of 7680 made the pair ~61 KB and overflowed a 64 KB stack on the first
 * Slow capture - see the note in monitor.h. Shared rather than per-monitor
 * because monitor_process is capture-task-only and strictly sequential (the
 * paragraph above), and because four private copies of a 61 KB pair is 246 KB
 * of PSRAM for buffers only one monitor can be using. */
static kiss_fft_scalar *s_shared_stft_time = NULL;
static kiss_fft_cpx    *s_shared_stft_freq = NULL;

// Return the index of a free pool monitor, or -1 if all are in flight.
static int find_free_buffer(void)
{
    for (int i = 0; i < FT8_NUM_BUFFERS; i++) {
        if (!s_buf_busy[i]) return i;
    }
    return -1;
}

// Release the shared FFT scratch (once). Callers must first NULL each monitor's
// fft_work so monitor_free() doesn't also try to free it (double-free).
static void free_shared_fft(void)
{
    if (s_shared_fft_work) { free(s_shared_fft_work); s_shared_fft_work = NULL; }
    s_shared_fft_cfg = NULL;
    s_shared_fft_internal = false;
    if (s_shared_stft_time) { free(s_shared_stft_time); s_shared_stft_time = NULL; }
    if (s_shared_stft_freq) { free(s_shared_stft_freq); s_shared_stft_freq = NULL; }
}

/* ⛔ DROP OUR REFERENCES TO THE CAPTURE POOL WITHOUT FREEING ANY OF IT.
 *
 * For the ONE case where freeing is the crash: the decode task did not exit
 * within ft8_task's bounded wait, so its core-0 worker may still be reading a
 * monitor's waterfall. Hardware-captured 2026-09-01 on v1.10.5 - a Load access
 * fault in estimate_snr_db (ft8_lib decode.c:471) reading block[bin], MTVAL a
 * garbage pointer, 20 s AFTER `ft8_task exiting` had already logged.
 *
 * This is the rule the rest of the teardown already follows and this one path
 * ignored: reap_pending_tasks() deliberately reaps nothing on a join timeout,
 * and the worker context is deliberately LEAKED with the comment "a small leak
 * beats a crash". The pool is the same trade at a larger size - two waterfalls
 * (163 KB each in FT8, 82 KB in FT4) plus scratch, in PSRAM, where there are
 * ~15 MB free, and only on a pathological timeout.
 *
 * The next FT8 entry builds a fresh pool because every pointer here is NULL.
 *
 * ⚠ Do NOT "fix" the underlying starvation by widening the 15 s wait. The
 * worker is tskIDLE_PRIORITY+1 on core 0, and returning to the panadapter puts
 * taskLVGL back on that core at ~74 % - the log showed `idle0 0.0%` at the
 * moment of the fault. A longer bound changes the odds, not the race; this
 * file already records two fixes falsified for exactly that reasoning. */

static void forget_capture_pool(void)
{
    for (int i = 0; i < FT8_NUM_BUFFERS; i++) s_mon_pool[i] = NULL;
    s_shared_fft_work     = NULL;
    s_shared_fft_cfg      = NULL;
    s_shared_fft_internal = false;
    s_shared_stft_time    = NULL;   /* abandoned with the rest, never freed here */
    s_shared_stft_freq    = NULL;
    s_cap_scratch         = NULL;
    s_pool_proto          = -1;
    /* The alternate monitor is abandoned on exactly the same terms and for
     * exactly the same reason: this path is reached only when the decode task
     * did not exit within the bounded wait, so it may still be reading the
     * alternate waterfall. A leak in PSRAM beats a use-after-free. */
    for (int i = 0; i < FT8_NUM_ALT_BUFFERS; i++) {
        s_alt_pool[i]          = NULL;
        s_alt_busy[i]          = false;
        s_alt_audio[i]         = NULL;
        s_alt_audio_samples[i] = 0;
        s_alt_proto[i]         = -1;
    }
}

// Free the monitor pool + capture scratch (idempotent; safe on partial alloc).
static void free_capture_pool(void)
{
    for (int i = 0; i < FT8_NUM_BUFFERS; i++) {
        if (s_mon_pool[i]) {
            // Only detach the shared FFT (freed once below). If a partial build
            // left this monitor with its OWN per-monitor fft_work (shared not
            // set up yet), leave it so monitor_free() frees it - no leak.
            if (s_mon_pool[i]->fft_work == s_shared_fft_work)
                s_mon_pool[i]->fft_work = NULL;
            /* Same for the STFT pair - shared, freed once by free_shared_fft(). */
            if (s_mon_pool[i]->timedata == s_shared_stft_time)
                s_mon_pool[i]->timedata = NULL;
            if (s_mon_pool[i]->freqdata == s_shared_stft_freq)
                s_mon_pool[i]->freqdata = NULL;
            monitor_free(s_mon_pool[i]);
            heap_caps_free(s_mon_pool[i]);
            s_mon_pool[i] = NULL;
        }
    }
    free_shared_fft();
    if (s_cap_scratch) { heap_caps_free(s_cap_scratch); s_cap_scratch = NULL; }
    if (s_slotcap) { heap_caps_free(s_slotcap); s_slotcap = NULL;
                     s_slotcap_n = 0; }
    s_pool_proto = -1;
    free_alt_monitor();   /* T132 - same lifetime as the pool it rides on */
}

// Map the sub-mode flag to a decoder protocol. ONE copy: the QSO ladder and
// the TX builders ask through ft8_op_mode_protocol() rather than repeating the
// switch - see the note in ft8_test.h.
ftx_protocol_t ft8_op_mode_protocol_for(ft8_op_mode_t m)
{
    switch (m)
    {
    case FT8_OP_MODE_FT4: return FTX_PROTOCOL_FT4;
    /* ⭐ THE SUBMODE IS PART OF THE PROTOCOL, NOT A SETTING THE PHYSICAL LAYER
     * READS LATER. Each JS8 submode has its own NSPS, slot period, tone
     * spacing and sync arrays, so resolving it HERE means every caller that
     * already asks this function - the decoder pool, the TX builders, the QSO
     * ladder, the waterfall - gets the right physical layer without knowing a
     * submode exists. settings_get_js8_submode() clamps anything unknown back
     * to Normal, so the default below is unreachable rather than lenient. */
    case FT8_OP_MODE_JS8:
        switch (settings_get_js8_submode())
        {
        case 1:  return FTX_PROTOCOL_JS8_FAST;
        case 2:  return FTX_PROTOCOL_JS8_TURBO;
        case 4:  return FTX_PROTOCOL_JS8_SLOW;
        default: return FTX_PROTOCOL_JS8;
        }
    default:              return FTX_PROTOCOL_FT8;
    }
}

ftx_protocol_t ft8_op_mode_protocol(void)
{
    return ft8_op_mode_protocol_for(ft8_op_mode_get());
}

static inline ftx_protocol_t proto_for_mode(void)
{
    return ft8_op_mode_protocol();
}

// Free just the monitor objects (keep s_cap_scratch, which is protocol-agnostic
// and sized for the larger FT8 slot). Used by the FT8<->FT4 rebuild path.
static void free_monitor_objects(void)
{
    for (int i = 0; i < FT8_NUM_BUFFERS; i++) {
        if (s_mon_pool[i]) {
            if (s_mon_pool[i]->fft_work == s_shared_fft_work)
                s_mon_pool[i]->fft_work = NULL;  // shared - freed once below
            if (s_mon_pool[i]->timedata == s_shared_stft_time)
                s_mon_pool[i]->timedata = NULL;  // shared - freed once below
            if (s_mon_pool[i]->freqdata == s_shared_stft_freq)
                s_mon_pool[i]->freqdata = NULL;  // shared - freed once below
            monitor_free(s_mon_pool[i]);
            heap_caps_free(s_mon_pool[i]);
            s_mon_pool[i] = NULL;
        }
    }
    // The shared FFT is nfft-specific, so a protocol rebuild must drop it too;
    // build_monitor_pool() allocates a fresh one for the new protocol.
    free_shared_fft();
    s_pool_proto = -1;
}

// Allocate + monitor_init the pool for `proto`, relocating each STFT window to
// PSRAM (see the long note inline). Returns false on any alloc failure (caller
// frees). Sets s_pool_proto on success.
static bool build_monitor_pool(ftx_protocol_t proto)
{
    const monitor_config_t cfg = {
        .f_min       = 200.0f,
        .f_max       = 3000.0f,
        .sample_rate = SR_HZ,
        .time_osr    = 2,
        .freq_osr    = 2,
        .protocol    = proto,
    };
    for (int i = 0; i < FT8_NUM_BUFFERS; i++) {
        s_mon_pool[i] = heap_caps_malloc(sizeof(monitor_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_buf_busy[i] = false;
        if (!s_mon_pool[i]) {
            ESP_LOGE(TAG, "alloc for monitor %d/%d failed", i, FT8_NUM_BUFFERS);
            return false;
        }
        monitor_init(s_mon_pool[i], &cfg);   // allocates the waterfall in PSRAM
        /* ⛔ monitor_init() does not check its own allocations, and a NULL
         * waterfall is only found by the first capture writing through it.
         * Serial-captured 2026-09-11 on the dev bench: WSPR -> FT8 with WSPR
         * still holding 11.25 MB left ~900 KB of PSRAM, the capture scratch
         * fitted, one 163 KB waterfall did not - and `ft8` took a Store access
         * fault at MTVAL 0 (monitor.c:181) seven seconds later, on the first
         * slot. The pool was logged as "built" the whole time. */
        if (!monitor_alloc_ok(s_mon_pool[i])) {
            ESP_LOGE(TAG, "monitor %d/%d: buffers not allocated (%u KB PSRAM free)",
                     i, FT8_NUM_BUFFERS,
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            return false;
        }
        /* The STFT window and last_frame are allocated in PSRAM by
         * monitor_init() itself since 2026-12-01 (components/ft8_lib/common/
         * monitor.c, stft_alloc) - this block used to move them afterwards.
         * The measurement that decided PSRAM (T133, bench1 2026-10-30):
         *     mon 0  last_frame 0x5010c0ac INTERNAL   stft p50 2154 ms
         *     mon 1  last_frame 0x492a79dc PSRAM      stft p50  873 ms
         * 0x5010c0ac is the 32 KB LP/RTC SRAM (SOC_RTC_DRAM_LOW), which the
         * generic heap calls internal but is far slower from the HP core than
         * cached PSRAM; monitor_process() memmoves last_frame twice per block.
         * The FFT work area is the opposite case and stays internal (below). */
    }

    // Build ONE shared kiss-FFT config in internal SRAM and repoint every
    // monitor at it (see s_shared_fft_work comment). Try internal first; if the
    // fragmented internal heap can't hold it right now, fall back to PSRAM -
    // that's symmetric and no worse than the old spilled buffer, and it can
    // never fail the pool build.
    // ⛔ The shared buffer from a PREVIOUS build, captured before it is
    // overwritten below. On a rebuild that skipped the teardown, every monitor
    // still points at it - and the loop further down used to free
    // s_mon_pool[i]->fft_work unconditionally, so the SAME block was freed once
    // per monitor. That is a tlsf double-free and it reboots the device.
    //
    // Serial-captured 2026-08-19 switching into FT8, and it explains the
    // "one unreproduced tlsf_free double-free" that had been open since v1.3.0:
    //     W ft8_view: FT8 view visible but no ft8_task alive - respawning
    //     I ft8_test: monitor pool built for FT8
    //     assert failed: tlsf_free - block already marked as free
    // The respawn watchdog raced the normal FT8-entry path and the pool was
    // built twice with no teardown between.
    //
    // The two TEARDOWN paths already make exactly this check before freeing the
    // shared buffer once (see free_monitor_pool / reinit_pool_if_mode_changed);
    // only the build path was missing it.
    void *prev_shared = s_shared_fft_work;
    kiss_fft_scalar *prev_stft_time = s_shared_stft_time;
    kiss_fft_cpx    *prev_stft_freq = s_shared_stft_freq;

    /* ⛔ PSRAM, NOT INTERNAL, AND THAT IS A MEASUREMENT NOT A PREFERENCE.
     *
     * These two were tried INTERNAL-first, as the FFT work area below is. It
     * works and it costs 30.7 KB of internal RAM at FT8/JS8 Normal's nfft -
     * because moving them off ft8_task's stack does NOT give the stack's
     * memory back. A task stack is reserved whole at creation, so the 30 KB
     * these used to occupy there is still committed; allocating them again
     * from the internal heap spends it twice. Measured on the dev bench
     * 2026-10-14: the per-slot internal-heap MINIMUM went from 7-22 KB free to
     * 0 KB on the identical workload.
     *
     * The decision is the same one the FFT work area's own comment already
     * argues at length: do not reserve scarce internal RAM to speed up an STFT
     * that meets its deadline with room to spare. Measured with the scratch
     * internal, stft was 0.3-1.9 s for Normal/Fast/Turbo and 3.3-3.8 s for
     * Slow, against slots of 6-30 s. See project_internal_ram_bss_audit. */
    {
        size_t t_sz = (size_t)s_mon_pool[0]->nfft * sizeof(kiss_fft_scalar);
        size_t f_sz = ((size_t)s_mon_pool[0]->nfft / 2 + 1) * sizeof(kiss_fft_cpx);
        s_shared_stft_time = heap_caps_malloc(t_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_shared_stft_freq = heap_caps_malloc(f_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_shared_stft_time || !s_shared_stft_freq) {
            ESP_LOGE(TAG, "shared STFT scratch alloc (%u + %u B) failed",
                     (unsigned)t_sz, (unsigned)f_sz);
            return false;
        }
        ESP_LOGI(TAG, "shared STFT scratch: %u + %u B PSRAM (nfft %d)",
                 (unsigned)t_sz, (unsigned)f_sz, s_mon_pool[0]->nfft);
    }

    size_t fft_work_size = 0;
    kiss_fftr_alloc(s_mon_pool[0]->nfft, 0, NULL, &fft_work_size);

    /* ⛔ ASK BEFORE TRYING. This wants ~38 kB of INTERNAL RAM and the largest
     * internal block after boot settles is about 27 kB, so the attempt fails
     * essentially every time - measured on ~110 boots in the bench capture,
     * including two where 59.8 kB and 69.8 kB were free. FREE MEMORY WAS NEVER
     * THE CONSTRAINT; fragmentation is, and no amount of free bytes fixes a
     * request larger than the largest block.
     *
     * The fallback below is correct and the decoder is comfortable on PSRAM
     * (3.1 s of an 11 s budget, bench 2026-10-09). The problem was only that a
     * DESIGNED fallback announced itself as a failure: heapwatch logs every
     * failed allocation at ERROR, so this printed a red line on every boot for
     * months and trained the eye to skip it. A diagnostic that cries wolf on a
     * healthy path is worse than none - the same reasoning as the flash-persist
     * streak reporting in util/diag_log.c.
     *
     * ⚠ DO NOT "FIX" THIS BY RESERVING THE 38 kB INTERNAL. That trades away
     * most of what the 2026-10-09 .bss audit recovered, to speed up an FFT that
     * already meets its deadline with 72% of the budget unused. Measure the
     * decode time before ever reconsidering - see project_internal_ram_bss_audit. */
    /* ⛔⛔ AND NOW NOT EVEN TRIED (2026-12-01). The one time the internal
     * attempt SUCCEEDS is the worst time for it: FT8 starting early in boot
     * (simulation mode does not wait for the QMX, so the pool builds at ~9.6 s,
     * before dsp_init, WiFi and httpd have allocated). Measured on bench1:
     * "shared FFT scratch: 38676 B in INTERNAL" at 9.6 s, internal free 16.5 KB
     * at app_main exit, 3.7 KB at httpd start, then an mdns load fault - a
     * crash loop. The steady state was already PSRAM on ~110 boots, so this
     * makes every boot what nearly every boot already was. */
    size_t int_lblk = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);  /* log only */
    s_shared_fft_work = heap_caps_malloc(fft_work_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_shared_fft_internal = false;
    if (!s_shared_fft_work) {
        ESP_LOGE(TAG, "shared FFT scratch alloc (%u B) failed", (unsigned)fft_work_size);
        return false;
    }
    size_t chk = fft_work_size;
    s_shared_fft_cfg = kiss_fftr_alloc(s_mon_pool[0]->nfft, 0, s_shared_fft_work, &chk);
    for (int i = 0; i < FT8_NUM_BUFFERS; i++) {
        // Drop the per-monitor FFT scratch monitor_init created (allocated with
        // plain malloc, so free() it) and point at the shared one.
        //
        // Free ONLY a buffer this monitor owns. A pointer equal to a shared
        // buffer belongs to the pool, and freeing it here frees it once per
        // monitor - see the prev_shared note above.
        void *w = s_mon_pool[i]->fft_work;
        if (w && w != prev_shared && w != s_shared_fft_work) free(w);
        s_mon_pool[i]->fft_work = s_shared_fft_work;
        s_mon_pool[i]->fft_cfg  = s_shared_fft_cfg;

        /* Same ownership rule for the STFT pair. */
        kiss_fft_scalar *td = s_mon_pool[i]->timedata;
        if (td && td != prev_stft_time && td != s_shared_stft_time) free(td);
        s_mon_pool[i]->timedata = s_shared_stft_time;

        kiss_fft_cpx *fd = s_mon_pool[i]->freqdata;
        if (fd && fd != prev_stft_freq && fd != s_shared_stft_freq) free(fd);
        s_mon_pool[i]->freqdata = s_shared_stft_freq;
    }

    if (prev_shared) {
        // The pool was rebuilt without a teardown, which should not happen. The
        // old shared buffer is now unreferenced, but a decode may still be
        // running against it on the other core - so it is deliberately LEAKED
        // once rather than risk a use-after-free, which would be harder to
        // diagnose than the leak and just as fatal.
        //
        // LOUD on purpose: this is the double-build itself, and #199 is about
        // stopping it happening rather than surviving it. A silent survival
        // would leave the root cause invisible, which is how it stayed open for
        // months in the first place.
        ESP_LOGW(TAG, "monitor pool rebuilt with no teardown - old shared FFT "
                      "scratch leaked (see #199). Was the ft8_task respawned?");
    }

    s_pool_proto = (int)proto;
    ESP_LOGI(TAG, "monitor pool built for %s: block=%d samples, %d blocks/slot, %u KB waterfall each",
             ftx_protocol_name(proto),
             s_mon_pool[0]->block_size, s_mon_pool[0]->wf.max_blocks,
             (unsigned)((size_t)s_mon_pool[0]->wf.max_blocks * s_mon_pool[0]->wf.block_stride
                        * sizeof(s_mon_pool[0]->wf.mag[0]) / 1024));
    /* Name the REASON, not just the destination: "PSRAM" alone invites the
     * question this line now answers, and the answer is the largest internal
     * block, never the free total. */
    ESP_LOGI(TAG, "shared FFT scratch: %u B in %s (nfft=%d, internal largest block %u B)"
                  " - all %d monitors share it",
             (unsigned)fft_work_size, s_shared_fft_internal ? "INTERNAL" : "PSRAM",
             s_mon_pool[0]->nfft, (unsigned)int_lblk, FT8_NUM_BUFFERS);

    /* ⛔⛔ T133 DIAGNOSTIC - WHERE EACH MONITOR'S PRIVATE BUFFERS LANDED.
     *
     * MEASURED on bench1 2026-10-30: the per-slot stft_ms is BIMODAL, ~905 ms
     * and ~1915 ms, alternating STRICTLY slot by slot (71 flips in 80 adjacent
     * pairs over 81 slots). FT8_NUM_BUFFERS is 2 and find_free_buffer() hands
     * them out alternately while a decode is still running, so the pattern IS
     * this pool: one monitor costs twice the STFT of the other for identical
     * work - same nfft, same config, same block count.
     *
     * That makes 6ace379c's "JS8 stft p50 1872 ms" the SLOW monitor's number,
     * and the whole T132 budget was scaled off it.
     *
     * THE HYPOTHESIS THIS LINE EXISTS TO KILL OR CONFIRM. After the shared
     * FFT work area and the shared STFT pair, `last_frame` is the ONLY hot
     * per-monitor allocation left, and monitor_process() memmoves the whole
     * thing twice per block - 93 blocks x 2 x 15360 B a slot. It is 15360 B
     * at this nfft, just under the 16 KB PSRAM-spill threshold, so plain
     * malloc() puts it in INTERNAL RAM while there is room and in PSRAM once
     * there is not. The s_shared_fft_work comment above records exactly this
     * failure for fft_work: "only the first won the scarce-internal-RAM
     * lottery and the second spilled to PSRAM, making its STFT ~10x slower
     * (measured)". That was fixed for fft_work and last_frame was left.
     *
     * ⚠ AND THERE IS A READING THAT POINTS THE OTHER WAY, which is why this
     * is a diagnostic and not a fix. T132's alternate monitor has ALL of its
     * buffers explicitly in PSRAM and measured stft 558 ms over 100 blocks at
     * nfft 2400; scaled to 93 blocks at nfft 3840 that is ~880 ms, which is
     * the FAST monitor, not the slow one. If all-PSRAM is fast, spilling to
     * PSRAM cannot be the penalty. One of those two readings is wrong and
     * this line says which.
     *
     * Addresses, not just a verdict: internal SRAM and PSRAM are different
     * ranges on this part, so the raw pointer is the evidence and the
     * INTERNAL/PSRAM word is the convenience. */
    for (int i = 0; i < FT8_NUM_BUFFERS; i++) {
        const monitor_t *m = s_mon_pool[i];
        ESP_LOGI(TAG, "monplace %d: last_frame %p %-8s | window %p %-8s | "
                      "wf.mag %p %-8s | timedata %p | freqdata %p | fft_work %p",
                 i,
                 (void *)m->last_frame, mem_where(m->last_frame),
                 (void *)m->window,     mem_where(m->window),
                 (void *)m->wf.mag,     mem_where(m->wf.mag),
                 (void *)m->timedata, (void *)m->freqdata, (void *)m->fft_work);
    }
    return true;
}

/* ---- T132: the alternate monitor ---------------------------------------
 *
 * Tear it down. Idempotent, and safe on a partial build. Nothing here is
 * shared with the primary pool (see s_alt_pool), so every buffer is this
 * monitor's own and monitor_free() may free all of them.
 *
 * ⛔ THE CALLER MUST HAVE DRAINED IT FIRST. Freeing a waterfall the decode
 * task is still reading is the crash this file already records twice - the
 * FT8->FT4 Load access fault at reinit_pool_if_mode_changed(), and the
 * estimate_snr_db fault in forget_capture_pool(). s_alt_busy[] is the test. */
static void free_alt_monitor(void)
{
    for (int i = 0; i < FT8_NUM_ALT_BUFFERS; i++) {
        if (s_alt_pool[i]) {
            monitor_free(s_alt_pool[i]);
            heap_caps_free(s_alt_pool[i]);
            s_alt_pool[i] = NULL;
        }
        s_alt_busy[i] = false;
        if (s_alt_audio[i]) { heap_caps_free(s_alt_audio[i]); s_alt_audio[i] = NULL; }
        s_alt_audio_samples[i] = 0;
        s_alt_proto[i] = -1;
    }
}

/* Build the alternate monitor for `proto`, plus the audio copy buffer sized
 * for `primary_samples`. Returns false on any failure, having freed whatever
 * it got - the caller then simply runs without an alternate. */
#if FT8_SUBTRACT_PASSES > 1
/* Lazily build the subtract pass's monitor and buffers. Returns false and
 * says why if anything is missing - the second pass is optional by
 * construction, exactly like the alternate sub-mode, so a shortage stands it
 * down for the session instead of refusing to decode.
 *
 * ⛔ monitor_init() DOES NOT CHECK ITS OWN ALLOCATIONS (see the alternate's
 * note): a NULL waterfall is only found by the first STFT writing through it.
 * monitor_alloc_ok() is not optional here. */
static bool ensure_sub_pass(ftx_protocol_t proto, int samples)
{
    if (s_sub_mon && s_sub_proto == (int)proto && s_sub_audio_cap >= samples
        && s_sub_scratch)
        return true;

    if (s_sub_mon) { monitor_free(s_sub_mon); heap_caps_free(s_sub_mon); s_sub_mon = NULL; }
    if (s_sub_audio) { heap_caps_free(s_sub_audio); s_sub_audio = NULL; s_sub_audio_cap = 0; }
    if (s_sub_scratch) { heap_caps_free(s_sub_scratch); s_sub_scratch = NULL; }
    s_sub_proto = -1;

    const monitor_config_t cfg = {
        .f_min = 200.0f, .f_max = 3000.0f, .sample_rate = SR_HZ,
        .time_osr = 2, .freq_osr = 2, .protocol = proto,
    };
    s_sub_mon = heap_caps_malloc(sizeof(monitor_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_sub_audio = heap_caps_malloc((size_t)samples * sizeof(float),
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_sub_scratch = heap_caps_malloc((size_t)ft8_subtract_scratch_floats(FT8_NN)
                                     * sizeof(float),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_sub_mon || !s_sub_audio || !s_sub_scratch) {
        ESP_LOGW(TAG, "subtract pass: alloc failed (%u KB PSRAM free)"
                      " - second decode pass off this session",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        goto fail;
    }
    s_sub_audio_cap = samples;
    monitor_init(s_sub_mon, &cfg);
    if (!monitor_alloc_ok(s_sub_mon)) {
        ESP_LOGW(TAG, "subtract pass: monitor buffers not allocated"
                      " - second decode pass off this session");
        goto fail;
    }
    /* ⛔ KEEPS monitor_init()'s OWN fft_work and STFT buffers, and that is the
     * whole point: this monitor's STFT runs on the DECODE task, so it must not
     * borrow s_shared_fft_work or the s_shared_stft_* pair the pool monitors
     * share. Do not "optimise" it to share them. */
    s_sub_proto = (int)proto;
    ESP_LOGI(TAG, "subtract pass ready (%d passes, %d samples, nfft %d)",
             FT8_SUBTRACT_PASSES, samples, s_sub_mon->nfft);
    return true;
fail:
    if (s_sub_mon) { heap_caps_free(s_sub_mon); s_sub_mon = NULL; }
    if (s_sub_audio) { heap_caps_free(s_sub_audio); s_sub_audio = NULL; }
    if (s_sub_scratch) { heap_caps_free(s_sub_scratch); s_sub_scratch = NULL; }
    s_sub_audio_cap = 0;
    return false;
}
#endif

static bool build_alt_monitor(int ai, ftx_protocol_t proto, int primary_samples)
{
    const monitor_config_t cfg = {
        .f_min = 200.0f, .f_max = 3000.0f, .sample_rate = SR_HZ,
        .time_osr = 2, .freq_osr = 2, .protocol = proto,
    };

    s_alt_pool[ai] = heap_caps_malloc(sizeof(monitor_t),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_alt_pool[ai]) {
        ESP_LOGW(TAG, "alt monitor: alloc failed - alternate decode off this session");
        return false;
    }
    s_alt_busy[ai] = false;
    monitor_init(s_alt_pool[ai], &cfg);
    /* ⛔ monitor_init() DOES NOT CHECK ITS OWN ALLOCATIONS, and a NULL
     * waterfall is only found by the first capture writing through it - the
     * Store access fault at MTVAL 0 the primary builder's comment records.
     * The alternate is optional, so a failure here is a warning and a quiet
     * stand-down, not a refusal to run JS8. */
    if (!monitor_alloc_ok(s_alt_pool[ai])) {
        ESP_LOGW(TAG, "alt monitor for %s: buffers not allocated (%u KB PSRAM free)"
                      " - alternate decode off",
                 ftx_protocol_label(proto),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        free_alt_monitor();
        return false;
    }

    /* The STFT buffers (window, last_frame, timedata, freqdata) come from
     * PSRAM already - monitor_init() allocates them there (monitor.c,
     * stft_alloc). Only the FFT work area is moved here: at Fast's nfft of
     * 2400 it is under the 16 KB PSRAM-spill threshold, so malloc() put it in
     * scarce internal RAM, and this monitor cannot share the pool's.
     *
     * ⚠ fft_work is REBUILT, not copied: kiss_fftr_alloc() constructs the
     * cfg inside the buffer it is given, and a memcpy of that buffer to a new
     * address is not something kiss_fft promises to survive. */
    {
        monitor_t *m = s_alt_pool[ai];
        size_t ws = 0;
        kiss_fftr_alloc(m->nfft, 0, NULL, &ws);
        void *w = heap_caps_malloc(ws, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (w) {
            size_t chk = ws;
            kiss_fftr_cfg cfg2 = kiss_fftr_alloc(m->nfft, 0, w, &chk);
            if (cfg2) {
                free(m->fft_work);
                m->fft_work = w;
                m->fft_cfg  = cfg2;
            } else {
                heap_caps_free(w);      /* keep the internal one rather than none */
            }
        }
    }

    s_alt_audio[ai] = heap_caps_malloc((size_t)primary_samples * sizeof(float),
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_alt_audio[ai]) {
        ESP_LOGW(TAG, "alt audio buffer (%u KB) failed - alternate decode off",
                 (unsigned)((size_t)primary_samples * sizeof(float) / 1024));
        free_alt_monitor();
        return false;
    }
    s_alt_audio_samples[ai] = primary_samples;
    s_alt_proto[ai] = (int)proto;
    ESP_LOGI(TAG, "alt monitor built for %s: block=%d samples, %d blocks/slot, "
                  "%u KB waterfall + %u KB audio copy (1 window in %d primary slots)",
             ftx_protocol_label(proto), s_alt_pool[ai]->block_size,
             s_alt_pool[ai]->wf.max_blocks,
             (unsigned)((size_t)s_alt_pool[ai]->wf.max_blocks *
                        s_alt_pool[ai]->wf.block_stride *
                        sizeof(s_alt_pool[ai]->wf.mag[0]) / 1024),
             (unsigned)((size_t)primary_samples * sizeof(float) / 1024),
             JS8_ALT_DUTY_EVERY);
    return true;
}

/* True when every alternate monitor is free. The rebuild paths must see this
 * before they may free anything - see free_alt_monitor(). */
static bool alt_pool_idle(void)
{
    for (int i = 0; i < FT8_NUM_ALT_BUFFERS; i++) if (s_alt_busy[i]) return false;
    return true;
}

/* The alternate sub-modes wanted for this primary, in pool order. With one
 * monitor it is the operator's choice; with more, it is every OTHER JS8 speed
 * that fits the primary slot, and the setting is only the on/off switch. */
static int alt_wanted(ftx_protocol_t primary, ftx_protocol_t *want)
{
    uint8_t want_sub = settings_get_js8_alt_submode();
    if (want_sub == JS8_ALT_OFF) return 0;
#if FT8_NUM_ALT_BUFFERS == 1
    ftx_protocol_t w = js8_alt_proto_for_submode(want_sub);
    if (!js8_alt_fits(primary, w)) return 0;
    want[0] = w;
    return 1;
#else
    static const uint8_t subs[] = { 0, 1, 2, 4 };   /* NSUBMODE, not dense */
    int n = 0;
    for (size_t k = 0; k < sizeof(subs) && n < FT8_NUM_ALT_BUFFERS; k++) {
        ftx_protocol_t w = js8_alt_proto_for_submode(subs[k]);
        if (js8_alt_fits(primary, w)) want[n++] = w;
    }
    return n;
#endif
}

/* The NSUBMODE value js8_alt_select() takes for a protocol - the inverse of
 * js8_alt_proto_for_submode(). */
static uint8_t alt_submode_for_proto(ftx_protocol_t p)
{
    switch (p) {
    case FTX_PROTOCOL_JS8_FAST:  return 1;
    case FTX_PROTOCOL_JS8_TURBO: return 2;
    case FTX_PROTOCOL_JS8_SLOW:  return 4;
    default:                     return 0;
    }
}

/* Top-of-slot: bring the alternate monitors in line with the setting and with
 * the primary protocol. Called once per slot, so a change costs at most one
 * slot; a rebuild that cannot run because a decode is in flight is simply
 * retried next slot, the same policy reinit_pool_if_mode_changed() settled on
 * after the FT8->FT4 crash.
 *
 * `primary_samples` is this protocol's slot length - the audio copies are
 * sized from it, so a primary sub-mode change rebuilds them too. All monitors
 * are rebuilt together: a change is rare, and a partial rebuild is not worth
 * the bookkeeping. */
static void reinit_alt_if_changed(ftx_protocol_t primary, int primary_samples)
{
    /* Zeroed although only want[0..n) is ever read: GCC 14 cannot see that
     * through alt_wanted() and -Werror=maybe-uninitialized stops the Tab5
     * build (found by the first IDF build of this code, 2026-11-21). */
    ftx_protocol_t want[FT8_NUM_ALT_BUFFERS] = {0};
    int n = alt_wanted(primary, want);

    bool same = true;
    for (int i = 0; i < FT8_NUM_ALT_BUFFERS; i++) {
        int w = i < n ? (int)want[i] : -1;
        if (s_alt_proto[i] != w ||
            (w >= 0 && s_alt_audio_samples[i] != primary_samples)) same = false;
    }
    if (same) return;
    if (!alt_pool_idle()) return;      /* a decode is reading one - try next slot */

    bool had_any = false;
    for (int i = 0; i < FT8_NUM_ALT_BUFFERS; i++) if (s_alt_pool[i]) had_any = true;
    free_alt_monitor();
    if (n == 0) {
        if (had_any) ESP_LOGI(TAG, "alt monitor torn down (off, or none fits the primary slot)");
        return;
    }
    for (int i = 0; i < n; i++) {
        /* build_alt_monitor() frees EVERY monitor on its own failure paths,
         * so one failure stands the whole feature down - never half a pool. */
        if (!build_alt_monitor(i, want[i], primary_samples)) {
            free_alt_monitor();
            return;
        }
    }
}

/* How long the slot task will wait for an in-flight decode before giving up on
 * a sub-mode rebuild. Short on purpose: this runs at the top of every slot, so
 * giving up simply retries one slot later - far better than blocking the slot
 * loop for the length of a worst-case decode. */
#define POOL_REBUILD_WAIT_MS 2000

// Top-of-slot check: if the operator switched FT8<->FT4, rebuild the monitor
// pool for the new protocol. We're about to free monitors the decoder may still
// be reading, so first drain any in-flight decode - and if it will not drain,
// DO NOT FREE. On rebuild failure the pool is left empty and the loop's
// find_free_buffer() simply skips slots until the next mode toggle.
static void reinit_pool_if_mode_changed(void)
{
    ftx_protocol_t want = proto_for_mode();
    if ((int)want == s_pool_proto) {
        /* Toggled back before the drain finished - nothing to rebuild, so let
         * capture run again rather than leaving the loop paused for ever. */
        s_pool_quiesce = false;
        return;
    }

    ESP_LOGI(TAG, "sub-mode change -> rebuilding monitor pool for %s",
             ftx_protocol_label(want));

    /* ⛔ THIS FREED MEMORY THE DECODER WAS STILL READING, AND IT CRASHED THE
     * BOARD. Measured on bench dev 2026-09-25, switching FT8 -> FT4:
     *
     *     Guru Meditation Error: Core 1 panic'ed (Load access fault)
     *     MTVAL 0xce116fc7   (not a valid address on this part)
     *     -> ft4_extract_symbol / ft4_extract_likelihood
     *        / ftx_decode_candidate   decode.c:767/383/602
     *
     * The wait was bounded at 400 x 10 ms = 4 s and then fell through to
     * free_monitor_objects() UNCONDITIONALLY. On a saturated band the decode
     * does not finish in 4 s - the same capture shows dec=11136 ms through
     * dec=12791 ms at cand=140, and FT8_DECODE_BUDGET_MS is itself 11000. So
     * the wait expired, the monitors were freed, and the decode task carried
     * on reading the waterfall it no longer owned.
     *
     * ⭐ Non-deterministic, which is why it had survived: the FIRST FT4 switch
     * in the same capture succeeded, with dec=3207 ms - comfortably inside the
     * 4 s. It only kills the board when the band is busy enough to be worth
     * decoding.
     *
     * Two things wrong, and the bound was the lesser one. Waiting longer would
     * only have made it rarer. Freeing a buffer another task is reading is
     * never acceptable at any timeout, so a wait that expires now DEFERS the
     * rebuild instead. This function runs at the top of every slot, so the
     * retry costs one slot in the old sub-mode and nothing else. */
    bool busy = true;
    for (int guard = 0; guard < POOL_REBUILD_WAIT_MS / 10; guard++) {
        busy = false;
        for (int i = 0; i < FT8_NUM_BUFFERS; i++) if (s_buf_busy[i]) busy = true;
        if (!busy) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (busy) {
        /* ⛔ DEFERRING ALONE WAS NOT ENOUGH, and the bench proved it within
         * minutes. On a saturated band the decode runs 12-17 s against a 7.5 s
         * FT4 slot, so a new job is queued before the last one finishes and
         * the busy flags NEVER both clear. Measured 2026-09-25: four
         * consecutive deferrals, and the operator's switch to FT8 simply never
         * happened - the mode button silently did nothing. That is better than
         * the crash it replaced and still not acceptable.
         *
         * So stop FEEDING the queue as well as waiting on it. With the quiesce
         * flag set the slot loop claims no monitor, no new job is queued, and
         * the backlog drains monotonically - which terminates, unlike waiting. */
        if (!s_pool_quiesce) {
            s_pool_quiesce = true;
            ESP_LOGW(TAG, "sub-mode rebuild: a decode is still running after "
                          "%d ms - pausing capture until the queue drains",
                     POOL_REBUILD_WAIT_MS);
        }
        return;                      /* s_pool_proto unchanged -> we try again */
    }

    s_pool_quiesce = false;          /* drained - capture may resume */
    free_monitor_objects();
    if (!build_monitor_pool(want)) {
        ESP_LOGE(TAG, "monitor pool rebuild for %s FAILED - freeing partial",
                 ftx_protocol_name(want));
        free_monitor_objects();
    }

    /* Clear the list AGAIN, here, where the new protocol actually begins.
     *
     * ft8_op_mode_set() already cleared it the moment the operator tapped, and
     * that clear is still right - it is what makes the screen respond at once.
     * But it happens on the LVGL thread while a slot is in flight on the decode
     * task, so a row published in the gap between the two survives it. The
     * decode task's own mid-slot check (see decode_candidate_range) stops the
     * bulk - it was ~30 rows on the bench - and this closes the last
     * candidate-wide window rather than leaving one stale station behind.
     *
     * Idempotent and cheap, and it runs exactly once per sub-mode change: this
     * point is only reached when s_pool_proto actually moved. */
    ft8_screen_clear();
    ft8_pileup_clear();

    /* The timing consensus belongs to the protocol that measured it, so it dies
     * with the list. Observed 2026-10-09 switching FT8 -> JS8 on the dev bench:
     * rows went to 0 as intended while /api/decodes still served
     * dt_consensus=800ms dt_stations=12, both left over from FT8.
     *
     * Harmless only while the list is empty. The timing merge runs AFTER the
     * rows are published (see decode_slot), so the first JS8 slot that decodes
     * anything would publish its rows against an FT8 consensus and an FT8
     * station count - a corrected DT computed from the wrong protocol's
     * measurement, which is exactly the confident-but-meaningless number this
     * whole change exists to stop. One render, but the wrong one.
     *
     * Clearing _valid is enough: every reader goes through
     * ft8_get_last_timing_ms / _stations, and both gate on it. */
    s_last_timing_valid    = false;
    s_last_timing_stations = 0;
}

// ---------------------------------------------------------------------------
// Dual-core decode (Stage 2): a persistent helper on core 0 decodes the
// odd-indexed candidates while the decode task (core 1) takes the even ones.
// ftx_decode_candidate is reentrant (const waterfall, stack-local work) and
// ft8_screen_record_decode is mutex-protected, so the two run safely against
// one shared monitor. See decode_slot for the fan-out/join.
// ---------------------------------------------------------------------------
/* Per-range JS8 frame events kept for the reassembler. A slot holds at most a
 * handful of JS8 signals; this is sized well above that so the cap is a
 * backstop rather than a limit in normal traffic, and an overrun is counted
 * (js8ev_dropped) rather than dropped silently. */
#define FT8_JS8_MAX_EVENTS 24

/* ⭐ ONE TRANSMISSION MUST PUBLISH ONE DECODE.
 *
 * Several candidates lock onto the same signal - adjacent time bins, and
 * sidelobe offsets of a strong carrier - and each one passes CRC-12 carrying
 * the IDENTICAL payload. Without a check, every copy is published.
 *
 * MEASURED on the field Tab5, 2026-10-10, one CQ from the shack at 20 m:
 *
 *   slot 10  cand=140  dec=23     slot 12  cand=140  dec=23
 *   slot 14  cand=140  dec=22     slot 16  cand=140  dec=20
 *
 * All 'CQ OZ1LAV JO65'. The real signal sat at 1494 Hz (+8 dB); the other
 * ~21 copies were the same frame at -22 to -34 dB, mostly on a 100 Hz grid
 * (16 bins x 6.25 Hz), each also appearing at two adjacent dt values. A real
 * JS8Call on the same radio, same signal, decoded it ONCE.
 *
 * ft8_lib's own reference decoder has this check (demo/decode_ft8.c, the
 * decoded_hashtable / found_duplicate block). We never carried it over.
 *
 * ⚠ FT8 hid it: ft8_screen_record_decode() keys by callsign, so 23 decodes
 * collapsed into one row with heard_count 23. It surfaced only in JS8, where
 * data frames bypass that and reach js8_reasm.c as 23 fragments on 23
 * different frequencies. The tcall[] comment below records the same bug from
 * the other side - Randy N4OPI's "one station five times in a slot".
 *
 * ⛔ The harness cannot catch this class: js8_wav_harness.c's decode_slot()
 * drops repeats by text before anything counts them.
 *
 * Compared on the raw payload, not the rendered text, so JS8 data frames -
 * which never render - dedup too. The hash is only a fast pre-filter; a hash
 * hit is confirmed with memcmp, because dropping a REAL decode on a collision
 * would be worse than the duplicates this exists to remove.
 *
 * Shared by both halves of the dual-core fan-out, so it carries its own
 * spinlock. Search and insert happen inside one critical section - two cores
 * decoding the same payload simultaneously would otherwise both find it
 * absent and both publish. */
typedef struct {
    portMUX_TYPE lock;
    int          n;
    uint32_t     hash[FT8_MAX_CANDIDATES];
    uint8_t      payload[FT8_MAX_CANDIDATES][FTX_PAYLOAD_LENGTH_BYTES];
} slot_dedup_t;

/* True if this payload was already published in this slot; records it if not.
 * Returns with the payload recorded either way the caller needs it: a `true`
 * return means DROP. */
static bool slot_dedup_seen(slot_dedup_t *d, const uint8_t *payload)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < FTX_PAYLOAD_LENGTH_BYTES; i++) {
        h ^= (uint32_t)payload[i];
        h *= 16777619u;
    }
    bool seen = false;
    portENTER_CRITICAL(&d->lock);
    for (int i = 0; i < d->n; i++) {
        if (d->hash[i] == h &&
            memcmp(d->payload[i], payload, FTX_PAYLOAD_LENGTH_BYTES) == 0) {
            seen = true;
            break;
        }
    }
    /* Full is not an error: FT8_MAX_CANDIDATES distinct payloads in one slot
     * cannot happen on air. Stop recording and let the rest through rather
     * than silently suppressing real decodes. */
    if (!seen && d->n < FT8_MAX_CANDIDATES) {
        d->hash[d->n] = h;
        memcpy(d->payload[d->n], payload, FTX_PAYLOAD_LENGTH_BYTES);
        d->n++;
    }
    portEXIT_CRITICAL(&d->lock);
    return seen;
}

typedef struct {
    int   n_decoded;
    int   n_osd;       // of n_decoded, how many order-0 OSD produced (0 when it is off)
    int   n_attempted;
    int   n_dup;                       // identical payloads suppressed (see slot_dedup_t)
    float timing[FT8_MAX_CANDIDATES];  // one sample per decoded candidate
    int   n_timing;
    /* Sender-callsign hash for each timing sample, parallel to timing[].
     *
     * Exists because the SAMPLE count does not measure what the consensus
     * needs. Randy N4OPI's 2026-10-08 capture decoded one station five times in
     * a slot (five candidates, five timing samples, one callsign) - so a
     * sample-count test reads "plenty of evidence" while the consensus is in
     * fact a single station's own offset. The DT shown for that station is then
     * (its dt - its own dt) = exactly 0.0, every slot, which tells the operator
     * nothing. Counting DISTINCT SENDERS is the test that catches it. */
    uint32_t tcall[FT8_MAX_CANDIDATES];
    /* Set when this range advanced the QSO early - see the early-advance note
       in the decode loop. decode_slot() skips its own end-of-slot advance when
       it is set, so advance() runs exactly ONCE per slot either way. */
    bool  early_advanced;

    /* ---- JS8 frames for the free-text reassembler (J7) -------------------
     *
     * ⛔ RECORDED HERE RATHER THAN FED STRAIGHT IN, because the candidate loop
     * runs on TWO threads: the decode task and its core-0 worker, each with
     * its own decode_result_t (r_main / r_worker). js8_reasm_t is a single
     * shared state machine with no lock, so touching it from the loop would
     * be a data race on a structure the screen reads. Events are collected
     * per range and drained at the merge, which is single-threaded.
     *
     * Both data and non-data JS8 frames go in. The non-data ones carry the
     * callsign that names a later data run - a data frame has none - so
     * filtering them out here would make every free-text message anonymous. */
    struct {
        int              freq_hz;
        js8_frame_type_t type;
        char             call[FT8_CALL_MAX_LEN];   /* "" for a data frame */
        uint8_t          frame[JS8_FRAME_BYTES];
    } js8ev[FT8_JS8_MAX_EVENTS];
    int   n_js8ev;
    int   js8ev_dropped;

#if FT8_SUBTRACT_PASSES > 1
    /* Signals to remove before the next pass.
     *
     * ⛔ COLLECTED HERE AND USED AT THE MERGE, for the same reason js8ev[]
     * above is: the candidate loop runs on TWO threads with one
     * decode_result_t each, and the subtraction rewrites the slot audio.
     * Doing it inside the loop would have two threads writing one buffer
     * while a third reads it. The merge is single-threaded. */
    struct {
        uint8_t payload[FTX_LDPC_K_BYTES];
        float   f0_hz;
        int     start;          /* sample index, already lead-corrected */
    } sub[FT8_MAX_CANDIDATES];
    int   n_sub;
#endif
} decode_result_t;

/* ⛔⛔ WHAT A DECODE IS ALLOWED TO TOUCH, and it is a PARAMETER rather than
 * something each path hopes about.
 *
 * T132 decodes ONE alternate JS8 submode on a duty cycle as well as the one
 * the station is operating (js8_alt.h). decode_slot() calls
 * ft8_qso_advance(), runs the robot and can ARM A TRANSMISSION. An alternate
 * decode must reach none of that: the station is operating on the PRIMARY
 * submode, and a Fast decode advancing a Normal exchange would step the state
 * machine from a message our partner never sent and could key the radio
 * against the wrong state.
 *
 * `rx_only` is therefore an explicit refusal, not an absence. Under it a
 * decode may RECORD the frame (js8ev, for the chat store), SHOW it and LOG
 * it, and nothing else - no ft8_screen_record_decode (its rows are TAPPABLE,
 * and a tap is a pounce at a station we cannot hear on our own timing - the
 * same hazard the mid-slot protocol guard below already records), no early
 * advance, no pile-up, no spot, no robot, no reassembly.
 *
 * The two protocols are both carried because the staleness test needs both:
 * `expect_mon` is what the MONITOR was built for and `expect_mode` is what
 * the station was OPERATING when the job was queued. For a primary job the
 * two are equal and the guard behaves exactly as it did before this change. */
typedef struct {
    ftx_protocol_t expect_mon;    /* the monitor's own protocol              */
    ftx_protocol_t expect_mode;   /* the operating submode at queue time     */
    bool           rx_only;       /* alternate submode: record/show/log only */
    int            budget_ms;     /* wall-clock cap for the candidate loop   */
    int            max_iters;     /* LDPC iterations per candidate           */
} decode_ctx_t;

typedef struct {
    monitor_t              *mon;
    const decode_ctx_t     *dc;
    const ftx_candidate_t  *cands;
    int                     n_cand;
    float                   noise_db;
    int64_t                 slot_sec;
    int64_t                 t_start_us;   // shared budget anchor
    /* ⭐ SHARED WORK CURSOR - the candidates are pulled from here by BOTH
     * halves instead of being split evenly in advance. See the measurement at
     * decode_candidate_range(). */
    volatile int            next_cand;
    portMUX_TYPE            cand_lock;
    /* Shared duplicate table - both halves check it before publishing. */
    slot_dedup_t           *dedup;
    uint8_t                *cand_ok;      /* per-candidate "decoded", or NULL */
    int                     start_off_ms;
    int                     start;        // first candidate index
    int                     step;         // index stride (2 for the dual-core split)
    decode_result_t        *result;
} worker_job_t;

// Core-0 worker comms, ONE HEAP CONTEXT PER DECODE-TASK INSTANCE - deliberately
// NOT statics. These were three shared static handles, and Dennis WN4FLA's
// field crash (serial-captured 2026-08-03, "assert failed: xQueueGenericSend
// queue.c:936 (pxQueue)" in ft8_decode_worker_task) was two instances crossing
// them: ft8_task's teardown waits a bounded time for the decode task, whose own
// worker join can outlast it - ft8_task then declared itself dead, a new FT8
// session spawned, its decode task RECREATED the statics, and the OLD decode
// task's teardown deleted/NULLed the NEW instance's handles out from under its
// live worker. With the handles owned per-instance (worker gets its context as
// its task arg; decode_slot gets it as a parameter), overlapping instances
// cannot touch each other's comms. exited: worker gives it just before
// parks; the owning decode task JOINS on it, then reaps it and deletes the handles
// (and, on join timeout, deliberately LEAKS the context - a zombie worker may
// still hold it, and a small leak beats a crash).
typedef struct {
    QueueHandle_t     jobs;    // carries worker_job_t*
    SemaphoreHandle_t done;
    SemaphoreHandle_t exited;
} worker_ctx_t;

// True from ft8_decode_task entry until just before it parks. The
// ft8_task single-instance guard must cover the DECODE task too - ft8_task's
// bounded teardown wait can expire with the decode task still finishing, and
// spawning a new session in that window is what crossed the worker handles.
static volatile bool s_decode_task_alive = false;

// ---------------------------------------------------------------------------
// Boot-time gating helpers
// ---------------------------------------------------------------------------

static bool wait_for_sntp(uint32_t timeout_ms)
{
    int64_t t0 = esp_timer_get_time();
    while ((esp_timer_get_time() - t0) / 1000 < (int64_t)timeout_ms) {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        if (tv.tv_sec > EPOCH_SANE_MIN) {
            ESP_LOGI(TAG, "SNTP synced: tv_sec=%lld", (long long)tv.tv_sec);
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return false;
}

// No-WiFi (POTA) fallback: derive UTC from the QMX's onboard RTC
// (time-of-day only, "TM;") combined with the last date SNTP gave us
// (persisted to NVS). A stale date is harmless for FT8 slot alignment -
// 86400 s/day is an exact multiple of 15, so unix_sec % 15 is unaffected
// by a date that's off by whole days.
//
// Returns true if the CAT query itself succeeded (so ft8_task knows it has
// SOME working time source and can proceed) - NOT whether the clock was
// actually set from QMX. *out_applied (if non-NULL) reports that separately:
// time_sync_notify_qmx() silently skips the apply when SNTP is already
// authoritative, so the caller's status message must check this rather than
// assume "query succeeded" means "time came from QMX".
static bool set_time_from_qmx_rtc(bool *out_applied)
{
    int h, m, s;
    /* A QMX+ with a GPS answers GP; with the DATE, which removes the "stale
     * date" caveat above - and offline is exactly where that matters. It does
     * NOT give the time: GP's second boundary measures ~1 s late, so the clock
     * still comes from TM; below. See apply_qmx_gp() in time_sync.c. */
    time_sync_try_qmx_gp();
    if (cat_query_qmx_time(&h, &m, &s) != ESP_OK) return false;
    bool applied = time_sync_notify_qmx(h, m, s);
    if (out_applied) *out_applied = applied;
    return true;
}

// Blocks until the QMX CAT handshake completes. There is no timeout -
// the QMX may be powered on well after the Tab5 (e.g. persistent FT8
// mode restored at boot before the radio is switched on), so we just
// keep waiting and periodically update the status line so the user
// knows we're still looking.
//
// TWO EXCEPTIONS, and they are the same exception twice: FT8 Simulation Mode
// and a real audio source (the 3.5 mm jack) both run with NO RADIO AT ALL.
// Sim mode is below; line-in is inside the loop, with its own note.
//
// EXCEPTION: FT8 Simulation Mode needs no radio at all (phantom stations,
// ft8_tx.c's interlock never keys anything), yet this wait sat ahead of the
// entire slot loop - so with no QMX the sim could inject CQs (its own task)
// but an armed pounce/CQ TX never fired: the loop that fires it was parked
// right here showing "Waiting for QMX - check USB/power". Poll sim_mode_en
// INSIDE the loop (not just once) so enabling sim while already waiting
// unblocks immediately.
static void wait_for_cat_ready(void)
{
    int64_t t0 = esp_timer_get_time();
    int64_t last_update = t0;
    while (!cat_is_ready()) {
        qmx_settings_t s;
        settings_load_all(&s);
        if (s.sim_mode_en) {
            ESP_LOGI(TAG, "sim mode ON - not waiting for QMX (no radio needed)");
            return;
        }
        /* ⛔ AND THE SECOND CASE OF THE SAME THING: A REAL AUDIO SOURCE.
         *
         * line_in.h starts the jack INSTEAD of bsp_usb_host_start() and is
         * "mutually exclusive with the QMX, decided at boot". So on line-in
         * there is no USB host, no QMX, and cat_is_ready() can NEVER become
         * true - this loop was not waiting for something slow, it was waiting
         * for something that cannot happen, for ever, before the first slot.
         *
         * Tony tony1tf, GitHub #19, v1.17.1: audio in, spectrum on the glass,
         * WSPR decoding well off the same input, and FT8 never decoding a
         * thing at any LO placement. wspr_rx.c has no cat_is_ready() anywhere,
         * which is the whole of why WSPR worked and FT8 did not. He spent his
         * time moving the local oscillator; nothing had got as far as looking
         * at audio.
         *
         * The sim-mode escape above already made this argument - "needs no
         * radio at all, yet this wait sat ahead of the entire slot loop" -
         * and a real source is the same sentence with a different subject.
         *
         * ⚠ WHAT STILL NEEDS THE RADIO is handled below, not here: the QMX
         * RTC query fails without CAT and falls through to SNTP, and if there
         * is no time source at all the task parks and says so. Decoding is
         * what this gate was wrongly blocking. */
        if (rx_source_is_real(settings_get_rx_source())) {
            ESP_LOGI(TAG, "RX source is the audio jack - not waiting for a QMX "
                          "(there is none by design); FT8 runs off line-in");
            ft8_status_set("Line-in: decoding audio");
            return;
        }
        int64_t now = esp_timer_get_time();
        if ((now - last_update) / 1000 >= CAT_STATUS_UPDATE_MS) {
            ft8_status_set("Waiting for QMX - check USB/power");
            last_update = now;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ESP_LOGI(TAG, "CAT ready (QMX handshake complete)");
}

// Block until the next 15 s slot boundary strictly after after_sec.
// Returns that slot's UTC second. No fixed arrival window - we return
// the current slot if it's newer than after_sec, which handles the
// case where the previous capture ran a little long and we land
// 100+ ms into the new slot.
// Block until the next slot boundary strictly after `after_ms`, returning the
// boundary as a UTC millisecond value (multiple of period_ms). Millisecond
// resolution is required for FT4: its 7.5 s grid lands on half-seconds
// (..., 22500, 30000, 37500 ms), which a whole-second test can't represent.
static int64_t wait_for_slot_boundary_ms(int64_t after_ms, int period_ms)
{
    while (1) {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        int64_t now_ms = (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
        int64_t boundary = (now_ms / period_ms) * period_ms;
        if (boundary > after_ms) {
            return boundary;
        }

        /* ⭐ CLOSE A FINISHED QSO HERE, not a slot later.
         *
         * This wait is the one place the decode task is genuinely idle, and
         * it is where our own closing 73 lands: the burst ends about 12.6 s
         * into a 15 s slot, leaving ~2.4 s of nothing. Before this, the only
         * thing that ever noticed the exchange was over was ft8_qso_advance()
         * on the NEXT slot, so the machine stayed "busy" for a full extra
         * cycle and the operator could not start anybody else (Bruce N9JCV,
         * POTA, 2026-10-13).
         *
         * ⚠ ONLY WITH MARGIN. The wrap-up writes the ADIF record
         * synchronously - measured at 31-342 ms on the bench - and this loop's
         * whole job is to be punctual for the boundary. Polling it inside the
         * last second could make the slot itself late, which would cost a
         * key-down. 1200 ms is comfortably more than the worst measurement and
         * still fires the moment the burst finishes. */
        if ((boundary + period_ms) - now_ms > 1200) ft8_qso_poll_finish();

        vTaskDelay(1);  // ~10 ms at default tick rate
    }
}

// ---------------------------------------------------------------------------
// SNR estimation
// ---------------------------------------------------------------------------

// WSJT-X reports SNR referenced to a 2500 Hz noise bandwidth.
#define FT8_SNR_REF_BW_HZ      2500.0f
/* Empirical fudge factor - everything else here is derived from first
 * principles. The old comment invited a nudge "if a real WSJT-X comparison
 * ever becomes available". Read the dead end below before accepting one.
 *
 * ⛔ TRIED AND REVERTED 2026-10-10: +15 -> -7, on ONE comparison.
 *
 * A JS8Call 2.3.1 station and a Tab5 heard the same transmission from the
 * same QMX on the same dummy load, with only the USB cable moved between
 * them: JS8Call said -14 dB, we said +8. That looked like a clean 22 dB
 * error. It was not usable, for two reasons found afterwards:
 *
 * 1. ⛔ DIFFERENT AUDIO PATHS. JS8Call took the QMX's SOUND CARD; we take
 *    its USB IQ stream. Two interfaces, two gains. The radio and the path
 *    were identical; the levels were not, and 22 dB is well inside what that
 *    difference can account for. "Only the cable moved" is true of the
 *    antenna and false of the gain.
 *
 * 2. ⛔ IT BREAKS THE ORDINARY CASE. Off-air stations decoded in the same
 *    session read -5, -8, -10, -11, -13 dB with +15 - entirely plausible
 *    WSJT-X numbers. Subtracting 22 puts them at -27 to -35, where nothing
 *    decodes at all. One constant cannot be right at both ends, so the
 *    discrepancy is not an offset and must not be fixed with one.
 *
 * ⭐ THE TEST THAT WOULD SETTLE IT, and it needs no hardware: capture one
 * slot to a WAV and run the SAME samples through our harness and through a
 * reference decoder. Identical input removes the interface gain, which is
 * the variable that invalidated the comparison above.
 *
 * ⚠ A structural term worth folding in when someone does that: the signal
 * loop takes the MAX of 8 tone bins per block while the noise floor is the
 * MEAN over all bins. For noise alone the expected max of 8 iid bins is
 * H_8 = 2.718, i.e. +4.34 dB, so sig_db - noise_db does not tend to zero as
 * the signal vanishes - it tends to about +4.3. That bias is currently
 * inside this constant.
 */
#define FT8_SNR_CAL_OFFSET_DB  23.0f
/* ⭐ 23.0f, and this time it is a CURVE, not one reading.
 *
 * METHOD, because the number is only as good as it: 12 real 20 m FT8 slots
 * were recorded off the board with /api/slot.wav (the decoder's OWN 12 kHz
 * input), then the SAME samples were decoded by WSJT-X's jt9 and by this
 * estimator ported into a host harness (scratchpad/wfsweep). Same input, same
 * gain - which is exactly what the earlier sound-card-vs-USB comparison
 * failed to control, and why it gave the wrong sign.
 *
 *   packing      n    mean(ours-jt9)   trend
 *   2/240      145       -4.2 dB      -0.285 dB/dB
 *   2/200      154       -7.7 dB      -0.105 dB/dB
 *
 * With the waterfall window moved (WF_DB_BIAS 200) the error is very nearly a
 * CONSTANT -7.7 dB, so a constant is now the right instrument: 15 + 7.7 = 23.
 * At the stock packing it was not - the -0.285 dB/dB trend was the uint8
 * waterfall CLIPPING the strongest signals, and no offset can fix a slope.
 *
 * ⚠ What is left: a residual -0.105 dB/dB and sd 3.0 dB, so a very strong
 * signal still reads a few dB low. One band, one afternoon, 154 points.
 * Re-run scratchpad/snr_compare.py on a fresh corpus to check it.
 *
 * ⛔ THIS NUMBER IS TIED TO WF_DB_BIAS. Change the packing and this is wrong
 * again. */

// Mean noise power across the whole slot's waterfall, in dB. Signals occupy a
// small fraction of bins, so the mean tracks the noise floor closely.
//
// THIS IS THE EXPENSIVE PART: a powf() over the entire waterfall (tens of
// thousands of elements). It is identical for every message in the slot, so it
// is computed ONCE per slot and shared - NOT per message. Recomputing it per
// message was the root cause of the parity-skew bug: it made a busy slot's
// decode take ~400 ms × N_decodes (8-18 s for 20-46 decodes), overrunning the
// 15 s slot and corrupting the next capture so the decode list filled with one
// slot parity at a time and flipped/emptied. Hoisted out of the per-message
// path in v0.15.13; per-slot decode now stays at ~2-3 s regardless of how many
// messages decode.
static float ft8_estimate_noise_db(const monitor_t *mon)
{
    const ftx_waterfall_t *wf = &mon->wf;
    int total = wf->num_blocks * wf->block_stride;
    if (total <= 0) {
        return 0.0f;
    }
    double noise_pwr_sum = 0;
    for (int i = 0; i < total; ++i) {
        noise_pwr_sum += powf(10.0f, WF_ELEM_MAG(wf->mag[i]) / 10.0f);
    }
    return 10.0f * log10f((float)(noise_pwr_sum / total));
}

// Timing samples within this many ms of the median are treated as "in sync"
// and averaged; anything further out is a false sync / mis-decode outlier and
// is dropped. 60 ms is a bit under half an FT8 symbol period (160 ms), wide
// enough to cover normal propagation/clock jitter between genuine stations
// while still rejecting a sync hit that landed on the wrong symbol entirely.
#define FT8_TIMING_OUTLIER_MS 60.0f

// Auto-apply the per-slot robust timing average to the system clock instead
// of requiring the operator to open the time-sync modal and tap Apply. This
// is deliberately the population average of everyone currently decoded, not
// absolute UTC truth - which is the more useful target for actually working
// people: if the active stations you're trying to copy are collectively
// offset from true time by some amount, matching THEM gets you in sync with
// who you need to communicate with, where matching GPS/NTP exactly would not.
// SNTP still sets the whole-second/date baseline (rare resyncs, ~hourly); this
// nudges the sub-second placement every slot while FT8 is actively decoding,
// and naturally yields to a fresh SNTP/QMX sync whenever one of those fires.
//
// Two guards keep this from chasing noise on a quiet band: require at least
// FT8_AUTOSYNC_MIN_SAMPLES surviving the outlier rejection (more candidates =
// more confidence the average reflects the on-air population, not one or two
// marginal decodes), and skip corrections under FT8_AUTOSYNC_MIN_MS (not
// worth an RTC/NVS write for a correction smaller than the sync measurement's
// own noise floor).
#define FT8_AUTOSYNC_MIN_SAMPLES 3
#define FT8_AUTOSYNC_MIN_MS      15

// Loop-filter gain: apply only this fraction of each slot's raw measurement,
// not the full value. A single slot's robust mean is still a noisy estimator
// of the population's true offset (only a handful of candidates, each good to
// only tens of ms of sync precision) - field data showed the undamped version
// bouncing between roughly +200 and -300 ms slot to slot with no convergence,
// i.e. chasing measurement noise rather than tracking real drift. Applying a
// fraction each cycle averages that noise down over several slots (same idea
// as an NTP/PLL loop filter) while a genuine sustained offset still gets
// corrected, just over a few cycles instead of in one noisy jump.
#define FT8_AUTOSYNC_GAIN 0.3f

// (The former per-slot rate clamp FT8_AUTOSYNC_MAX_STEP_MS was removed 2026-07-18:
// it was a RATE cap, which never prevents reaching an offset - only slows the
// approach - and it fought legitimate convergence to the band consensus. Runaway
// protection is now a POSITION leash in time_sync (FT8_LEASH_MS), bounding the
// cumulative pull from the SNTP/GPS anchor instead of the per-slot step. NOTE:
// FT4's noisier raw (±800-950 ms field data) × the 0.3 gain still allows a
// ~250 ms single-slot step; that's within the 500 ms leash and self-corrects,
// but if FT4 ever looks jumpy on screen, the fix is a LOWER FT4 gain (more
// damping) - not a return to the arbitrary rate cap.)

// Robust average of per-candidate timing samples: sorts a (small) working
// copy, takes the median, then means only the samples within
// FT8_TIMING_OUTLIER_MS of it. A single false-decode outlier no longer
// swings the result - that was the cause of the "SS run-away" in the
// time-sync modal, since one bad sample would sit there (held until the next
// decode) looking like a wild jump.
static float robust_mean_timing_ms(float *vals, int n)
{
    for (int i = 1; i < n; i++) {
        float key = vals[i];
        int j = i - 1;
        while (j >= 0 && vals[j] > key) { vals[j + 1] = vals[j]; j--; }
        vals[j + 1] = key;
    }
    float median = (n % 2) ? vals[n / 2] : (vals[n / 2 - 1] + vals[n / 2]) * 0.5f;

    double sum = 0;
    int    cnt = 0;
    for (int i = 0; i < n; i++) {
        if (fabsf(vals[i] - median) <= FT8_TIMING_OUTLIER_MS) {
            sum += vals[i];
            cnt++;
        }
    }
    return cnt > 0 ? (float)(sum / cnt) : median;
}

// Estimate a message's SNR (dB, 2500 Hz reference bandwidth) given the slot's
// precomputed noise floor (see ft8_estimate_noise_db). Cheap: only the signal
// loop over 79 symbol blocks × 8 tone bins at the candidate's alignment.
static float ft8_estimate_snr_db(const monitor_t *mon, const ftx_candidate_t *cand,
                                 float noise_db)
{
    const ftx_waterfall_t *wf = &mon->wf;
    int total = wf->num_blocks * wf->block_stride;
    if (total <= 0) {
        return 0.0f;
    }

    int base = ((cand->time_sub * wf->freq_osr) + cand->freq_sub) * wf->num_bins + cand->freq_offset;
    double sig_pwr_sum = 0;
    int sig_n = 0;
    for (int block = 0; block < wf->num_blocks; ++block) {
        float max_mag = -120.0f;
        for (int tone = 0; tone < 8; ++tone) {
            int idx = base + tone * wf->num_bins + block * wf->block_stride;
            if (idx < 0 || idx >= total) {
                continue;
            }
            float m = WF_ELEM_MAG(wf->mag[idx]);
            if (m > max_mag) {
                max_mag = m;
            }
        }
        sig_pwr_sum += powf(10.0f, max_mag / 10.0f);
        sig_n++;
    }
    if (sig_n == 0) {
        return 0.0f;
    }
    float sig_db = 10.0f * log10f((float)(sig_pwr_sum / sig_n));

    float bin_bw_hz = 6.25f / wf->freq_osr;
    float bw_correction_db = 10.0f * log10f(FT8_SNR_REF_BW_HZ / bin_bw_hz);

    return (sig_db - noise_db) - bw_correction_db + FT8_SNR_CAL_OFFSET_DB;
}

// ---------------------------------------------------------------------------
// Decode pipeline - called only from ft8_decode_task (+ its core-0 helper)
// ---------------------------------------------------------------------------

/* Render a decoded message as the one line of text everything above here
 * speaks: the decode list, the filters, the pileup, worked-before, the ADIF
 * log and the whole QSO ladder.
 *
 * ⭐ THIS IS WHERE JS8 JOINS, and it joins here rather than inside the ladder
 * on purpose. ft8_qso.c decides an exchange from split_msg3()'s third field,
 * and none of its ~3900 lines are about a wire format. A JS8 frame rendered
 * into the same "<to> <from> <rest>" shape therefore drives all of it
 * unchanged. The mapping itself lives in js8_text.c, with a host harness.
 *
 * The offsets are FT8's field map for highlighting. Nothing reads them today
 * (both call sites write and discard), so the JS8 branch leaves them cleared
 * rather than inventing field positions - if a caller ever starts reading
 * them, an empty map is a visible gap, not a wrong one. */
/* Record one JS8 frame for the free-text reassembler. See the js8ev note in
 * decode_result_t for why this stores instead of feeding js8_reasm directly. */
static void js8ev_record(decode_result_t *out, int freq_hz,
                         js8_frame_type_t type, const char *call,
                         const uint8_t *payload)
{
    if (out->n_js8ev >= FT8_JS8_MAX_EVENTS) { out->js8ev_dropped++; return; }
    int k = out->n_js8ev++;
    out->js8ev[k].freq_hz = freq_hz;
    out->js8ev[k].type    = type;
    snprintf(out->js8ev[k].call, sizeof(out->js8ev[k].call), "%s", call ? call : "");
    memcpy(out->js8ev[k].frame, payload, JS8_FRAME_BYTES);
}

static bool decode_msg_to_text(const ftx_message_t *msg, ftx_protocol_t proto,
                               char *text, size_t text_len,
                               ftx_message_offsets_t *off)
{
    if (ftx_protocol_is_js8(proto)) {
        memset(off, 0, sizeof(*off));
        off->offsets[0] = -1;        // the terminator this struct documents
        /* js8_decode_candidate() leaves the 9-byte varicode frame in
         * msg->payload (10 bytes), so the frame is read straight out of it.
         *
         * Rendered into a full-width buffer first and then length-checked,
         * because FTX_MAX_MESSAGE_LENGTH (35) is FT8's limit and a JS8 line can
         * be longer: two 11-character calls plus a spelled-out command reaches
         * 37. Truncating it would put a DIFFERENT message on the screen and in
         * the log, so one that does not fit is dropped instead. */
        char full[JS8_TEXT_MAX];
        if (!js8_frame_to_text(msg->payload, full, sizeof(full))) return false;
        if (strlen(full) >= text_len) {
            ESP_LOGW(TAG, "JS8 decode too long for the row (%u): '%s'",
                     (unsigned)strlen(full), full);
            return false;
        }
        snprintf(text, text_len, "%s", full);
        return true;
    }
    return ftx_message_decode(msg, ft8_hash_if(), text, off) == FTX_MESSAGE_RC_OK;
}

// Decode candidates [start, n_cand) with the given stride, recording each
// successful decode and collecting its timing sample into *out. Reentrant: it
// reads only the (const) waterfall and writes to its own result struct plus the
// mutex-protected decode list, so the decode task and the core-0 helper run it
// concurrently against one shared monitor. The shared wall-clock budget
// (t_start_us) bounds the busiest slots; candidates are strongest-first so only
// the weakest tail is dropped.
/* The dial a spot is published at: the one the slot was CAPTURED on (see
 * ft8_slot_dial_latch() in ft8_task). Falls back to the current dial for a
 * slot older than the latch ring, which is what every spot did before. */
static uint32_t spot_dial(int64_t slot_sec)
{
    uint32_t hz = ft8_slot_dial(slot_sec);
    return hz ? hz : cat_get_frequency();
}

static void decode_candidate_range(monitor_t *mon, const decode_ctx_t *dc,
                                   const ftx_candidate_t *cands,
                                   int n_cand, int start, int step,
                                   float noise_db, int64_t slot_sec,
                                   int64_t t_start_us, int start_off_ms,
                                   bool may_early_advance,
                                   volatile int *cursor, portMUX_TYPE *cursor_lock,
                                   slot_dedup_t *dedup,
                                   uint8_t *cand_ok,
                                   decode_result_t *out)
{
    /* ⛔ EVERY COUNTER IN decode_result_t IS RESET HERE, and the list is not
     * optional. r_main is a STACK local in decode_slot and is never memset,
     * so a counter left out of this block starts as whatever was on the
     * stack. Adding js8ev[] without adding n_js8ev here crashed ft8_dec on
     * the first JS8 slot after boot (load access fault at 0x4c000000,
     * 2026-10-09): the merge loop read a garbage count and walked off the
     * array. Anything added to that struct is added here in the same edit. */
    out->early_advanced = false;
    out->n_decoded   = 0;
    out->n_osd       = 0;
    out->n_attempted = 0;
    out->n_dup       = 0;
    out->n_timing    = 0;
    out->n_js8ev     = 0;
    out->js8ev_dropped = 0;
#if FT8_SUBTRACT_PASSES > 1
    out->n_sub       = 0;      /* see the ⛔ above: every counter, every time */
#endif
    (void)start_off_ms;   // no longer added to the timing (backfill anchors the
                          // buffer to the boundary); kept for the future robust
                          // incomplete-backfill fix. See the timing calc below.
    /* ⛔ FROM THE CONTEXT, NOT FROM s_pool_proto. s_pool_proto names the
     * PRIMARY pool, and an alternate-submode job decodes a monitor that pool
     * never built - reading the iteration count off it would hand a JS8 Fast
     * decode whatever the primary happened to be. decode_slot's caller sets
     * it once, from the protocol this job actually carries. */
    int max_iters = dc->max_iters;
    /* Only the primary submode may advance the QSO machine - see decode_ctx_t.
     * Folded into the local so every use below is covered by one test rather
     * than by remembering to add `&& !rx_only` at each site. */
    if (dc->rx_only) may_early_advance = false;
    // Real decodes are suppressed from the shared decode list while sim mode
    // is on - otherwise a real QMX still attached and receiving keeps
    // re-populating the list with genuine stations moments after ft8_sim.c
    // clears it on entry, which read as "stations flickering back and forth
    // before finally fading" (they were real, still being decoded, and only
    // stopped once they aged out or the band moved on). Sim mode's whole
    // point is a view isolated from whatever is actually on the air right
    // now, same principle the TX interlock already applies and pskreporter.c
    // already applies to spot reporting - this closes the matching gap on
    // the RX/display side. Loaded once per call (both decode-task cores),
    // not per candidate - settings_load_all() is a cheap RAM-cached read.
    qmx_settings_t sim_qs;
    settings_load_all(&sim_qs);
    bool sim_suppresses_real = sim_qs.sim_mode_en;
    /* ⭐⭐ WORK-STEALING, NOT AN EVEN SPLIT - the even split was costing 8x.
     *
     * This used to be `for (i = start; i < n_cand; i += step)`: core 1 took the
     * even candidates, core 0 the odd ones, half each, decided before either
     * had run. That assumes the two cores are equally fast. On this board they
     * are nowhere close - core 0 also carries USB host, the hosted-WiFi SDIO
     * link and the display, and runs at 0.0% idle on a busy band.
     *
     * Measured on bench dev 2026-09-25 (FT4 sim, saturated):
     *
     *   slot 61: decode 11185 ms = search 476 + main 1356 + join  9351 (cand=132)
     *   slot 62: decode 14122 ms = search 295 + main 1680 + join 12146 (cand=140)
     *
     * Core 1 finished its half in ~1.4 s and then sat in the join for TEN
     * SECONDS waiting for core 0 to grind through an identical amount of work.
     * The decode was not dual-core in any useful sense; it ran at the speed of
     * the slower core and idled the faster one.
     *
     * ⛔ Raising the worker's priority is not the fix - it is already
     * tskIDLE_PRIORITY+2, ABOVE the core-1 decode task at +1. It is not losing
     * to its sibling, it is losing to USB and WiFi, and those are the two
     * subsystems that fail first when starved on this board.
     *
     * So stop deciding the split in advance. Both halves now pull the next
     * candidate from one shared cursor: whoever is free takes the next one. A
     * starved core 0 simply completes fewer, core 1 absorbs the rest, and the
     * slot finishes at the speed of the FASTER core plus one candidate.
     *
     * Candidates stay strongest-first, so the budget still drops only the
     * weakest tail - and it now does so far less often.
     *
     * The spinlock is held for an integer increment only, never across
     * ftx_decode_candidate(). `wctx` is NULL on the single-core fallback path,
     * where the plain strided walk is still correct and needs no locking. */
    for (;;) {
        int i;
        if (cursor) {
            portENTER_CRITICAL(cursor_lock);
            i = (*cursor)++;
            portEXIT_CRITICAL(cursor_lock);
        } else {
            i = start; start += step;      /* single-core fallback */
        }
        if (i >= n_cand) break;
        /* ⭐ ABANDON THE SLOT THE MOMENT WE ARE TEARING DOWN (#312).
         *
         * ft8_task clears s_ft8_running BEFORE it sends the stop sentinel, so
         * by the time a teardown is under way this loop is doing work whose
         * results nobody will ever see - the decode list is about to be torn
         * down with the pool.
         *
         * Finishing it anyway is what made the teardown overrun its bound:
         * measured 2026-09-01, ~19.2 s against 15 s, because the worker is
         * tskIDLE_PRIORITY+2 on core 0 and leaving FT8 puts taskLVGL (priority
         * 4) back on that core - `idle0 0.0%` at the moment of the fault. The
         * timeout then leaked the pool (see forget_capture_pool), and at
         * ~905 KB a time that is not something a station switching modes can
         * afford to pay repeatedly.
         *
         * ⛔ Deliberately NOT a priority raise, which was the obvious fix and
         * is worse here: the handle belongs to the decode task, which is
         * itself BLOCKED waiting on this worker at that moment, and reaching
         * it from ft8_task means republishing a handle across instances -
         * exactly the cross-instance sharing that caused Dennis WN4FLA's
         * crash and that worker_ctx_t exists to prevent.
         *
         * Costs the final slot's decodes on the way out, which is precisely
         * what the operator asked for by leaving. */
        if (!s_ft8_running) break;

        /* ⛔ THE OPERATOR CHANGED SUB-MODE WHILE THIS SLOT WAS IN FLIGHT.
         *
         * Abandon it. The audio in this monitor was captured under the old
         * protocol and is being decoded under it, so every row it would
         * publish describes a band the new engine cannot hear - and
         * ft8_op_mode_set() has ALREADY cleared the list by now, so these rows
         * land in a list the operator just watched empty.
         *
         * Measured on the bench 2026-10-08: tapping the JS8 preset at t=973.6 s
         * cleared the list, and the slot already running then published ~30 FT8
         * stations into it between 975.8 s and 978.3 s - the new pool was not
         * built until 979.3 s. On the glass that reads as JS8 decoding FT8
         * traffic. Worse than cosmetic: those rows are tappable, which is a
         * pounce at a station we cannot hear on this timing, exactly the hazard
         * ft8_op_mode_set()'s own clear comment says it exists to prevent.
         *
         * Breaking rather than skipping the publish, for two reasons: there is
         * no point spending core time on a result that is going to be dropped,
         * and reinit_pool_if_mode_changed() waits up to POOL_REBUILD_WAIT_MS
         * for this decode to drain before it may free the pool - so giving up
         * early makes the rebuild land sooner, not later.
         *
         * The timing samples go with it, deliberately: they describe a slot
         * measured on the old protocol's block size, and the auto-sync leash
         * has no business integrating those. */
        /* ⛔ TWO TESTS NOW, AND THE SECOND IS THE ONE THAT WAS ALWAYS MEANT.
         *
         * This was `mon->wf.protocol != proto_for_mode()`, which read "the
         * monitor is not the mode we are in" and was exactly right while every
         * monitor WAS the mode we are in. An alternate-submode monitor never
         * is - it is Fast while we operate Normal - so that spelling would
         * drop every alternate decode on its first candidate.
         *
         * The protection it exists for is STALENESS: a pool built for a
         * sub-mode the operator has since left. So keep it and say it
         * properly - the monitor must still be the one this job was queued
         * for, AND the operating sub-mode must not have moved under it. For a
         * primary job the two expectations are equal and this is the same test
         * as before. */
        if (mon->wf.protocol != dc->expect_mon ||
            proto_for_mode() != dc->expect_mode) {
            ESP_LOGW(TAG, "sub-mode changed mid-slot - dropping this %s slot's decodes "
                          "(%d attempted, %d decoded so far)",
                     ftx_protocol_label(mon->wf.protocol), out->n_attempted, out->n_decoded);
            out->n_decoded = 0;
            out->n_timing  = 0;
            break;
        }

        if ((int)((esp_timer_get_time() - t_start_us) / 1000) >= dc->budget_ms) {
            break;
        }
        out->n_attempted++;
        ftx_message_t msg;
        ftx_decode_status_t st;
        if (!ftx_decode_candidate(&mon->wf, &cands[i], max_iters, &msg, &st)) continue;
        /* Decoded (a duplicate included): the WSJT-X piece pass skips it.
         * Each index is pulled by exactly one half, so no lock. */
        if (cand_ok) cand_ok[i] = 1;
#if FT8_SUBTRACT_PASSES > 1
        /* Record what to remove before the next pass.
         *
         * ⭐ BEFORE THE DEDUP, DELIBERATELY, AND WORTH +4 GROUND-TRUTH
         * DECODES. A duplicate payload here means ONE transmission was found
         * at TWO candidate positions, each with its own (f0, start). The
         * signal is still fully present in the audio, and removing both
         * instances fits the residual better than removing one: measured
         * 2026-11-20 on the 22 reference WAVs, 280 -> 284 of 362, for nothing.
         * test/ft8_osd_proto_harness.c, -DSUB_SKIP_DUP is the old behaviour.
         *
         * ⛔ THIS IS NOT THE CASE THE OLD COMMENT HERE WARNED ABOUT. It read
         * "AFTER the dedup, so a signal already subtracted in an earlier pass
         * is not subtracted twice - taking out energy that is no longer there
         * digs a hole the next pass reads as noise." That hazard is real but
         * it is the CROSS-PASS duplicate, and it cannot arise at this site:
         * sub[] is collected from r_main/r_worker only, which is pass 1, and
         * only pass 1's decodes are ever subtracted (r_sub.n_sub is zeroed and
         * never read). There is no earlier pass to have removed anything.
         *
         * Measured separately rather than argued: at three passes, where the
         * cross-pass case does exist, gating it changes `removed` 837 -> 809
         * and the ground-truth hits NOT AT ALL, 284 either way. So the whole
         * +4 is the within-pass case. If a third pass is ever added, restore a
         * cross-pass guard here - not a blanket dedup.
         *
         * SETTLED 2026-11-21: KEEP IT. The first on-air look (2026-11-20, two
         * boots in matched activity bins, 6.5 -> 4.1 % and 7.7 -> 6.6 %) said
         * it was worse. A matched run then settled that: ONE receiver, 40 m,
         * both behaviours in ONE build alternated in pairs of slots
         * (-DFT8_SUB_DUP_AB), 497 slots:
         *
         *   arm                       slots  extra / first-pass
         *   A  every instance (this)   250   81 / 1379  5.9 %
         *   B  first instance only     248   89 / 1401  6.4 %
         *
         * B - A = +0.49 points, permutation p = 0.62: NO difference on air.
         * The same run left going all night, 2157 slots: A 7.2 %, B 6.7 %,
         * B - A = -0.52 points, p = 0.23 - the sign flipped, still noise.
         * The two-boot bins were band variance. The host corpus, which scores
         * against GROUND TRUTH, decides: A 285, B 282 of 362 with OSD-0 on
         * (tools/ft8_pair_ab.py). The -DFT8_SUB_DUP_AB switch below stays for
         * the next time this is questioned. */
        if (out->n_sub < FT8_MAX_CANDIDATES) {
            int k = out->n_sub++;
            memcpy(out->sub[k].payload, msg.payload, FTX_LDPC_K_BYTES);
            out->sub[k].f0_hz = (mon->min_bin + cands[i].freq_offset
                                 + (float)cands[i].freq_sub / mon->wf.freq_osr)
                                / mon->symbol_period;
            float t_sec = (cands[i].time_offset
                           + (float)cands[i].time_sub / mon->wf.time_osr)
                          * mon->symbol_period;
            out->sub[k].start = ft8_subtract_start_sample(t_sec, SR_HZ);
        }
#endif
        /* ⭐ ONE TRANSMISSION, ONE DECODE - see slot_dedup_t for the
         * measurement. Checked HERE, before decode_msg_to_text(), so a
         * duplicate costs nothing beyond the LDPC that already ran, and so
         * BOTH branches below are covered: the rendered one and the JS8
         * data-frame one that feeds the reassembler.
         *
         * ⛔ The subtract collection above runs BEFORE this on purpose and
         * must stay there - see its own comment. Everything from here down is
         * about what reaches the SCREEN, where one transmission is still one
         * row. */
        if (dedup && slot_dedup_seen(dedup, msg.payload)) {
            out->n_dup++;
            continue;
        }
        /* ⛔ FT8_TEXT_MAX_LEN (40), NOT FTX_MAX_MESSAGE_LENGTH (35).
         * 35 is FT8's own ceiling and it SILENTLY DROPPED long JS8 lines:
         * decode_msg_to_text() refuses rather than truncate (truncating puts a
         * different message on the screen), so a Directed frame between two
         * 11-character compound calls, and J9's longest Compound line
         * "<....> PJ4/K1ABC/P HEARTBEAT SNR +31" at 36, never reached the
         * list at all. 40 is what ft8_screen.c's row already stores, so this
         * widens nothing downstream - it stops throwing away what fits. */
        char text[FT8_TEXT_MAX_LEN];
        ftx_message_offsets_t off;
        /* ONE call, deliberately: decode_msg_to_text() runs the message
         * unpackers, and calling it twice to get at both branches would pay
         * that twice per candidate inside a loop that already has a
         * FT8_DECODE_BUDGET_MS ceiling. */
        bool rendered = decode_msg_to_text(&msg, mon->wf.protocol, text,
                                           sizeof(text), &off);
        if (!rendered && ftx_protocol_is_js8(mon->wf.protocol) &&
            js8_frame_is_data(js8_frame_type(msg.payload))) {
            /* ⭐ A JS8 DATA FRAME LANDS HERE, and until now that was the end
             * of it: the frame passed CRC-12, carried somebody's free text,
             * and was discarded without trace. js8_text.c returns false for
             * it deliberately - one frame is a fragment, not a message - so
             * it goes to js8_reasm.c, which joins the fragments and decodes
             * them (js8_jsc.c). */
            int dfreq = (int)lroundf((mon->min_bin + cands[i].freq_offset) /
                                     mon->symbol_period);
            js8ev_record(out, dfreq, js8_frame_type(msg.payload), NULL,
                         msg.payload);
        }
        if (rendered) {
            out->n_decoded++;
            if (st.osd) out->n_osd++;
            // SR=12000. block_size/subblock_size come from mon itself rather than
            // being hardcoded to FT8's 1920/960 - FT4 uses 576/288, and using the
            // FT8 constants for FT4 candidates silently produced a ~3.3x-too-large
            // (and wrongly-scaled) timing offset.
            //
            // NOTE (2026-07-18): this candidate position is ALREADY relative to
            // the UTC slot boundary, because dsp_ft8_capture_begin() backfills
            // the boundary->arm gap from the pre-ring so buffer[0] == the
            // boundary (the v0.20.0 boundary-anchoring change). It must therefore
            // NOT be re-anchored with start_off_ms. It used to add start_off_ms -
            // correct in the OLD no-backfill design where buffer[0] == arm time
            // (a boundary-synced station then decoded at -start_off_ms, and the
            // two cancelled to 0). With backfill that add became a DOUBLE-COUNT:
            // since start_off_ms is always >= 0 (capture never arms before the
            // boundary), every measurement gained a persistent + bias (mean
            // ~+49 ms in field data) that the auto-sync integrated straight to
            // the +500 ms leash - holding the clock, and our absolute TX timing,
            // that far off true. Removing the term: on-air data shows the real
            // per-slot boundary offset (timing - off) already averages ~0, i.e.
            // the band is well synced, so the raw candidate position IS the
            // correct measurement. (Edge case left unhandled: an incomplete
            // backfill on a badly stalled slot with huge start_off_ms - rare, and
            // those slots decode poorly anyway.)
            // This candidate's boundary-relative slot timing (ms). Feeds both
            // the slot's robust-mean auto-sync AND the per-station DT recorded
            // below (for the DT-follow-partner feature - ft8_qso).
            float cand_dt_ms = (cands[i].time_offset * mon->block_size +
                                cands[i].time_sub * mon->subblock_size) / 12.0f;
            if (out->n_timing < FT8_MAX_CANDIDATES) {
                /* FNV-1a over the sender callsign, stored beside the sample so
                 * the merge can count distinct stations. A hash, not the string:
                 * this array is per-decode-result and lives on the decode
                 * stack's budget - 140 x 4 bytes, not 140 x 14. Collisions cost
                 * an under-count of stations, which only blanks a DT column
                 * that was about to be shown; nothing acts on it. */
                char tcall[FT8_CALL_MAX_LEN];
                uint32_t h = 2166136261u;
                if (ft8_screen_extract_call(text, tcall, sizeof(tcall))) {
                    for (const char *c = tcall; *c; c++) {
                        h ^= (uint32_t)(unsigned char)*c;
                        h *= 16777619u;
                    }
                }
                out->tcall[out->n_timing]  = h;
                out->timing[out->n_timing++] = cand_dt_ms;
            }
            int snr_db = (int)lroundf(ft8_estimate_snr_db(mon, &cands[i], noise_db));
            // cands[i].freq_offset is a coarse FFT bin index RELATIVE TO mon->min_bin
            // (6.25 Hz/bin - FT8 tone spacing), not an absolute audio Hz value. Every
            // downstream consumer of ft8_call_t.last_freq (CQ clear-tone scan, TX
            // clash detection, and the reply tone itself via
            // ft8_tx_build_request's target_audio_freq_hz) treats it as Hz, so it
            // must be converted here - same formula ft8_lib's own demo uses
            // (decode_ft8.c: freq_hz = (min_bin + freq_offset + freq_sub/freq_osr) /
            // symbol_period). Omitting this put every recorded/replied tone off by
            // mon->min_bin*6.25 (200 Hz) plus a ~6.25x scale error.
            int freq_hz = (int)lroundf((mon->min_bin + cands[i].freq_offset) / mon->symbol_period);
            /* A JS8 frame that DID render carries the callsign that will name
             * a later data run on this offset. ft8_screen_extract_call gives
             * the sender for both shapes the renderer emits ("HB <call> ..."
             * and "<to> <from> <rest>"). */
            if (ftx_protocol_is_js8(mon->wf.protocol)) {
                char jcall[FT8_CALL_MAX_LEN];
                if (!ft8_screen_extract_call(text, jcall, sizeof(jcall))) jcall[0] = 0;
                js8ev_record(out, freq_hz, js8_frame_type(msg.payload),
                             jcall, msg.payload);
            }
            ESP_LOGI(TAG, "decoded: '%s' (score=%d freq=%dHz snr=%d dt=%d)",
                     text, cands[i].score, freq_hz, snr_db, (int)lroundf(cand_dt_ms));
            /* ⛔ NOT THE STATIONS LIST, under rx_only. Its rows are TAPPABLE
             * and a tap is a pounce - at a station heard on a sub-mode we do
             * not transmit on, which cannot answer and cannot be worked. That
             * is the same hazard the mid-slot guard above names in its own
             * comment; this is the other door into it. The frame is still
             * recorded (js8ev_record, above) and still reaches the JS8
             * conversation pane, marked with the sub-mode that heard it. */
            if (!sim_suppresses_real && !dc->rx_only) {
                ft8_screen_record_decode(text, cands[i].score, snr_db, freq_hz, slot_sec,
                                         (int)lroundf(cand_dt_ms));

                /* ⭐ ADVANCE THE QSO THE MOMENT OUR PARTNER'S MESSAGE ARRIVES,
                 * not after all 140 candidates (Gyula HA3HZ, 2026-09-08: "the
                 * acknowledgement response does not go immediately, but 15
                 * seconds later").
                 *
                 * The arithmetic that makes this necessary: an FT8 burst is
                 * 12 640 ms inside a 15 000 ms slot, so the whole reply window
                 * is 2 260 ms and the hold-for-decode backstop sits at 1 960 ms
                 * (ft8_slot_gate.c derives both). ft8_qso_advance() used to run
                 * only after the ENTIRE candidate list, and on a saturated band
                 * that is 4-6 s. His log shows it exactly: the report he needed
                 * was decoded at +81 ms, first in the list; the backstop fired
                 * at +1972 ms and sent the previous message; the advance landed
                 * at +3087 ms. Every exchange step then cost an extra 30 s
                 * cycle, and his partners re-sent their reports two and three
                 * times.
                 *
                 * ⛔ NOT A REGRESSION, and it must not be described as one: the
                 * ordering has always been this way. What changed is the band -
                 * his median decode is 64 ms and his p90 is 4762 ms, so on a
                 * quiet band the advance wins the race and on a busy one it
                 * never can.
                 *
                 * EXACTLY ONCE per slot: the flag makes the end-of-slot call
                 * skip. Running advance() twice would re-scan the same message
                 * and could step the state machine twice.
                 *
                 * ⛔ THE COST WAS STATED HERE AND THE REASONING WAS WRONG.
                 * advance() also captures the pile-up and scans for CQ callers,
                 * and running early shows it a PARTIAL decode table. This said
                 * that was acceptable because the gate ft8_qso_msg_is_for_us()
                 * means "only when a QSO is already running, which is exactly
                 * when the pileup matters least".
                 *
                 * That predicate returns true for every state except IDLE,
                 * DONE and TIMEOUT - and FT8_QSO_CQ is none of those. A CQ run
                 * is "busy". So it fired precisely while a pile-up was
                 * forming, which is when the pile-up matters MOST. Randy
                 * N4OPI's 2026-10-16 log: 4 of 4 slots with more than one
                 * station calling him lost every caller decoded after the
                 * first, one of them 10 dB stronger than the one that won.
                 *
                 * Fixed by looking AGAIN at the end of the slot rather than by
                 * weakening this gate - ft8_qso_slot_late_look() below. The
                 * early advance keeps its reply latency; it no longer also
                 * spends the slot's only look at the band. */
                if (may_early_advance && !out->early_advanced &&
                    ft8_hop_slot_on_current_band(slot_sec) &&
                    ft8_qso_msg_is_for_us(text)) {
                    out->early_advanced = true;
                    ESP_LOGI(TAG, "early advance: '%s' is for us - advancing now "
                                  "instead of after all %d candidates", text, n_cand);
                    ft8_qso_advance(slot_sec);
                }
            }
            // PSK Reporter spot (REAL decodes only - this path never runs on
            // simulator injections, which bypass the audio pipeline entirely;
            // pskreporter.c additionally refuses spots while sim mode is on).
            /* ⛔ NO SPOT FROM AN ALTERNATE SUB-MODE. PSK Reporter is an
             * outward-facing publication and Fast, Turbo and Slow have never
             * been exchanged with a real JS8Call station - only our own
             * encoder and decoder agree. Publishing spots from a decoder
             * nothing has confirmed puts our mistakes into somebody else's
             * database, where they cannot be withdrawn. When the alternate
             * path has been proven on air this is the line to revisit. */
            /* ft8_screen_slot_is_current(): a slot captured before a band
             * change must not be spotted at the NEW dial (see ft8_screen.c). */
            if (!dc->rx_only && ft8_screen_slot_is_current(slot_sec)) {
                char sp_call[16], sp_grid[8];
                if (ft8_screen_extract_call(text, sp_call, sizeof(sp_call))) {
                    ft8_screen_extract_grid(text, sp_grid, sizeof(sp_grid));
                    pskreporter_spot(sp_call, sp_grid,
                                     spot_dial(slot_sec) + (uint32_t)freq_hz, snr_db,
                                     ftx_protocol_name((ftx_protocol_t)s_pool_proto),
                                     slot_sec);
                }
            }
        }
    }
}

// Persistent core-0 decode helper: waits for one sub-range job, decodes it,
// signals completion. Only one job is ever in flight (the decode task blocks on
// ctx->done before issuing the next).
/* ---------------------------------------------------------------------------
 * Reaping a WithCaps task (#279)
 *
 * Every task in this file is created with xTaskCreatePinnedToCoreWithCaps() so
 * its 32-64 KB stack comes from PSRAM. Such a task MUST be freed with
 * vTaskDeleteWithCaps(); a plain vTaskDelete() leaves the stack and TCB
 * allocated for ever, which IDF says outright in idf_additions.c: "the idle
 * task will not free the task TCB and stack memories we created statically
 * during xTaskCreateWithCaps() ... Therefore, it will leak memory."
 *
 * That was measured here, not inferred: three Panadapter/WSPR round trips took
 * PSRAM 15153 -> 14946 -> 14540 -> 14498 KB, about 218 KB per FT8 exit - the
 * 160 KB of stacks plus the shared FFT scratch. Roughly 70 mode toggles would
 * exhaust free PSRAM, and the symptom would be FT8 quietly refusing to start.
 *
 * ⛔ THE OBVIOUS FIX IS WORSE THAN THE BUG. Calling vTaskDeleteWithCaps(NULL)
 * on yourself makes IDF spawn a temporary cleanup task to do the freeing, from
 * INTERNAL RAM, and abort() if it cannot get it. A task-create failure from
 * internal RAM is not hypothetical on this board - it is what we had just
 * finished watching happen 390 times - and an abort() is a warm reset, which
 * with the radio attached is the documented #74 QMX wedge. That trades a slow
 * leak for a reboot that kills the operator's radio.
 *
 * So a finished task PARKS itself and registers its handle here, and an owner
 * reaps it from an ordinary context. vTaskDeleteWithCaps() called on ANOTHER
 * task suspends the target, spins until it is provably not eRunning, deletes
 * it and frees the buffers - no temporary task, no abort, nothing to fail.
 * ------------------------------------------------------------------------- */
#define REAP_MAX 4
static TaskHandle_t  s_reap[REAP_MAX];
static portMUX_TYPE  s_reap_lock = portMUX_INITIALIZER_UNLOCKED;

/* Register, then stop. Registering first is deliberate: if we are preempted
 * between the two, an owner may reap us here rather than after the suspend -
 * which is equally safe, because vTaskDeleteWithCaps waits for us to stop
 * running and we hold nothing at this point. */
static void task_park_and_reap(void)
{
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    portENTER_CRITICAL(&s_reap_lock);
    for (int i = 0; i < REAP_MAX; i++) {
        if (!s_reap[i]) { s_reap[i] = me; me = NULL; break; }
    }
    portEXIT_CRITICAL(&s_reap_lock);
    /* Full list: fall back to the old behaviour rather than run on. A leak is
     * survivable; returning from a task function is not. */
    if (me) vTaskDelete(NULL);

    vTaskSuspend(NULL);
    for (;;) vTaskDelay(portMAX_DELAY);   /* never return, even if resumed */
}

static void reap_pending_tasks(void);   /* fwd - public wrapper sits right above it */

/* ⭐ Steffen, 2026-11-04: switching FT8 -> WSPR left FT8's own parked decode-
 * worker(s) un-reaped - this file's reap_pending_tasks() was only ever called
 * from FT8's OWN teardown/respawn sites, never from another mode's startup,
 * the same gap #279 already fixed once for psram_task.c's generic tasks (see
 * wspr_rx.c's own psram_task_reap() call). Measured on bench1: PSRAM free
 * stepped 10.7 MB -> ~2.3-2.9 MB within the boot that ran an FT8 sim session,
 * and WSPR's candidate search (needs ~2.3 MB) then failed every single cycle
 * ("NO MEMORY for the candidate search") - a silent, total, no-? wedge,
 * indistinguishable from T152/T150's PSRAM-pressure class but with a known,
 * one-shot cause this time: a mode switch, not an hours-long soak.
 *
 * Safe for the same reason WSPR's own reap is safe (see its comment): FT8's
 * stop path already joins its decode worker via xTaskNotifyWait() before the
 * screen-switch handler moves on to start the next mode, so by the time
 * wspr_rx_start() runs, any FT8 worker from the visit just left is provably
 * parked, not merely assumed to be. */
void ft8_test_reap_parked_tasks(void)
{
    reap_pending_tasks();
}

/* Safe from any ordinary task context. Never call this from a parked task. */
static void reap_pending_tasks(void)
{
    for (;;) {
        TaskHandle_t h = NULL;
        portENTER_CRITICAL(&s_reap_lock);
        for (int i = 0; i < REAP_MAX; i++) {
            if (s_reap[i]) { h = s_reap[i]; s_reap[i] = NULL; break; }
        }
        portEXIT_CRITICAL(&s_reap_lock);
        if (!h) break;
        /* Outside the critical section - this suspends, spins and frees. */
        size_t before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        vTaskDeleteWithCaps(h);
        /* SAID OUT LOUD on purpose. A silent leak fix is indistinguishable
         * from no fix at all - the trap #189 records for the two USB patches -
         * and the number is the whole claim being made here. */
        ESP_LOGI(TAG, "reaped a parked task: PSRAM %u -> %u KB (+%u KB)",
                 (unsigned)(before / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                 (unsigned)((heap_caps_get_free_size(MALLOC_CAP_SPIRAM) - before) / 1024));
    }
}

static void ft8_decode_worker_task(void *arg)
{
    // Comms context owned by OUR decode-task instance (task arg, never a
    // static) - see worker_ctx_t for the cross-instance crash this prevents.
    worker_ctx_t *ctx = (worker_ctx_t *)arg;
    ESP_LOGI(TAG, "decode worker ready (core %d)", xPortGetCoreID());
    while (true) {
        worker_job_t *job = NULL;
        if (xQueueReceive(ctx->jobs, &job, portMAX_DELAY) != pdTRUE) continue;
        if (!job) break;   // termination sentinel
        /* ⭐ true, as of 2026-09-24. This was false, with the note that the
           worker is a different task from the one that has always called
           ft8_qso_advance() - a fair objection, but the cost was not "almost
           nothing". Candidates are split even/odd, so whether a station
           calling us was answered in its own slot or a full cycle (30 s)
           later came down to which half decoded them. Gyula HA3HZ measured the
           result from the operator's side: "it responds rather sluggishly ...
           the unit ignores it and continues sending CQ".

           ft8_qso_advance() now serialises its callers on its own mutex and
           refuses a second advance for the same slot, so both halves may race
           for it and exactly one wins. See its comment. */
        decode_candidate_range(job->mon, job->dc, job->cands, job->n_cand, job->start, job->step,
                               job->noise_db, job->slot_sec, job->t_start_us,
                               job->start_off_ms, true,
                               &job->next_cand, &job->cand_lock,
                               job->dedup, job->cand_ok, job->result);
        xSemaphoreGive(ctx->done);
    }
    /* MEASURE IT, so the 65536 above stops being a judgement call. This task
     * calls ft8_qso_advance(), which is what overflowed the old 32768. */
    ESP_LOGW(TAG, "decode worker exiting - stack high-water: %u bytes still free",
             (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)));
    // Signal the join BEFORE self-deleting: after this the worker touches
    // nothing shared (context/job), so the decode task can safely free them
    // once it sees this.
    xSemaphoreGive(ctx->exited);
    task_park_and_reap();
}

#ifdef FT8_DECODER_WSJTX
#if FT8_SUBTRACT_PASSES < 2
#error "FT8_DECODER_WSJTX runs where the subtract pass runs: it needs FT8_SUBTRACT_PASSES >= 2"
#endif
/* ---- WS 3.2.1's decoder (main/ft8_wsjtx.c) in place of ft8_lib ---------
 *
 * The port decodes the slot AUDIO, not the streamed waterfall, so it runs
 * where the subtract pass runs: after the join, single-threaded, on
 * s_sub_audio. ft8_lib's candidate list is emptied for such a slot, so the
 * two decoders never both publish.
 *
 * Every decode takes the same road as one from decode_candidate_range():
 * the screen row, the DT sample, the early QSO advance and the PSK Reporter
 * spot - each under the same guards (sim mode, rx_only).
 *
 * The audio goes in normalised exactly as slotcap_take() writes the corpus
 * (slot peak -> int16 full scale). That is the input on which the port was
 * proved identical to jt9 (tools/wsjtx_port/compare.py), and ft8b's
 * false-decode screen depends on the absolute level. */
typedef struct {
    decode_result_t       *out;
    bool                   rx_only;
    int64_t                slot_sec;
    bool                   may_early_advance;
    bool                   sim_suppresses_real;
} wsx_sink_t;

static void wsx_on_decode(void *vctx, float sync, int snr, float dt, float freq,
                          const char *msg, int nap, float qual)
{
    (void)qual;
    wsx_sink_t *k = (wsx_sink_t *)vctx;
    decode_result_t *out = k->out;
    char text[FT8_TEXT_MAX_LEN];
    snprintf(text, sizeof text, "%s", msg);
    out->n_decoded++;
    out->n_attempted++;
    /* jt9's DT is relative to the nominal 0.5 s start, the same quantity the
     * ft8_lib path feeds the auto-sync (it averages ~0 on a synced band). */
    float dt_ms = dt * 1000.0f;
    if (out->n_timing < FT8_MAX_CANDIDATES) {
        char tcall[FT8_CALL_MAX_LEN];
        uint32_t h = 2166136261u;
        if (ft8_screen_extract_call(text, tcall, sizeof(tcall)))
            for (const char *c = tcall; *c; c++) { h ^= (uint32_t)(unsigned char)*c; h *= 16777619u; }
        out->tcall[out->n_timing]  = h;
        out->timing[out->n_timing++] = dt_ms;
    }
    int freq_hz = (int)lroundf(freq);
    /* at= ms into the 15 s period on the wall clock: 13000 is 2 s BEFORE
     * the boundary, 16000 is 1 s after it (period + into next). It is what
     * decides whether a reply can still go out in the next slot. */
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int64_t now_ms = (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
    int at_ms = (int)(now_ms - k->slot_sec * 1000);
    ESP_LOGI(TAG, "decoded: '%s' (wsjtx sync=%.1f freq=%dHz snr=%d dt=%d at=%d%s)",
             text, sync, freq_hz, snr, (int)lroundf(dt_ms), at_ms, nap ? " AP" : "");
    if (!k->sim_suppresses_real && !k->rx_only) {
        ft8_screen_record_decode(text, (int)lroundf(sync), snr, freq_hz, k->slot_sec,
                                 (int)lroundf(dt_ms));
        if (k->may_early_advance && !out->early_advanced &&
            ft8_hop_slot_on_current_band(k->slot_sec) && ft8_qso_msg_is_for_us(text)) {
            out->early_advanced = true;
            ESP_LOGI(TAG, "early advance: '%s' is for us - advancing now", text);
            ft8_qso_advance(k->slot_sec);
        }
    }
    if (!k->rx_only && ft8_screen_slot_is_current(k->slot_sec)) {   /* old band: no spot */
        char sp_call[16], sp_grid[8];
        if (ft8_screen_extract_call(text, sp_call, sizeof(sp_call))) {
            ft8_screen_extract_grid(text, sp_grid, sizeof(sp_grid));
            pskreporter_spot(sp_call, sp_grid, spot_dial(k->slot_sec) + (uint32_t)freq_hz, snr,
                             ftx_protocol_name((ftx_protocol_t)s_pool_proto), k->slot_sec);
        }
    }
}

static void wsx_result_reset(decode_result_t *out)
{
    out->early_advanced = false;
    out->n_decoded = out->n_osd = out->n_attempted = out->n_dup = 0;
    out->n_timing = out->n_js8ev = out->js8ev_dropped = 0;
    out->n_sub = 0;
}

static void wsx_params_now(wsx_params_t *p, bool *sim_mode, int64_t slot_sec)
{
    qmx_settings_t qs;
    settings_load_all(&qs);
    *sim_mode = qs.sim_mode_en;
    wsx_default_params(p);
    /* WSJT-X's AP passes use the operator's own call; no call = no MyCall AP,
     * exactly as ft8apset does with a blank mycall. */
    char me[16] = {0};
    settings_get_my_callsign(me, sizeof(me));
    snprintf(p->mycall, sizeof p->mycall, "%s", me);
    /* WSJT-X's DX Call / DX Grid / Rx Freq, from the QSO state. a8 (list
     * decoding of the partner's next message at the RX frequency) runs only
     * with a DX call AND a 4-char grid, as in WSJT-X; idle, both are empty.
     * Rx Freq: the partner's tone when the exchange knows it, else our own
     * TX tone, else 1500 (jt9's default). nftx = our TX tone. */
    p->hiscall[0] = 0;
    p->hisgrid[0] = 0;
    char partner[16] = {0};
    if (ft8_qso_is_busy(partner, sizeof partner) && partner[0]) {
        snprintf(p->hiscall, sizeof p->hiscall, "%s", partner);
        ft8_call_t c;
        if (ft8_screen_find_call(partner, &c) && strlen(c.last_grid) >= 4)
            snprintf(p->hisgrid, sizeof p->hisgrid, "%.4s", c.last_grid);
    }
    int rx_hz = 0, tx_hz = ft8_qso_get_tx_tone_hz();
    if (!ft8_qso_get_priority_freq(&rx_hz) || rx_hz <= 0) rx_hz = tx_hz > 0 ? tx_hz : 1500;
    p->nfqso = rx_hz;
    p->nftx = tx_hz;
    /* WSJT-X's nQSOProgress is the message we last sent: it picks the AP
     * types ft8b tries (naptypes). 0 CQ/idle, 1 grid (Tx1), 2 report (Tx2),
     * 3 R+report (Tx3), 4 RRR/RR73 (Tx4), 5 73 (Tx5). */
    {
        char ex[16] = {0};
        ft8_qso_get_cur_extra(ex, sizeof ex);
        int q = 0;
        if (p->hiscall[0] && ex[0]) {
            if (!strcmp(ex, "RRR") || !strcmp(ex, "RR73")) q = 4;
            else if (!strcmp(ex, "73")) q = 5;
            else if (ex[0] == 'R' && (ex[1] == '+' || ex[1] == '-')) q = 3;
            else if (ex[0] == '+' || ex[0] == '-') q = 2;
            else if (strlen(ex) >= 4) q = 1;                /* a grid */
        }
        p->nqso_progress = q;
    }
    p->hash_if = ft8_hash_if();
    /* a7 keeps one table per even/odd sequence, picked by (nutc/5)%2. jt9
     * takes nutc from the WAV name, which for the slot corpus is the UTC
     * second's last 6 digits - so the same here, and the two agree. */
    p->nutc = (int)(slot_sec % 1000000);
}

/* ---- the early call (41), run from the CAPTURE loop ----------------------
 *
 * WSJT-X decodes at 11.8 s into the slot (nzhsym 41) while audio is still
 * arriving, and that call finds ~90 % of a slot's decodes (measured on the
 * corpus, 2026-11-21: 20-26 of 21-30). Run at the slot's end instead, as the
 * first version did, those surface ~2 s later and the weak tail from call 50
 * lands past the reply backstop.
 *
 * State shared with the decode task: s_wsx_pcm, s_wsx_gain, s_wsx_early and
 * s_wsx_early_slot. The capture task writes them at ~11.8 s; the decode task
 * reads them only for a job queued AFTER this capture finished, so the two
 * never overlap. A slot whose early call did not run (capture cut before
 * 11.8 s, a late arm) takes the full three calls in wsx_run_slot.
 *
 * ⚠ GAIN. The corpus is normalised on the WHOLE slot's peak; here only the
 * first 11.8 s exist. The gain is fixed from that part with 6 dB of headroom
 * and later samples clip only if they are 2x louder. The decode itself is
 * level-invariant - ft8b's SNR screen is a ratio of two powers of the same
 * data - so only int16 rounding differs from the corpus. */
static int16_t        *s_wsx_pcm = NULL;          /* PSRAM, WSX_NMAX int16 */
static float           s_wsx_gain = 0.0f;
static decode_result_t s_wsx_early;               /* PSRAM-sized: ~2 KB */
static int64_t         s_wsx_early_slot = -1;

static bool wsx_pcm_alloc(void)
{
    if (!s_wsx_pcm)
        s_wsx_pcm = heap_caps_malloc(WSX_NMAX * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_wsx_pcm) ESP_LOGE(TAG, "wsjtx: no PSRAM for the slot copy");
    return s_wsx_pcm != NULL;
}
static void wsx_pcm_fill(const float *src, int from, int to)
{
    for (int i = from; i < to; i++) {
        float x = src[i] * s_wsx_gain;
        int32_t v = (int32_t)(x < 0.0f ? x - 0.5f : x + 0.5f);
        s_wsx_pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

/* ⛔ THE EARLY CALL RUNS ON THE CAPTURE LOOP, SO IT MUST FIT (Randy N4OPI,
 * 2026-12-03). In his logs, on a busy 20 m, it took p50 4.8 s, p90 7.8 s, max
 * 19.8 s (29 decodes p50). Started at 11.8 s, anything over ~3 s holds the
 * loop past the next boundary: the capture starts late and the TX check
 * runs late. Past 5 s its decodes arrive after the 2.26 s reply window
 * anyway (11.8 + 5.0 = 16.8 s = +1.8 s), so it gains nothing over the full
 * decode, which runs on the decode task and does not block this loop.
 * So: after an early call over budget, skip it, and try it again every 8th
 * slot so a quieter band gets it back. */
#define WSX_EARLY_BUDGET_MS      5000
#define WSX_EARLY_REPROBE_SLOTS     8
static int s_wsx_early_last_ms = 0;
static int s_wsx_early_skipped = 0;

static bool wsx_early_affordable(void)
{
    if (s_wsx_early_last_ms <= WSX_EARLY_BUDGET_MS) return true;
    if (++s_wsx_early_skipped >= WSX_EARLY_REPROBE_SLOTS) {
        s_wsx_early_skipped = 0;
        return true;                           /* re-measure */
    }
    if (s_wsx_early_skipped == 1)
        ESP_LOGW(TAG, "wsjtx early call skipped: the last one took %d ms (budget %d) - "
                      "full decode only, re-trying in %d slots",
                 s_wsx_early_last_ms, WSX_EARLY_BUDGET_MS, WSX_EARLY_REPROBE_SLOTS - 1);
    return false;
}

static void wsx_early_call(const float *cap, int64_t slot_sec)
{
    s_wsx_early_slot = -1;
    if (!wsx_pcm_alloc()) return;
    float fpeak = 0.0f;
    for (int i = 0; i < WSX_EARLY_SAMPLES; i++) { float a = fabsf(cap[i]); if (a > fpeak) fpeak = a; }
    s_wsx_gain = (fpeak > 1e-6f) ? (16383.0f / fpeak) : 0.0f;
    wsx_pcm_fill(cap, 0, WSX_EARLY_SAMPLES);
    for (int i = WSX_EARLY_SAMPLES; i < WSX_NMAX; i++) s_wsx_pcm[i] = 0;
    wsx_params_t p;
    bool sim_mode;
    wsx_params_now(&p, &sim_mode, slot_sec);
    wsx_result_reset(&s_wsx_early);
    wsx_sink_t k = { .out = &s_wsx_early, .rx_only = false, .slot_sec = slot_sec,
                     .may_early_advance = true, .sim_suppresses_real = sim_mode };
    int64_t t0 = esp_timer_get_time();
    wsx_decode_early(s_wsx_pcm, &p, wsx_on_decode, &k);
    s_wsx_early_slot = slot_sec;
    s_wsx_early_last_ms = (int)((esp_timer_get_time() - t0) / 1000);
    ESP_LOGI(TAG, "wsjtx early call (41): %d decode(s), %d ms", s_wsx_early.n_decoded,
             s_wsx_early_last_ms);
}

static void wsx_run_slot(const decode_ctx_t *dc, int64_t slot_sec, decode_result_t *out)
{
    wsx_result_reset(out);
    if (!wsx_pcm_alloc()) return;
    int n = s_sub_audio_samples < WSX_NMAX ? s_sub_audio_samples : WSX_NMAX;
    const bool have_early = (s_wsx_early_slot == slot_sec);
    s_wsx_early_slot = -1;                       /* one use */
    if (!have_early) {                           /* the whole slot: = slotcap_take() */
        float fpeak = 0.0f;
        for (int i = 0; i < n; i++) { float a = fabsf(s_sub_audio[i]); if (a > fpeak) fpeak = a; }
        s_wsx_gain = (fpeak > 1e-6f) ? (32767.0f / fpeak) : 0.0f;
    }
    /* With an early call, samples below WSX_EARLY_SAMPLES are already in
     * s_wsx_pcm at the gain call 41 used; rewriting them from s_sub_audio
     * gives the same values. */
    wsx_pcm_fill(s_sub_audio, 0, n);
    for (int i = n; i < WSX_NMAX; i++) s_wsx_pcm[i] = 0;

    wsx_params_t p;
    bool sim_mode;
    wsx_params_now(&p, &sim_mode, slot_sec);
    wsx_sink_t k = { .out = out, .rx_only = dc->rx_only, .slot_sec = slot_sec,
                     .may_early_advance = !dc->rx_only, .sim_suppresses_real = sim_mode };
    if (have_early) {
        /* The early call's decodes were published at ~13 s; fold its counts
         * and DT samples into this slot's result so the slot line, the
         * auto-sync and the one-advance-per-slot rule all see them. */
        *out = s_wsx_early;
        wsx_decode_late(s_wsx_pcm, &p, wsx_on_decode, &k);
    } else {
        wsx_decode_slot(s_wsx_pcm, &p, wsx_on_decode, &k);
    }
}
#endif

// Decode one slot's PRE-BUILT waterfall (the STFT was streamed in during
// capture). Candidate search, then dual-core LDPC fan-out, merge, record,
// advance the QSO state machine.
#if FT8_WSX_PIECES
/* ---- WSJT-X piece pass: see FT8_WSX_PIECES for what and why ------------
 *
 * Three steps on three sites, so the pass never sits on the reply path:
 *   1. wsx_piece_take_audio()  capture task, at the decode-job queue point:
 *      copies the slot audio (the same buffer slotcap_take() writes).
 *   2. wsx_piece_plan()        decode_slot(), after the join: records the
 *      strongest K candidates ft8_lib failed, and the slot's base payloads.
 *   3. wsx_piece_pass()        decode task, after s_decode_jobs_done++.
 *
 * s_pc_full hands the audio from the capture task to the decode task: the
 * capture task writes only while it is false, the decode task clears it when
 * the pass is OVER - the copy goes straight into the port's own buffer
 * (wsx_piece_audio), which the pass reads until its last candidate. A slot
 * whose copy was refused gets no pass. On FT8 stop the buffer and the FFT
 * plans are released (wsx_piece_release) with s_pc_full left true, so no
 * late capture can write into freed memory; FT8 start clears it.
 *
 * PSRAM, measured on the map: 2.5 MB of statics went (dd1, the downsample
 * copy, two audio copies of ours); what is left is ~1.5 MB of heap buffers
 * plus the FFT plans, all handed back outside FT8. */
typedef struct {
    bool    ready;
    int64_t slot_sec;
    int     slot_idx;
    int     n;
    float   f_hz[FT8_WSX_PIECE_K];
    float   t_sec[FT8_WSX_PIECE_K];
    int     n_base;
    uint8_t base[FT8_MAX_CANDIDATES][FTX_PAYLOAD_LENGTH_BYTES];
} wsx_piece_plan_t;

static EXT_RAM_BSS_ATTR wsx_piece_plan_t s_pc_plan;
static int               s_pc_samples;
static volatile int64_t  s_pc_slot_sec = -1;
static volatile bool     s_pc_full;

static void wsx_piece_take_audio(const float *x, int n, ftx_protocol_t proto, int64_t slot_sec)
{
    if (proto != FTX_PROTOCOL_FT8 || s_pc_full || n <= 0) return;
    float *dst = wsx_piece_audio();      /* >16 KB: PSRAM by itself */
    if (!dst) return;
    if (n > WSX_NMAX) n = WSX_NMAX;
    memcpy(dst, x, (size_t)n * sizeof(float));
    s_pc_samples  = n;
    s_pc_slot_sec = slot_sec;
    __sync_synchronize();
    s_pc_full = true;
}

static void wsx_piece_plan(const monitor_t *mon, const decode_ctx_t *dc,
                           const ftx_candidate_t *cands, int n_cand,
                           const uint8_t *cand_ok, const slot_dedup_t *dedup,
                           int64_t slot_sec, int slot_idx)
{
    s_pc_plan.ready = false;
    if (dc->rx_only || mon->wf.protocol != FTX_PROTOCOL_FT8) return;
    if (!s_pc_full || s_pc_slot_sec != slot_sec) return;
    int n = 0;
    for (int i = 0; i < n_cand && n < FT8_WSX_PIECE_K; i++) {
        if (cand_ok[i]) continue;
        s_pc_plan.f_hz[n] = (mon->min_bin + cands[i].freq_offset
                             + (float)cands[i].freq_sub / mon->wf.freq_osr) / mon->symbol_period;
        s_pc_plan.t_sec[n] = (cands[i].time_offset
                              + (float)cands[i].time_sub / mon->wf.time_osr) * mon->symbol_period;
        n++;
    }
    int nb = dedup->n;
    if (nb > FT8_MAX_CANDIDATES) nb = FT8_MAX_CANDIDATES;
    memcpy(s_pc_plan.base, dedup->payload, (size_t)nb * FTX_PAYLOAD_LENGTH_BYTES);
    s_pc_plan.n_base   = nb;
    s_pc_plan.n        = n;
    s_pc_plan.slot_sec = slot_sec;
    s_pc_plan.slot_idx = slot_idx;
    s_pc_plan.ready    = (n > 0);
}

/* Same message as one already on this slot's list? Compared on the 79
 * channel tones, which both decoders produce exactly - no text, no hash. */
static bool wsx_piece_is_dup(const int *itone, uint8_t (*seen)[FT8_NN], int n_seen)
{
    for (int k = 0; k < n_seen; k++) {
        int j = 0;
        while (j < FT8_NN && seen[k][j] == (uint8_t)itone[j]) j++;
        if (j == FT8_NN) return true;
    }
    return false;
}

static void wsx_piece_pass(int64_t job_slot_sec)
{
    if (!s_pc_full) return;
    if (s_pc_slot_sec > job_slot_sec) return;      /* a newer slot's copy: keep it */
    wsx_piece_plan_t *pl = &s_pc_plan;
    if (!pl->ready || pl->slot_sec != s_pc_slot_sec || proto_for_mode() != FTX_PROTOCOL_FT8) {
        pl->ready = false;
        s_pc_full = false;
        return;
    }
    /* FT8 is being torn down: the ~0.5 s setup would only delay the release
     * that the next mode waits for (seen on bench1: WSPR entry, 487 ms). */
    if (!s_ft8_running) { pl->ready = false; s_pc_full = false; return; }
    int64_t t0 = esp_timer_get_time();
    static EXT_RAM_BSS_ATTR uint8_t seen[FT8_MAX_CANDIDATES + FT8_WSX_PIECE_K][FT8_NN];

    int n_seen = 0;
    for (int k = 0; k < pl->n_base; k++) ft8_encode(pl->base[k], seen[n_seen++]);

    qmx_settings_t qs;
    settings_load_all(&qs);
    const bool sim_mode = qs.sim_mode_en;

    /* Slot peak -> int16 full scale, in place: exactly how slotcap_take()
     * writes the corpus, the input on which the port was proved identical to
     * jt9 and the pieces were scored (ft8b's false-decode screen is
     * level-sensitive). 5 metric passes, BP + OSD order 0.
     *
     * OSD order 0, measured 2026-11-22 on 457 of bench1's own 40 m slots
     * against jt9 (tools/wsjtx_port/gap_analysis.py, score_pieces.py):
     *   K40 BP only      +597 confirmed,  4 unconfirmed, 33 ms/slot host
     *   K20 OSD-0        +734            12              45
     *   K40 OSD-0        +898            17              71  (~8.6 s on the P4)
     * OSD orders 1 and 2 add only +37/+61 more. The gap analysis said why:
     * of the jt9 decodes we tried and failed, 760 of 1299 decode with OSD at
     * jt9's own f/DT. K40 OSD-0 does not fit the 6 s budget; the budget
     * stops the pass, strongest candidates first, so a slot gets what fits -
     * the same CPU ceiling the K40 BP pass already ran under on air. */
    if (!wsx_piece_begin_audio(s_pc_samples, 5, 0)) {
        pl->ready = false;
        s_pc_full = false;
        return;
    }
    /* OSD depth 1, not ft8b's 2. Under the 6 s budget (host -DBUDGET_MS=50,
     * K40, 2026-11-22, jt9 referee) depth 1 beats depth 2 on both band states:
     *   457 quiet slots  depth 2 +775 / 14 unconfirmed   depth 1 +833 / 9
     *   130 busy slots   depth 2 +202 / 3                depth 1 +236 / 2
     * It is cheaper per candidate, so more candidates fit the budget, and it
     * accepts fewer false decodes. wsx_piece_end() puts it back to 2. */
    wsx_piece_set_ndeep(1);
    /* The same table as the base pass, or a hashed call reads "<...>". */
    wsx_piece_set_hash(ft8_hash_if());
    int64_t t_setup = esp_timer_get_time();
    int tried = 0, n_new = 0, n_dup = 0;
    const char *stop = "done";
    for (int k = 0; k < pl->n; k++) {
        if (!s_ft8_running) { stop = "ft8 stopped"; break; }
        if (proto_for_mode() != FTX_PROTOCOL_FT8) { stop = "mode changed"; break; }
        if ((int)((esp_timer_get_time() - t0) / 1000) >= FT8_WSX_PIECE_BUDGET_MS) { stop = "budget"; break; }
        /* The next slot's decode outranks this one's weak tail. */
        if (s_decode_queue && uxQueueMessagesWaiting(s_decode_queue) > 0) { stop = "next slot queued"; break; }
        tried++;
        char text[40];
        float fo = 0, dto = 0, snr = 0;
        int itone[FT8_NN];
        if (!wsx_piece_try_ex(pl->f_hz[k], pl->t_sec[k] - FT8_WSX_PIECE_DT_SHIFT, 1,
                              text, &fo, &dto, &snr, itone))
            continue;
        if (wsx_piece_is_dup(itone, seen, n_seen)) { n_dup++; continue; }
        if (n_seen < FT8_MAX_CANDIDATES + FT8_WSX_PIECE_K) {
            for (int j = 0; j < FT8_NN; j++) seen[n_seen][j] = (uint8_t)itone[j];
            n_seen++;
        }
        n_new++;
        const int freq_hz = (int)lroundf(fo);
        const int snr_db  = (int)lroundf(snr);
        const int dt_ms   = (int)lroundf(dto * 1000.0f);
        struct timeval tv;
        gettimeofday(&tv, NULL);
        const int at_ms = (int)((int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000 - pl->slot_sec * 1000);
        ESP_LOGI(TAG, "decoded: '%s' (wsjtx piece freq=%dHz snr=%d dt=%d at=%d)",
                 text, freq_hz, snr_db, dt_ms, at_ms);
        /* Shown and spotted. It never advances the QSO: it lands ~2.5 s
         * after the boundary, past the hold deadline, and the slot's one
         * advance has already run on the base decodes. The one exception is
         * the piece look after this loop (#33): re-call, comeback and an
         * answer to our CQ. */
        if (!sim_mode) {
            ft8_screen_record_decode(text, 0, snr_db, freq_hz, pl->slot_sec, dt_ms);
            char sp_call[16], sp_grid[8];
            if (ft8_screen_slot_is_current(pl->slot_sec) &&      /* old band: no spot */
                ft8_screen_extract_call(text, sp_call, sizeof(sp_call))) {
                ft8_screen_extract_grid(text, sp_grid, sizeof(sp_grid));
                pskreporter_spot(sp_call, sp_grid, spot_dial(pl->slot_sec) + (uint32_t)freq_hz,
                                 snr_db, ftx_protocol_name(FTX_PROTOCOL_FT8), pl->slot_sec);
            }
        }
    }
    wsx_piece_end();
    pl->ready = false;
    s_pc_full = false;                 /* the buffer is free for the next slot */
    if (n_new > 0) {
        /* #33: a dropped partner's sign-off or an answer to our CQ may be
         * among these, and the slot's advance has already run without it. Not on a slot heard
         * before a band hop, for the same reason the advance skips one. */
        if (!sim_mode && ft8_hop_slot_on_current_band(pl->slot_sec))
            ft8_qso_piece_look(pl->slot_sec);
        ft8_screen_view_request_refresh();
        /* ...and move the count on the glass with them. ONLY if the line is
         * still the one this slot wrote: this runs seconds after decode_slot()
         * returned, and in that window a TX, a tune or an error may own the
         * status line. Overwriting that with a decode count would hide
         * something the operator needs more. */
        char cur[64];
        ft8_status_get(cur, sizeof(cur));
        if (strcmp(cur, s_rx_line) == 0) {
            s_rx_line_n += n_new;
            snprintf(s_rx_line, sizeof(s_rx_line), "RX: %d decoded", s_rx_line_n);
            ft8_status_set("%s", s_rx_line);
        }
    }
    /* One line per slot, zero included: the instrument for the on-air yield. */
    ESP_LOGI(TAG, "slot %d wsjtx pieces: tried %d of %d, +%d new, %d dup, %d ms "
                  "(setup %d ms), %s",
             pl->slot_idx, tried, pl->n, n_new, n_dup,
             (int)((esp_timer_get_time() - t0) / 1000),
             (int)((t_setup - t0) / 1000), stop);
}
#endif /* FT8_WSX_PIECES */

static void decode_slot(worker_ctx_t *wctx, monitor_t *mon,
                        const decode_ctx_t *dc, int64_t slot_sec,
                        int slot_idx, int mon_idx, int cap_ms, int stft_ms,
                        int start_off_ms, int arm_backlog, int drop_delta)
{
    int64_t t_start = esp_timer_get_time();
    /* Shorthand, used often enough below that spelling it out every time
     * buries the thing being guarded. See decode_ctx_t. */
    const bool rx_only = dc->rx_only;

    ftx_candidate_t cands[FT8_MAX_CANDIDATES];
    // Deeper search: min sync score 10 -> 5 surfaces weaker candidates to attempt.
    // Stages 1+2 freed ~4 s of per-slot headroom, so the extra (mostly-failing)
    // LDPC attempts are affordable and net a few more real weak-signal decodes;
    // strongest-first ordering + FT8_DECODE_BUDGET_MS still protect the busiest slots.
    int n_cand = ftx_find_candidates(&mon->wf, FT8_MAX_CANDIDATES, cands, FT8_FIND_MIN_SCORE);
    uint8_t cand_ok[FT8_MAX_CANDIDATES];
    memset(cand_ok, 0, sizeof cand_ok);
#ifdef FT8_DECODER_WSJTX
    /* The port decodes this slot (see wsx_run_slot) - ft8_lib must not also
     * publish it. Only the primary FT8 sub-mode: FT4, JS8 and the rx_only
     * alternates stay on ft8_lib. */
    const bool use_wsx = !rx_only && proto_for_mode() == FTX_PROTOCOL_FT8 &&
                         s_sub_mon && s_sub_audio_samples > 0 &&
                         s_sub_proto == (int)FTX_PROTOCOL_FT8;
    if (use_wsx) n_cand = 0;
#endif

    // "Let the others wait": if we're mid-exchange (pounce OR CQ-run - the
    // CQ-run exclusion was removed 2026-10-04, see ft8_qso_get_priority_freq),
    // the message we
    // actually need is the partner's, at a known tone — move any candidate
    // near it to the FRONT of cands[] (still strongest-first within each
    // partition) so it's one of the very first picks on whichever core
    // reaches it, regardless of how many other (irrelevant) candidates a busy
    // band produced. This is what lets the reply-on-immediate-slot window
    // (FT8_REPLY_TX_WINDOW_MS) actually be hit on a crowded band instead of
    // racing the full candidate list first.
    int priority_freq_hz;
    /* Not under rx_only: the hint is our QSO partner's tone on the PRIMARY
     * sub-mode, and nothing in an alternate slot can be them. Front-loading
     * the alternate's candidate list by it would only reorder noise. */
    if (!rx_only && n_cand > 1 && ft8_qso_get_priority_freq(&priority_freq_hz)) {
        ftx_candidate_t reordered[FT8_MAX_CANDIDATES];
        int np = 0, nr = 0;
        for (int i = 0; i < n_cand; i++) {
            float hz = (mon->min_bin + cands[i].freq_offset) / mon->symbol_period;
            if (fabsf(hz - (float)priority_freq_hz) <= 25.0f) {
                reordered[np++] = cands[i];
            }
        }
        for (int i = 0; i < n_cand; i++) {
            float hz = (mon->min_bin + cands[i].freq_offset) / mon->symbol_period;
            if (fabsf(hz - (float)priority_freq_hz) > 25.0f) {
                reordered[np + nr++] = cands[i];
            }
        }
        memcpy(cands, reordered, (size_t)n_cand * sizeof(cands[0]));
        /* ⭐ SAY SO. Without this the reorder is invisible: it mutates a local
         * array and nothing downstream names it, so the only evidence was the
         * ARRIVAL TIME of "early advance", which is indirect and cannot
         * distinguish "the hint fired and found nothing" from "the hint never
         * fired at all". That is exactly the gap that let the CQ-run exclusion
         * in ft8_qso_get_priority_freq() sit unnoticed from September to
         * 2026-10-04: auto-answer IS CQ-run, so the front-loading never ran for
         * the operators using it, and no log said so.
         * np == 0 is a real and useful reading - it means we had a hint and the
         * partner was not in this slot's candidate list. Once per slot, and only
         * while a QSO is actually running. */
        ESP_LOGI(TAG, "decode reorder: partner hint %d Hz +/-25 - promoted %d of "
                      "%d candidate(s) to the front",
                 priority_freq_hz, np, n_cand);
    }

    // Slot noise floor for SNR: one powf sweep over the whole waterfall, shared
    // by every message (hoisting this out of the per-message path was the
    // v0.15.13 parity-skew fix). Computed eagerly before the fan-out so both
    // workers read it without synchronising.
    float noise_db = (n_cand > 0) ? ft8_estimate_noise_db(mon) : 0.0f;

    // #51 instrumentation: per-slot waterfall + candidate-score statistics to
    // discriminate the alternating-slot decode collapse (level vs alignment vs
    // spectral). Byte-walk of the uint8 waterfall (~167 KB PSRAM, ~2 ms, plain
    // task context - not an ints-off walk) + a small score histogram over the
    // full candidate list. Remove once #51 is closed.
    {
        const ftx_waterfall_t *wf = &mon->wf;
        size_t n_mag = (size_t)wf->num_blocks * wf->block_stride;
        uint32_t msum = 0, n_sat = 0, n_zero = 0;
        for (size_t k = 0; k < n_mag; k++) {
            uint8_t v = wf->mag[k];
            msum += v;
            if (v >= 250) n_sat++;
            else if (v == 0) n_zero++;
        }
        int smax = 0; long ssum = 0; int n10 = 0, n15 = 0, n20 = 0;
        for (int i = 0; i < n_cand; i++) {
            int sc = cands[i].score;
            if (sc > smax) smax = sc;
            ssum += sc;
            if (sc >= 10) n10++;
            if (sc >= 15) n15++;
            if (sc >= 20) n20++;
        }
        ESP_LOGI(TAG, "%sslotdiag %d: noise=%.1f wf_mean=%.1f sat=%u zero=%u blocks=%d "
                      "score max=%d mean=%.1f n10=%d n15=%d n20=%d",
                 rx_only ? "alt " : "", slot_idx, noise_db,
                 n_mag ? (float)msum / (float)n_mag : 0.0f,
                 (unsigned)n_sat, (unsigned)n_zero, wf->num_blocks,
                 smax, n_cand ? (float)ssum / (float)n_cand : 0.0f, n10, n15, n20);
    }

    // Fan out across both cores: the helper (core 0) takes odd candidates, we
    // take even. Both share the same const waterfall (read-only) and the
    // mutex-protected decode list. r_worker is static (one helper, one slot at a
    // time); r_main is a stack local. We block on the done semaphore before reading
    // r_worker, so neither result struct is ever touched concurrently.
    /* PSRAM, 2008 bytes: written by the core-0 worker a few times per slot
     * (once per decoded candidate), never per sample, and read only after
     * the join. r_main stays on the stack, which is already 64 KB. */
    static EXT_RAM_BSS_ATTR decode_result_t r_worker;
    decode_result_t r_main;

    /* One duplicate table per SLOT, shared by both halves. A stack local
     * rather than a static: decode_slot is the only writer, the decode task's
     * stack is already 64 KB, and a static would have to be cleared anyway -
     * with the cross-instance hazard worker_ctx_t exists to avoid. ~2 KB. */
    slot_dedup_t dedup = { .lock = portMUX_INITIALIZER_UNLOCKED, .n = 0 };

    worker_job_t job = {
        .mon = mon, .dc = dc, .cands = cands, .n_cand = n_cand, .noise_db = noise_db,
        .slot_sec = slot_sec, .t_start_us = t_start, .start_off_ms = start_off_ms,
        .start = 1, .step = 2, .result = &r_worker,
        /* Both halves walk this one cursor - see decode_candidate_range(). */
        .next_cand = 0, .cand_lock = portMUX_INITIALIZER_UNLOCKED,
        .dedup = &dedup, .cand_ok = cand_ok,
    };
    /* ⭐⭐ DO NOT HAND WORK TO A CORE THAT CANNOT DO IT.
     *
     * cpu_owners_report() on bench dev, 2026-09-25, mid-decode on a saturated
     * band - the whole answer in four rows:
     *
     *     ft8_dec      92.1%   core 1   pri 1
     *     taskLVGL     85.9%   core 0   pri 5
     *     audio_task    9.4%   core 0   pri 6
     *     ft8_dec0      0.1%   core 0   pri 2      <- the decode helper
     *
     * The helper gets ONE TENTH OF ONE PERCENT. taskLVGL owns core 0 and sits
     * three priority levels above it, so the helper runs only when LVGL yields,
     * which it does not while drawing the spectrum and waterfall.
     *
     * ⛔ Raising it is not available. To get CPU it would have to outrank
     * taskLVGL (5), which stalls the display, and audio_task (6) is above that
     * again for good reason. Core 0 has no capacity to give while the
     * panadapter is drawing - that is #284/#285, a separate problem, and four
     * hypotheses about it were already falsified on hardware.
     *
     * Work-stealing (the commit before this) already capped the damage at one
     * candidate instead of half of them. This removes even that: a candidate
     * handed to a task running at 0.1% takes ~8 s, and the join waits for it.
     *
     * So dispatch ADAPTIVELY - if the helper completed almost nothing last
     * slot, decode single-core this slot and skip the join entirely. Re-probed
     * every PROBE slots so a quiet display (FT8 page, screen off, operator on
     * another view) wins the helper back automatically, rather than the
     * decoder being permanently single-core because of one busy minute. */
    static int  s_worker_useless_runs = 0;
    #define WORKER_PROBE_EVERY   8   /* slots between re-probes while disabled */
    #define WORKER_USEFUL_MIN    3   /* candidates that count as "it helped"   */
    bool worker_disabled = (s_worker_useless_runs > 0) &&
                           (s_worker_useless_runs % WORKER_PROBE_EVERY != 0);

    bool dispatched = false;
    if (wctx && n_cand > 1 && !worker_disabled) {
        worker_job_t *jp = &job;   // job stays valid: we block on wctx->done below
        if (xQueueSend(wctx->jobs, &jp, 0) == pdTRUE) dispatched = true;
    }

    /* ⭐ WHERE THE DECODE TIME ACTUALLY GOES - measured, because dec_ms alone
     * cannot say. dec_ms spans the WHOLE of decode_slot: candidate search, both
     * LDPC halves and the join. FT8_DECODE_BUDGET_MS only guards BETWEEN
     * candidates inside decode_candidate_range(), so a slot can overshoot it
     * anywhere the budget never looks.
     *
     * Measured on bench dev 2026-09-25 in FT4 sim: dec=28010 ms against an
     * 11000 ms budget, with idle0 at 0.0%. Three very different causes fit that
     * one number - a slow candidate search, a single long candidate, or the
     * core-0 half simply starved of CPU so the join waits on it - and they need
     * opposite fixes. Splitting it is two timer reads on a path that runs once
     * a slot. */
    int64_t t_search_done = esp_timer_get_time();

    // Our half (even indices).
    decode_candidate_range(mon, dc, cands, n_cand, 0, 2, noise_db, slot_sec,
                           t_start, start_off_ms, true,
                           dispatched ? &job.next_cand : NULL,
                           dispatched ? &job.cand_lock : NULL, &dedup, cand_ok, &r_main);
    int64_t t_main_done = esp_timer_get_time();

    if (dispatched) {
        xSemaphoreTake(wctx->done, portMAX_DELAY);
    } else {
        // No helper (or <=1 candidate): decode the odd half inline too.
        /* Inline fallback: this is still the DECODE TASK, so it may early-advance
           on the same terms as the even half above. */
        /* Same dedup table as the even half above: a duplicate must be caught
           across the two ranges, not only within one. */
        decode_candidate_range(mon, dc, cands, n_cand, 1, 2, noise_db, slot_sec,
                               t_start, start_off_ms, true, NULL, NULL,
                               &dedup, cand_ok, &r_worker);
    }
#if FT8_WSX_PIECES
    /* Only RECORDS which failures to try; the pass itself runs after the
     * TX gate has opened - see wsx_piece_pass(). */
    wsx_piece_plan(mon, dc, cands, n_cand, cand_ok, &dedup, slot_sec, slot_idx);
#endif

#if FT8_SUBTRACT_PASSES > 1
    /* ---- subtract-and-repeat --------------------------------------------
     *
     * HERE, after the join and before the counters are summed: the two
     * candidate ranges have finished, so the subtraction has the slot audio
     * to itself, and the extra decodes still reach the slot line.
     *
     * The same `dedup` is passed through, so a second-pass candidate that
     * lands on a message pass 1 already read is counted as a duplicate and
     * never reaches the screen twice.
     *
     * may_early_advance is FALSE. A reply decoded only on the second pass is
     * later than the QSO logic's own timing assumptions, and advancing on it
     * would fire our TX off evidence the first pass did not have. */
    /* The second pass runs find_candidates over the residual, so it has a
     * candidate list of its own. It MUST reach the skip arithmetic below or
     * that number goes negative - see the comment on n_skipped. */
    int n_cand_sub = 0;
    decode_result_t r_sub;
    r_sub.n_decoded = r_sub.n_osd = r_sub.n_attempted = r_sub.n_dup = 0;
    r_sub.n_timing = r_sub.n_js8ev = r_sub.js8ev_dropped = 0;
    r_sub.n_sub = 0;
    r_sub.early_advanced = false;
#ifdef FT8_DECODER_WSJTX
    if (use_wsx) {
        int64_t t_w0 = esp_timer_get_time();
        wsx_run_slot(dc, slot_sec, &r_sub);
        ESP_LOGI(TAG, "slot %d wsjtx decoder: %d decode(s), %d ms", slot_idx,
                 r_sub.n_decoded, (int)((esp_timer_get_time() - t_w0) / 1000));
    } else
#endif
    if (!rx_only && s_sub_mon && s_sub_audio_samples > 0
        && s_sub_proto == (int)proto_for_mode()) {
        int64_t t_sub0 = esp_timer_get_time();
        int n_removed = 0;
        const decode_result_t *src[2] = { &r_main, &r_worker };
#ifdef FT8_SUB_DUP_AB
        /* ⭐ THE A/B THAT SETTLES THE DUP-SUBTRACT CONFLICT IN ONE SITTING
         * (see the NOT SETTLED note where the list is recorded). Arm A
         * subtracts every instance, as the code does today; arm B subtracts
         * only the FIRST instance of a payload, which is the old behaviour.
         *
         * Alternated in PAIRS of slots, not every slot: FT8 stations keep to
         * an even or an odd period, so a strict alternation would give each
         * arm one half of the band. (slot/2) % 2 gives each arm both. */
        const bool sub_dups = (((slot_sec / 15) / 2) % 2) == 0;
        const uint8_t *seen[2 * FT8_MAX_CANDIDATES];
        int n_seen = 0, n_dup_kept = 0;
#else
        const bool sub_dups = true;
#endif
        for (int rr = 0; rr < 2; rr++) {
            int ns = src[rr]->n_sub;
            if (ns < 0) ns = 0;
            if (ns > FT8_MAX_CANDIDATES) ns = FT8_MAX_CANDIDATES;
            for (int k = 0; k < ns; k++) {
#ifdef FT8_SUB_DUP_AB
                bool is_dup = false;
                for (int j = 0; j < n_seen && !is_dup; j++)
                    is_dup = memcmp(seen[j], src[rr]->sub[k].payload, FTX_LDPC_K_BYTES) == 0;
                if (is_dup) {
                    n_dup_kept++;
                    if (!sub_dups) continue;
                } else if (n_seen < 2 * FT8_MAX_CANDIDATES) {
                    seen[n_seen++] = src[rr]->sub[k].payload;
                }
#endif
                uint8_t tones[FT8_NN];
                ft8_encode(src[rr]->sub[k].payload, tones);
                ft8_subtract_signal(s_sub_audio, s_sub_audio_samples, tones,
                                    FT8_NN, src[rr]->sub[k].f0_hz,
                                    src[rr]->sub[k].start, SR_HZ, s_sub_scratch);
                n_removed++;
            }
        }
        if (n_removed > 0) {
            monitor_reset(s_sub_mon);
            for (int pos = 0; pos + s_sub_mon->block_size <= s_sub_audio_samples;
                 pos += s_sub_mon->block_size)
                monitor_process(s_sub_mon, &s_sub_audio[pos]);

            ftx_candidate_t cands2[FT8_MAX_CANDIDATES];
            int n_cand2 = ftx_find_candidates(&s_sub_mon->wf, FT8_MAX_CANDIDATES,
                                              cands2, FT8_FIND_MIN_SCORE);
            n_cand_sub = n_cand2;
            decode_candidate_range(s_sub_mon, dc, cands2, n_cand2, 0, 1,
                                   noise_db, slot_sec, t_start, start_off_ms,
                                   false, NULL, NULL, &dedup, NULL, &r_sub);
        }
        ESP_LOGI(TAG, "slot %d subtract pass: removed %d, +%d decode(s), %d ms",
                 slot_idx, n_removed, r_sub.n_decoded,
                 (int)((esp_timer_get_time() - t_sub0) / 1000));
#ifdef FT8_SUB_DUP_AB
        /* Its own line, so the line above keeps its format for the parsers. */
        ESP_LOGI(TAG, "slot %d subtract arm %c: %d duplicate(s) %s",
                 slot_idx, sub_dups ? 'A' : 'B', n_dup_kept,
                 sub_dups ? "subtracted" : "skipped");
#else
        (void)sub_dups;
#endif
    }
    s_sub_audio_samples = 0;     /* consumed; never decode the same copy twice */
#endif

    int n_decoded   = r_main.n_decoded   + r_worker.n_decoded;
    int n_attempted = r_main.n_attempted + r_worker.n_attempted;
    int n_osd       = r_main.n_osd       + r_worker.n_osd;
#if FT8_SUBTRACT_PASSES > 1
    n_decoded   += r_sub.n_decoded;
    n_osd       += r_sub.n_osd;
    n_attempted += r_sub.n_attempted;
#endif
    /* Reported in the slot line: without it the fix is invisible, and a
     * decoder that suddenly publishes one row instead of twenty-three looks
     * exactly like a decoder that stopped working. */
    int n_dup       = r_main.n_dup       + r_worker.n_dup;
#if FT8_SUBTRACT_PASSES > 1
    n_dup += r_sub.n_dup;
#endif
    /* JS8 frames recorded for the reassembler. A free-text DATA frame never
     * renders, so it does NOT reach n_decoded (see the js8_frame_is_data
     * branch in decode_range). Two consumers need to know it arrived:
     *   - the slot line, where dec=0 on a slot that decoded a perfectly good
     *     3-frame message reads as a failure. Measured 2026-10-10: JS8Call's
     *     free text arrived as dec=0 dup=28, and the message reassembled.
     *   - the stuck-RX heuristic below, which soft-resets audio+IQ on
     *     consecutive zero-decode slots. A station receiving nothing but free
     *     text scores zero in every slot and had its receiver reset under it.
     * Zero in FT8/FT4, so neither consumer needs a protocol guard. */
    int n_js8ev     = r_main.n_js8ev     + r_worker.n_js8ev;
#if FT8_SUBTRACT_PASSES > 1
    n_js8ev += r_sub.n_js8ev;
#endif
    /* Candidates left undecoded because the budget ran out.
     *
     * ⛔ BOTH PASSES' CANDIDATE LISTS MUST BE IN THIS SUM. n_attempted above
     * already carries r_sub.n_attempted, so comparing it against the FIRST
     * pass's n_cand alone made skip go negative by exactly the second pass's
     * attempts - measured on air 2026-11-20, four consecutive slots printed
     * `cand=140 skip=-140` with the pass on. The decode was correct; only
     * this number was wrong, and it is one the operator reads every slot.
     *
     * cand= in the slot line deliberately stays the FIRST pass's count: the
     * stuck-RX heuristic below (`n_cand > 20 && n_decoded == 0`) and slotdiag
     * are both calibrated on it, and the second pass's own line already
     * reports what it did. */
    int n_skipped   = n_cand - n_attempted;
#if FT8_SUBTRACT_PASSES > 1
    n_skipped += n_cand_sub;
#endif

    /* ---- JS8 free-text reassembly (J7) ---------------------------------
     *
     * HERE and not in the candidate loop: both halves of the decode run
     * concurrently and js8_reasm_t has no lock. This point is after the join,
     * so it is the first place the two ranges' events can be merged safely.
     *
     * ⚠ ORDER MATTERS WITHIN A SLOT. Every non-data frame must be fed before
     * the data frames of the same slot, or a station that identifies itself
     * and then sends text in the SAME slot starts an anonymous run. The two
     * ranges' events are therefore swept twice - identifications first - and
     * not merged in arrival order. */
    if (ftx_protocol_is_js8(proto_for_mode())) {
        /* ⛔ THE REASSEMBLER IS PRIMARY-ONLY. js8_reasm keys a run on an audio
         * OFFSET and joins whatever arrives there over the next four slots.
         * An alternate sub-mode's data frame at the same offset belongs to a
         * different station on a different timing, and feeding it in would
         * splice two transmissions into one sentence that nobody sent. There
         * is no second reassembler and there should not be one until the
         * alternate path has been proven on air - a free-text run reassembled
         * from one window in five is mostly holes anyway.
         *
         * The STRUCTURED traffic below is different: each frame is complete in
         * itself, so it reaches the conversation pane marked with the sub-mode
         * that heard it, and that is the whole point of T132. */
#if FT8_SUBTRACT_PASSES > 1
        const decode_result_t *ranges[3] = { &r_main, &r_worker, &r_sub };
        const int n_ranges = 3;
#else
        const decode_result_t *ranges[2] = { &r_main, &r_worker };
        const int n_ranges = 2;
#endif
        for (int pass = 0; rx_only ? false : pass < 2; pass++) {
            for (int rr = 0; rr < n_ranges; rr++) {
                /* Clamped, as well as initialised at the source. The reset
                 * above is the fix; this is so the same slip can never again
                 * turn into a crash on the decode task overnight - it would
                 * cost a wrong count instead. */
                int nev = ranges[rr]->n_js8ev;
                if (nev < 0) nev = 0;
                if (nev > FT8_JS8_MAX_EVENTS) nev = FT8_JS8_MAX_EVENTS;
                for (int k = 0; k < nev; k++) {
                    bool is_data = js8_frame_is_data(ranges[rr]->js8ev[k].type);
                    if ((pass == 0) == is_data) continue;   /* pass 0 = idents */
                    js8_reasm_add(&s_js8_reasm, slot_sec,
                                  ranges[rr]->js8ev[k].freq_hz,
                                  ranges[rr]->js8ev[k].frame,
                                  ranges[rr]->js8ev[k].type,
                                  ranges[rr]->js8ev[k].call[0]
                                      ? ranges[rr]->js8ev[k].call : NULL);
                }
            }
        }
        if (!rx_only) js8_reasm_tick(&s_js8_reasm, slot_sec);

        /* ---- feed the conversation store (the JS8 page) -------------------
         *
         * Here, after the join, for the same reason js8_reasm is fed here: the
         * candidate loop runs on two threads and this store has no lock.
         *
         * ⭐ THE STRUCTURED MESSAGES ARE RE-RENDERED FROM THE STORED PAYLOAD
         * rather than carried as text in js8ev[]. A text field there would
         * have cost 24 x 40 bytes in r_worker, which is a static in INTERNAL
         * .bss - the memory #65 was about, and the board runs near 30 KB free.
         * The payload is already kept for the reassembler, so unpacking it a
         * second time costs a few microseconds per structured frame per slot
         * and no memory at all. It is outside the candidate loop and outside
         * FT8_DECODE_BUDGET_MS, which is what the "ONE call, deliberately"
         * note in that loop is protecting.
         * Not for a slot captured before a band/mode change: its frames
         * would be stamped with the NEW band below (ft8_screen.c). */
        if (ft8_screen_slot_is_current(slot_sec) && js8_chat_init()) {
            /* ⛔ STAMP THE BAND AT CREATION, not at render time. The pane and
             * the API both draw from this store minutes later, by which point
             * the dial may have moved - so the band has to be captured in the
             * slot the frame arrived in. Read once per slot rather than per
             * message: both loops below file entries from the same slot, so
             * they belong to the same dial by construction. */
            const uint32_t js8_dial_hz = cat_get_frequency();
            const char *js8_band = js8_dial_hz ? adif_log_band_for_freq(js8_dial_hz) : "";

#if FT8_SUBTRACT_PASSES > 1
            const decode_result_t *src[3] = { &r_main, &r_worker, &r_sub };
            const int n_src = 3;
#else
            const decode_result_t *src[2] = { &r_main, &r_worker };
            const int n_src = 2;
#endif
            for (int rr = 0; rr < n_src; rr++) {
                int nev = src[rr]->n_js8ev;
                if (nev > FT8_JS8_MAX_EVENTS) nev = FT8_JS8_MAX_EVENTS;
                for (int k = 0; k < nev; k++) {
                    if (js8_frame_is_data(src[rr]->js8ev[k].type)) continue;
                    ftx_message_t jm;
                    memset(&jm, 0, sizeof(jm));
                    memcpy(jm.payload, src[rr]->js8ev[k].frame, JS8_FRAME_BYTES);
                    char jtext[FTX_MAX_MESSAGE_LENGTH];
                    ftx_message_offsets_t joff;
                    /* Any submode renders the same: the varicode frame,
                     * the frame type and the text codec are shared, and
                     * only the physical layer differs. */
                    if (!decode_msg_to_text(&jm, FTX_PROTOCOL_JS8, jtext,
                                            sizeof(jtext), &joff))
                        continue;
                    js8_chat_msg_t cm;
                    memset(&cm, 0, sizeof(cm));
                    cm.kind      = JS8_CHAT_DIRECTED;
                    cm.first_utc = slot_sec;
                    cm.last_utc  = slot_sec;
                    cm.freq_hz   = src[rr]->js8ev[k].freq_hz;
                    cm.frames    = 1;
                    cm.snr_db    = JS8_CHAT_NO_SNR;
                    /* ⛔ WHICH SPEED HEARD IT. Part of the run's identity in
                     * the store, not decoration - see js8_chat.c's same_run().
                     * The monitor's own protocol, never proto_for_mode():
                     * this is an alternate job's whole reason to exist. */
                    cm.proto     = (uint8_t)mon->wf.protocol;
                    cm.dial_hz   = js8_dial_hz;
                    snprintf(cm.band, sizeof(cm.band), "%s", js8_band ? js8_band : "");
                    snprintf(cm.sender, sizeof(cm.sender), "%s",
                             src[rr]->js8ev[k].call);
                    snprintf(cm.text, sizeof(cm.text), "%s", jtext);
                    js8_chat_add(&cm);

                    /* ⭐ THE ONE DIRECTED COMMAND WE OWE AN ANSWER TO: SNR?
                     *
                     * Gyula HA3HZ, 2026-10-13, from the far end. The report
                     * EXCHANGE has always been automated - his own log caught
                     * this unit answering four stations - but the explicit
                     * command, index 0, was read by nothing, so a station
                     * that used it got silence.
                     *
                     * ⛔ NOTED, NOT ANSWERED. This arms no transmission: it
                     * tells the operator, who presses SNR. Answering here
                     * would be a new unattended arming site aimed at whoever
                     * asks, which is the operator's decision to make and not
                     * a side effect of closing a protocol gap. The selection
                     * is deliberately NOT moved either - it filters the
                     * conversation pane, and yanking that out from under
                     * somebody mid-read is the behaviour Ryan KK6DZB asked us
                     * to stop.
                     *
                     * Only when it is addressed to US by name. @ALLCALL and
                     * the group tokens carry the same command and are not a
                     * question to this station. */
                    /* ⛔ NOT FROM AN ALTERNATE SUB-MODE. The note tells the
                     * operator to press SNR, and SNR transmits on the PRIMARY
                     * sub-mode - which the station that asked is not
                     * listening on. Prompting for a reply that cannot be
                     * heard is worse than staying quiet about it. */
                    if (!rx_only &&
                        js8_frame_type(src[rr]->js8ev[k].frame) == JS8_FRAME_DIRECTED) {
                        js8_directed_t d;
                        if (js8_unpack_directed(src[rr]->js8ev[k].frame, &d) &&
                            d.cmd == JS8_CMD_SNR_QUERY && d.from[0] && d.to[0]) {
                            char me[20];
                            settings_get_my_callsign(me, sizeof(me));
                            if (me[0] && strcasecmp(d.to, me) == 0)
                                js8_request_note(d.from, src[rr]->js8ev[k].freq_hz,
                                                 slot_sec);
                        }
                    }
                }
            }
            /* ⛔ PRIMARY ONLY, like the reassembler that fills it. These runs
             * were joined from the primary sub-mode's frames; re-publishing
             * them from an alternate job would file somebody else's
             * conversation under the alternate's mark, and the store keys on
             * the sub-mode (js8_chat.c), so it would appear TWICE. */
            for (int k = 0; !rx_only && k < js8_reasm_active(&s_js8_reasm); k++) {
                const js8_reasm_run_t *run = js8_reasm_at(&s_js8_reasm, k);
                if (!run) continue;
                js8_chat_msg_t cm;
                memset(&cm, 0, sizeof(cm));
                cm.kind       = JS8_CHAT_FREETEXT;
                cm.first_utc  = run->first_slot;
                cm.last_utc   = run->last_slot;
                cm.freq_hz    = run->freq_hz;
                cm.frames     = run->n_seen;
                cm.snr_db     = JS8_CHAT_NO_SNR;
                cm.dial_hz    = js8_dial_hz;
                snprintf(cm.band, sizeof(cm.band), "%s", js8_band ? js8_band : "");
                cm.active     = (run->last_slot == slot_sec);
                /* Both ways a message can be cut, as js8_reasm_describe spells
                 * them: the text buffer filled, or frames arrived past the cap.
                 * The page has one flag; it must mean either. */
                cm.truncated  = run->text_full || run->overflowed;
                cm.compressed = run->compressed;
                snprintf(cm.sender, sizeof(cm.sender), "%s", run->sender);
                snprintf(cm.text, sizeof(cm.text), "%s", run->text);
                js8_chat_add(&cm);
            }
            /* The same quiet window js8_reasm uses, so a run stops being
             * marked live on the page in the slot it is forgotten there. */
            if (!rx_only) js8_chat_tick(slot_sec, JS8_REASM_TIMEOUT_SLOTS * 15);
        }

        int n_runs = rx_only ? 0 : js8_reasm_active(&s_js8_reasm);
        int dropped = r_main.js8ev_dropped + r_worker.js8ev_dropped;
        if (n_runs || dropped) {
            /* One line, not one per run: this is per-slot log volume on a
             * board whose capture file is the only record of an overnight
             * fault. The detail is in /api/status. */
            char line[160];
            int off_l = snprintf(line, sizeof(line), "js8 free text:");
            int n_new = 0;
            for (int k = 0; k < n_runs && off_l < (int)sizeof(line) - 1; k++) {
                const js8_reasm_run_t* run = js8_reasm_at(&s_js8_reasm, k);
                /* ⛔ Only runs that took a frame IN THIS SLOT. A run lives for
                 * JS8_REASM_TIMEOUT_SLOTS (4 = 60 s) after its last frame, so
                 * printing every active run re-prints a finished message once
                 * a slot for a minute. Measured on air 2026-10-09: ONE data
                 * frame ("1188 Hz: QSL", slot 40) appeared as four identical
                 * lines in the capture, which reads as four messages. The
                 * capture is the only record of an overnight fault, so a line
                 * that repeats without a new frame is worse than no line. */
                if (!run || run->last_slot != slot_sec) continue;
                char one[48];
                if (js8_reasm_describe(run, one, sizeof(one))) {
                    off_l += snprintf(line + off_l, sizeof(line) - off_l,
                                      " %s", one);
                    /* snprintf returns what it WOULD have written, so a
                     * truncated append leaves off_l past the buffer and the
                     * next call gets a negative size. Clamp it. */
                    if (off_l > (int)sizeof(line) - 1) off_l = sizeof(line) - 1;
                    n_new++;
                }
            }
            if (dropped)
                snprintf(line + off_l, sizeof(line) - off_l,
                         " (+%d frames dropped, event cap)", dropped);
            if (n_new || dropped) ESP_LOGI(TAG, "%s", line);
        }
    }

    /* ⛔⛔ AN ALTERNATE SUB-MODE NEVER STEERS THE CLOCK.
     *
     * What follows is not a readout - it pushes a correction into the system
     * clock every slot, and the system clock is what our own TX fires
     * against. The alternate decoder has never been checked against a real
     * JS8Call station on any speed; letting it move the clock would make an
     * unproven RX path a TX-affecting one, which is exactly the boundary
     * decode_ctx_t.rx_only exists to hold.
     *
     * ⚠ NOT because the measurement would be wrong in principle. Both slot
     * grids are anchored to UTC and the alternate window is fed from its own
     * boundary, so the DT it measures is meaningful. It is unverified, and
     * unverified is the reason - say so rather than inventing a mechanism.
     * This is the line to revisit once the alternate path has decoded a real
     * station on air. */
    if (rx_only) {
        ESP_LOGI(TAG, "altslot %d UTC %lld %s: stft=%dms dec=%dms cand=%d dec=%d js8f=%d dup=%d skip=%d",
                 slot_idx, (long long)slot_sec,
                 ftx_protocol_label(mon->wf.protocol),
                 stft_ms, (int)((esp_timer_get_time() - t_start) / 1000),
                 n_cand, n_decoded, n_js8ev, n_dup, n_skipped);
        ft8_screen_view_request_refresh();
        return;
    }

    // Merge both halves' timing samples, then robust (outlier-rejecting) average
    // into the system-clock error estimate. Positive = clock fast; negative = slow.
    float timing_ms_arr[FT8_MAX_CANDIDATES];
    uint32_t tcall_arr[FT8_MAX_CANDIDATES];
    int   n_timing = 0;
    for (int i = 0; i < r_main.n_timing   && n_timing < FT8_MAX_CANDIDATES; i++) {
        tcall_arr[n_timing]      = r_main.tcall[i];
        timing_ms_arr[n_timing++] = r_main.timing[i];
    }
    for (int i = 0; i < r_worker.n_timing && n_timing < FT8_MAX_CANDIDATES; i++) {
        tcall_arr[n_timing]      = r_worker.tcall[i];
        timing_ms_arr[n_timing++] = r_worker.timing[i];
    }
#ifdef FT8_DECODER_WSJTX
    /* A wsjtx slot has ALL its decodes in r_sub (ft8_lib's two halves had no
     * candidates), so without this the auto-sync would get no samples. The
     * ft8_lib subtract pass never fills r_sub.timing, so this adds nothing
     * on a slot the port did not decode. */
    for (int i = 0; i < r_sub.n_timing && n_timing < FT8_MAX_CANDIDATES; i++) {
        tcall_arr[n_timing]      = r_sub.tcall[i];
        timing_ms_arr[n_timing++] = r_sub.timing[i];
    }
#endif
    /* Distinct senders among the samples. Counted BEFORE robust_mean_timing_ms,
     * which sorts timing_ms_arr in place and would break the pairing. O(n^2) on
     * at most 140 entries, once per slot - not worth a set. */
    int n_stations = 0;
    for (int i = 0; i < n_timing; i++) {
        bool seen = false;
        for (int j = 0; j < i && !seen; j++) seen = (tcall_arr[j] == tcall_arr[i]);
        if (!seen) n_stations++;
    }
    if (n_timing > 0) {
        s_last_timing_stations = n_stations;
        s_last_timing_ms    = (int)roundf(robust_mean_timing_ms(timing_ms_arr, n_timing));
        s_last_timing_valid = true;
        int applied_ms      = 0;   // real correction pushed to the clock this slot

        // Auto-sync: nudge the system clock to the on-air population average
        // every slot, not just when the operator opens the time-sync modal
        // and taps Apply. See FT8_AUTOSYNC_MIN_SAMPLES/_MS above for why both
        // guards exist. Previously FT8-only - the timing offset was
        // protocol-scaled wrong for FT4 (see the mon->block_size fix above);
        // now that it's computed from the real per-protocol block sizes, FT4
        // is included too.
        if (n_timing >= FT8_AUTOSYNC_MIN_SAMPLES &&
            abs(s_last_timing_ms) >= FT8_AUTOSYNC_MIN_MS) {
            // Damped fraction of the raw measurement (FT8_AUTOSYNC_GAIN) - the
            // running mean that tracks the on-air consensus. NO per-slot rate
            // cap: the loop follows the band freely. The safety is the POSITION
            // leash inside time_sync (FT8_LEASH_MS - bounded cumulative pull
            // from the SNTP/GPS anchor), not an arbitrary ms/slot limit.
            // _quiet skips the QMX CAT push (blocking CDC write, unsafe from
            // this hot path) and RETURNS the delta actually applied after
            // leashing - that (not the requested damped_ms) is the real nudge.
            int damped_ms = (int)roundf(s_last_timing_ms * FT8_AUTOSYNC_GAIN);
            if (damped_ms != 0) {
                applied_ms = time_sync_apply_correction_ms_quiet(damped_ms);
            }
        }
        s_last_applied_ms = applied_ms;   // real applied nudge (post-leash) - shown by the modal
        s_timing_seq++;                   // bump after BOTH raw + applied are set
    }

    int64_t t_join_done = esp_timer_get_time();
    /* Did the helper earn its join? Counted only when we actually dispatched;
     * a disabled slot must not reset the counter or it would re-probe forever. */
    if (dispatched) {
        if (r_worker.n_attempted < WORKER_USEFUL_MIN) {
            if (s_worker_useless_runs == 0)
                ESP_LOGW(TAG, "core-0 decode helper attempted only %d candidate(s) "
                              "- going single-core (re-probe every %d slots)",
                         r_worker.n_attempted, WORKER_PROBE_EVERY);
            s_worker_useless_runs++;
        } else if (s_worker_useless_runs) {
            ESP_LOGI(TAG, "core-0 decode helper is useful again (%d candidates) "
                          "- dual-core decode resumed", r_worker.n_attempted);
            s_worker_useless_runs = 0;
        }
    } else if (s_worker_useless_runs) {
        s_worker_useless_runs++;   /* advance towards the next probe */
    }
    int dec_ms    = (int)((t_join_done - t_start) / 1000);
    /* search = candidate detection; main = this task's half; join = waiting for
     * the core-0 helper AFTER our own half finished. A large join with a small
     * main means the helper is starved, not slow. */
    int search_ms = (int)((t_search_done - t_start) / 1000);
    int main_ms   = (int)((t_main_done - t_search_done) / 1000);
    int join_ms   = (int)((t_join_done - t_main_done) / 1000);
    if (dec_ms > 3000)
        ESP_LOGW(TAG, "slot %d: decode %d ms = search %d + main %d + join %d "
                      "(cand=%d, budget %d)",
                 slot_idx, dec_ms, search_ms, main_ms, join_ms,
                 n_cand, FT8_DECODE_BUDGET_MS);

    size_t heap_i = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024;
    size_t heap_p = heap_caps_get_free_size(MALLOC_CAP_SPIRAM)   / 1024;
    // Low-water mark + largest contiguous block: the SDIO TX path needs an
    // internal DMA buffer, so what matters for the transport_drv crash is the
    // worst-case internal free and whether a single contiguous chunk survives.
    //
    // ⛔ BUT largest_free_block WALKS THE HEAP WITH INTERRUPTS OFF, and this is
    // a PERIODIC path - once per slot, so every 15 s in FT8 and every 7.5 s in
    // FT4. That is exactly what the 2026-07-13 investigation removed from
    // cpu_stats.c and audio.c to stop the full-screen cyan flash: the ints-off
    // window delays the core-0 MIPI-DSI frame-restart ISR past the vertical
    // blanking window and the panel blanks for a frame. audio.c's heap watchdog
    // even carries the rule in a comment - "must NEVER go on this periodic path
    // (that caused the FT4 cyan flash)" - while this call sat two files away
    // doing it unconditionally, at TWICE the rate in FT4. It was simply missed
    // when the others were fixed.
    //
    // Observed by the operator on 2026-08-28 during an FT4 simulation run, with
    // internal free at 17-18 KB: below audio.c's 24 KB emergency threshold, so
    // BOTH walkers were running - its 10 s one and this 7.5 s one.
    //
    // Same treatment as audio.c: the walk is fragmentation forensics, worth a
    // one-frame blink only when the heap is nearly exhausted. Above the
    // threshold report the O(1) counters and print lblk as 0, which the log
    // format already distinguishes by the LOW! marker on the emergency line.
    size_t heap_i_min  = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024;
    size_t heap_i_lblk = 0;
    if (heap_i < FT8_SLOT_LBLK_EMERGENCY_KB)
        heap_i_lblk = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024;

    /* ⛔ THE THIRD CONSUMER of n_decoded, and the only one the OPERATOR sees.
     * It read "RX: 0 decoded" through a whole JS8 free-text conversation while
     * the messages were arriving and rendering in the pane, because a data
     * frame never increments n_decoded. The slot line and the stuck-RX reset
     * had the same root cause; this one was missed in that pass and is the
     * one that reaches the glass.
     *
     * n_js8ev covers BOTH JS8 shapes - js8ev_record() runs on the rendered
     * branch as well as the data-frame branch - so in JS8 it is always >=
     * n_decoded and is the right total. It is 0 in FT8/FT4, so the max()
     * keeps those protocols reporting exactly what they did before and no
     * protocol guard is needed. */
    int n_shown = (n_js8ev > n_decoded) ? n_js8ev : n_decoded;

    /* ⛔ AN ALTERNATE JOB GETS ITS OWN LINE AND LEAVES THE SLOT LINE ALONE.
     *
     * The slot line is the instrument: the T132 budget was measured by
     * scraping stft_ms and dec_ms out of 26140 of them (6ace379c), and a
     * second line per slot in the same format would silently double the
     * sample count and halve the apparent median. Its own keyword keeps the
     * two series separable, and makes the alternate's REAL cost - the thing
     * this change has to be judged on - directly scrapeable:
     *
     *     altslot <idx> UTC <sec> <label>: stft=<ms> dec=<ms> cand=<n> dec=<n> js8f=<n>
     *
     * It also skips ft8_status_set(): the status line says what the RX slot
     * did, and overwriting it with an alternate's count would make the glass
     * read 0 on a perfectly good primary slot. */
    /* Remember what was written, so the piece pass can tell its own line
     * from a TX or error message that replaced it - see s_rx_line above. */
    s_rx_line_n = n_shown;
    snprintf(s_rx_line, sizeof(s_rx_line), "RX: %d decoded", n_shown);
    ft8_status_set("%s", s_rx_line);

    s_cyc_valid = 1;   /* a cycle has decoded - see the flag's comment */
    ESP_LOGI(TAG,
        "slot %d UTC %lld: mon=%d off=%+dms cap=%dms stft=%dms dec=%dms cand=%d dec=%d js8f=%d dup=%d skip=%d "
        "backlog=%dpr drop=%dpr timing=%+dms/%dst applied=%+dms heap_i=%uKB(min=%uKB,lblk=%uKB) heap_p=%uKB",
        slot_idx, (long long)slot_sec, mon_idx, start_off_ms,
        cap_ms, stft_ms, dec_ms, n_cand, n_decoded, n_js8ev, n_dup, n_skipped,
        arm_backlog, drop_delta,
        s_last_timing_valid ? s_last_timing_ms : 0,
        s_last_timing_valid ? s_last_timing_stations : 0,
        s_last_timing_valid ? s_last_applied_ms : 0,
        (unsigned)heap_i, (unsigned)heap_i_min, (unsigned)heap_i_lblk, (unsigned)heap_p);
#if FT8_OSD_ORDER0
    /* Its own line, EVERY slot, zero included: the slot line's format has
     * parsers, and a line that only appears on a hit cannot tell "OSD found
     * nothing" from "OSD is not running". */
    ESP_LOGI(TAG, "slot %d OSD: %d of %d decode(s)", slot_idx, n_osd, n_decoded);
#else
    (void)n_osd;
#endif

    // When internal DRAM gets dangerously low, dump the full internal-heap
    // breakdown so we can see the consumer/fragmentation picture right before
    // the SDIO TX path (transport_drv_sta_tx -> copy_buff) starves and panics.
    // Threshold chosen above the ~17 KB seen at the crash; logs at most once per
    // crossing so it doesn't spam a healthy session.
    static bool s_heap_warned = false;
    if (heap_i < 40) {
        if (!s_heap_warned) {
            s_heap_warned = true;
            ESP_LOGW(TAG, "=== INTERNAL DRAM LOW (%uKB free, %uKB largest block) — dumping internal heap ===",
                     (unsigned)heap_i, (unsigned)heap_i_lblk);
            heap_caps_print_heap_info(MALLOC_CAP_INTERNAL);
        }
    } else if (heap_i > 60) {
        s_heap_warned = false;  // re-arm once we recover comfortably
    }

    // Stuck-decoder watchdog: cand>20 with dec=0 was meant to catch a corrupted
    // audio pipeline (bad UAC samples, IQ mode dropout, ring-buffer glitch) and
    // soft-reset it (IQ reconverge + floor reseed) instead of needing a QMX
    // power cycle. Two caveats learned the hard way:
    //  - cand is ~always 140 (noise false-positives hit the search cap every
    //    slot), so the real trigger is just "N consecutive zero-decode RX
    //    slots" - which a merely quiet band produces legitimately. Hence the
    //    long dwell (FT8_STUCK_RESET_MS) before acting (was 2 = far too twitchy).
    //  - the reset empties the decode list and briefly de-syncs IQ, so it must
    //    NOT fire mid-QSO or while transmitting: sparse RX is normal then (own
    //    TX desenses RX; the partner may be the only station on our tone), and
    //    a reset there disrupts the exchange - it was actively timing out real
    //    QSOs. Skip entirely (and reset the counter) whenever TX or a QSO is in
    //    progress.
    // Counter is static (persists across slots; this is the decode task, one
    // instance, no concurrency concern).
    /* ⭐ AND WHEN THE SOFT RESET DOES NOT HELP, SAY SO (T44).
     *
     * MEASURED 2026-10-21, scratchpad/capture-dev.txt, boot of
     * v1.20.2-2-geef9957a: this watchdog fired 37 times over six hours and
     * recovered nothing, because the fault was not in the audio pipeline - the
     * QMX had been wedged by the flash at 00:15 and was delivering no signal.
     * ZERO fires after the operator power-cycled the radio at 08:04. The
     * separation is total, so the fire count IS the discriminator and no new
     * threshold is needed.
     *
     * ⛔ EVERY OTHER INDICATOR WAS GREEN for those six hours: UAC at a rock
     * solid 48 000 pairs/s, CAT answering GP;/KS;/RG; all night, no UAC error,
     * no brownout, and the breathing "turn on the QMX" banner silent - it
     * watches the STREAM, not its content, so it cannot fire on this. 1513
     * slots, zero decodes, and the operator found out by noticing no FT8.
     *
     * ⛔ TWO LEVEL-BASED DESIGNS WERE ELIMINATED BY MEASUREMENT FIRST, so do
     * not reintroduce them:
     *   - absolute audio peak. The wedged dev unit sat at peak L 17-24, but
     *     the FIELD unit DECODES FT8 at peak L 6 (capture-field.txt), below
     *     the wedged level. Any constant that catches one false-alarms the
     *     other.
     *   - relative spread of the peak over 5 min. Wedged 0.21 median against
     *     0.23-0.26 healthy on two units. No separation at all.
     *
     * ⚠ A genuinely dead band produces the same pattern, which is why this is
     * a HINT and fires ONCE per stuck episode rather than an alarm that
     * repeats. At two fires the operator hears about it ~20 min in instead of
     * six hours in. */
    {
        static int  s_stuck_slots = 0;
        static int  s_stuck_fires = 0;    // consecutive fires with no decode between
        static bool s_stuck_told  = false;
        const char *proto = ft8_op_mode_name();
        int stuck_thresh = FT8_STUCK_RESET_MS / ft8_op_mode_slot_ms();  // 8 FT8 / 16 FT4
        bool tx_or_qso = (ft8_tx_get_status(NULL, 0, NULL) != FT8_TX_IDLE) ||
                         (ft8_qso_get_state() != FT8_QSO_IDLE);
        if (tx_or_qso || cat_user_pause_active()) {
            // Sparse RX is expected during an exchange, and GUARANTEED while
            // the operator has paused CAT to use the radio's own menu - the
            // radio stops streaming, so every slot decodes zero by design.
            s_stuck_slots = 0;   // never reset mid-exchange or mid-pause
        } else if (n_cand > 20 && n_decoded == 0 && n_js8ev == 0) {
            s_stuck_slots++;
            if (s_stuck_slots >= stuck_thresh) {
                s_stuck_fires++;
                ESP_LOGW(TAG, "%s: %d consecutive zero-decode idle RX slots "
                         "(cand=%d) — soft-resetting audio+IQ (fire %d)",
                         proto, s_stuck_slots, n_cand, s_stuck_fires);
                s_stuck_slots = 0;
                iq_balance_reset();
                audio_request_reset();

                /* The second fire is the news: the first one could be a lull,
                 * but a reset that changed nothing means the audio pipeline was
                 * never the problem. Said once, and only once, until something
                 * decodes again. */
                if (s_stuck_fires >= 2 && !s_stuck_told) {
                    s_stuck_told = true;
                    /* A FLOOR, not the elapsed time, and the wording says
                     * "over" for that reason: a QSO or a CAT pause mid-episode
                     * resets s_stuck_slots but deliberately NOT s_stuck_fires,
                     * so the real gap can be longer than fires x 10 min. */
                    int mins = (s_stuck_fires * FT8_STUCK_RESET_MS) / 60000;
                    /* ⛔ IT MUST NOT NAME A CAUSE IT CANNOT ESTABLISH.
                     *
                     * The old wording led with "The radio may not be
                     * receiving". The operator hit it on 2026-10-30 on a band
                     * that was simply dead, 21 min after a flash he had
                     * already power-cycled for, and it told him to go and
                     * power-cycle again.
                     *
                     * ⛔ THE GATE ABOVE DISCRIMINATES NOTHING, and two fixes
                     * that looked obvious were eliminated before this one:
                     *   - `n_cand > 20` was meant to mean "there is signal".
                     *     MEASURED the same evening: cand was 140, the cap, in
                     *     ALL 109 slots of a dead band. The term is always
                     *     true, so the only live condition is zero decodes -
                     *     which IS the definition of a quiet band.
                     *   - "fire only if nothing has decoded since boot" fails
                     *     on the identical case: a flash, then a dead band, is
                     *     zero decodes since boot.
                     *   - "fire only if the QMX has not re-enumerated since
                     *     boot" fails too: that boot saw RX_CONNECTED at 21.0 s
                     *     and 34.6 s and no later drop, so there was nothing to
                     *     separate.
                     *
                     * ⚠ There IS a hint in the data - the wedged window of
                     * 2026-10-21 ran 13 dB quieter (noise p50 -57.1 vs -43.8)
                     * and repeated its `zero` sample count far more often
                     * (160 distinct values in 1198 slots vs 85 in 123). That is
                     * ONE wedged episode against ONE dead evening, different
                     * bands and different nights: one paired reading, not a
                     * calibration, and this file has already eliminated two
                     * level-based designs by measurement. Do not build a
                     * detector on it. The measurement that would settle it is
                     * slotdiag through a DELIBERATE wedge - flash, wait 20 min,
                     * then power-cycle - on tonight's band and antenna.
                     *
                     * So: state the fact, put the likely reading first, and
                     * keep the power-cycle line conditional. A quiet band is
                     * the common case and leaving it receiving is the right
                     * thing to do, which the message now says outright.
                     *
                     * 256, not 224: the fixed text alone is ~196 chars and gcc
                     * sizes %d at 11, so -Werror=format-truncation refuses the
                     * smaller buffer. The mode name is on top of that.
                     * s_stuck_note (/api/status) carries the same text and was
                     * widened with it. */
                    char msg[256];
                    snprintf(msg, sizeof(msg),
                             "No %s decodes for over %d min. Most likely the band is "
                             "quiet - that is normal, leave it receiving. If you "
                             "flashed or restarted the Tab5 since the QMX was last "
                             "powered on, power-cycle the QMX.",
                             proto, mins);
                    ESP_LOGW(TAG, "%s", msg);
                    ui_toast_ms(msg, 30000);
                    snprintf(s_stuck_note, sizeof(s_stuck_note), "%s", msg);
                }
            }
        } else {
            s_stuck_slots = 0;
            /* Something decoded, so the receiver is alive: forget the episode
             * and re-arm, or a wedge later in the same session goes unreported.
             * ⚠ Gated on a real decode, NOT on reaching this branch - it is
             * also reached on a slot with cand <= 20, which a wedged radio
             * produces too. */
            if (n_decoded > 0 || n_js8ev > 0) {
                s_stuck_fires = 0;
                s_stuck_told  = false;
                s_stuck_note[0] = '\0';
            }
        }
    }

    /* EXACTLY ONCE per slot. If a message addressed to us turned up mid-list,
       the early-advance above has already run this and running it again would
       re-scan the same message and could step the state machine twice.
       ft8_qso_advance() now enforces that itself (it records the slot it last
       advanced), so this test is belt-and-braces rather than the only guard -
       which it has to be, now that the core-0 worker can early-advance too and
       these two flags are set from two different tasks. */
#ifdef FT8_DECODER_WSJTX
    const bool sub_early = r_sub.early_advanced;   /* the port may early-advance */
#else
    const bool sub_early = false;
#endif
    /* ⛔ NOT FROM THE OLD BAND. The last slot before a band hop is decoded
     * after the hop, and since 2026-11-26 the hop runs under a CQ run and
     * auto-answer. A caller heard there would be answered on the NEW band.
     * So that slot is shown and spotted (at its latched dial) but drives no
     * QSO, no robot and no Hound. The hop marks the new band before its CAT
     * write (ft8_hop.c s_own_us), microseconds after this slot's decode is
     * queued; the first decoded message takes far longer, so this check
     * cannot see the old band as current. */
    if (!ft8_hop_slot_on_current_band(slot_sec)) {
        ESP_LOGI(TAG, "slot %lld: heard before a band hop - no QSO action", (long long)slot_sec);
        ft8_screen_view_request_refresh();
        return;
    }
    if (!r_main.early_advanced && !r_worker.early_advanced && !sub_early) {
        ft8_qso_advance(slot_sec);
    } else {
        /* An early advance ran, so the state machine has already had its one
         * step this slot - but it took that step on a PARTIAL decode table,
         * and everything decoded afterwards was invisible to the pile-up and
         * to the CQ answer picker. Randy N4OPI's 2026-10-16 log: 4 of 4 slots
         * with more than one station calling him lost the later caller, one of
         * them 10 dB stronger than the station that won.
         *
         * So look again now that the list is finished. This does NOT advance
         * the machine - see ft8_qso_slot_late_look(). */
        ft8_qso_slot_late_look(slot_sec);
    }
    // Robot auto-answer: runs after advance() (so the existing machine reacts
    // first); self-gates to IDLE, so it only acts when no QSO is in progress.
    // Its ft8_qso_start() arms a reply for the next slot, which reply-on-
    // immediate-slot then fires — same fast path as a human-started pounce.
    // Fox/Hound automatic mode goes BEFORE the robot: both self-gate to IDLE, so
    // whichever runs first wins the slot, and a Fox is the rarer opportunity as
    // well as the one the operator opted into explicitly. The robot separately
    // refuses to pounce a Fox while Hound is enabled - an ordinary pounce at one
    // cannot complete, since it never QSYs.
    ft8_hound_tick(slot_sec);
    ft8_robot_tick(slot_sec);
    ft8_screen_view_request_refresh();
}

/* ---- T132: decode one alternate sub-mode out of the copied slot ---------
 *
 * Runs on the DECODE task, not the capture task - see the note at
 * s_alt_audio for the timing measurement that put it here.
 *
 * ⛔ monitor_process() ON THIS TASK IS SAFE ONLY BECAUSE THIS MONITOR OWNS
 * ITS BUFFERS. The "capture-task-only, strictly sequential" rule recorded at
 * s_shared_fft_work is a rule about the SHARED kiss-FFT config and the shared
 * STFT scratch; build_alt_monitor() deliberately gives the alternate its own,
 * because its nfft is different and the shared ones could not be lent to it
 * anyway. If anyone ever makes the alternate share them, this loop has to
 * move back onto the capture task and pay the timing cost.
 *
 * One job can carry more than one window - Turbo fits twice inside a 15 s
 * primary slot - and they are processed STRICTLY in sequence, reusing the one
 * monitor, because that is the only way one waterfall can serve both.
 */
static void decode_alt_job(worker_ctx_t *wctx, const decode_job_t *job)
{
    monitor_t *mon = s_alt_pool[job->mon_idx];
    const float *audio = s_alt_audio[job->mon_idx];
    const int audio_samples = s_alt_audio_samples[job->mon_idx];
    if (!mon || !audio) return;

    const ftx_protocol_t alt = (ftx_protocol_t)job->expect_mon;
    const decode_ctx_t dc = {
        .expect_mon  = alt,
        .expect_mode = (ftx_protocol_t)job->expect_mode,
        .rx_only     = true,
        .budget_ms   = JS8_ALT_DECODE_BUDGET_MS,
        .max_iters   = FT8_LDPC_MAX_ITERS,
    };

    const int alt_samples = ftx_protocol_slot_ms(alt) * (SR_HZ / 1000);

    for (int w = 0; w < job->alt_n && w < JS8_ALT_MAX_WINDOWS; w++) {
        /* The operator changed sub-mode while this job sat in the queue. The
         * candidate loop's own guard would catch it, but only after a full
         * STFT - and the STFT is the expensive half. */
        if (proto_for_mode() != dc.expect_mode) {
            ESP_LOGI(TAG, "alt %s: sub-mode moved - dropping the rest of this slot",
                     ftx_protocol_label(alt));
            break;
        }
        const int off = job->alt_offs[w];
        /* ⛔ BOUNDS, NOT TRUST. The offsets come from js8_alt_select() and are
         * right, but this is a read of 10 s of float out of a PSRAM buffer
         * and the cost of being wrong is a fault in another task entirely -
         * the same shape as the SLOT_SAMPLES_MAX refusal in the slot loop.
         * The mutation test in js8_alt_window_harness.c segfaulted exactly
         * here, on the first run, for exactly this reason. */
        if (off < 0 || off + alt_samples > audio_samples) {
            ESP_LOGE(TAG, "alt %s window %d at +%d runs past the %d-sample copy"
                          " - REFUSING", ftx_protocol_label(alt), w, off,
                     audio_samples);
            continue;
        }

        monitor_reset(mon);
        int64_t t_stft = esp_timer_get_time();
        for (int pos = 0; pos + mon->block_size <= alt_samples;
             pos += mon->block_size) {
            monitor_process(mon, &audio[off + pos]);
        }
        int stft_ms = (int)((esp_timer_get_time() - t_stft) / 1000);

        decode_slot(wctx, mon, &dc, job->slot_sec, job->slot_idx, job->mon_idx,
                    0 /* cap_ms: there was no capture, this is a replay */,
                    stft_ms, 0 /* start_off_ms */, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// Decode task
// ---------------------------------------------------------------------------

static void ft8_decode_task(void *arg)
{
    TaskHandle_t notify_target = (TaskHandle_t)arg;
    // Already claimed by the spawner before xTaskCreate - see there. Kept
    // (idempotent) so the flag is right whatever route started this task.
    s_decode_task_alive = true;

    // Dual-core decode helper: a 1-deep job queue + completion semaphore + a
    // worker pinned to core 0. In FT8 mode core 0 runs only the (light) UAC
    // producer / audio task (pri 5/3) and the FT8 list LVGL render, so a pri-2
    // worker uses its spare cycles without ever starving audio. If the spawn
    // fails we drop the queue and decode_slot falls back to single-core.
    TaskHandle_t worker = NULL;
    worker_ctx_t *wctx = calloc(1, sizeof(worker_ctx_t));
    if (wctx) {
        wctx->jobs   = xQueueCreate(1, sizeof(worker_job_t *));
        wctx->done   = xSemaphoreCreateBinary();
        wctx->exited = xSemaphoreCreateBinary();
        if (wctx->jobs && wctx->done && wctx->exited) {
            /* ⛔ 65536, NOT 32768 - AND THE REASON IS A CRASH, NOT A HUNCH.
             *
             * 2026-09-24, on air, mid-QSO, 22555 s of uptime:
             *     Guru Meditation Error: Core 0 panic'ed (Stack protection fault)
             *     task: ft8_dec0   MEPC=ft8_op_mode_set  RA=note_tx_slot
             * The whole board rebooted while a station was answering our CQ.
             *
             * Cause: this task had just been allowed to call ft8_qso_advance()
             * (see the worker's allow_early_advance argument). 32768 was sized
             * for DECODING ONLY. ft8_qso_advance() is a large function - it
             * puts a ~1 KB qmx_settings_t on the stack via settings_load_all()
             * and takes decode-table snapshots - and the task that has always
             * called it, ft8_task, is created with 65536. Giving the worker the
             * same call on half the stack was the defect.
             *
             * Matched to ft8_task deliberately rather than nudged upwards: the
             * two now run the same code, so they get the same budget. The stack
             * is PSRAM, where 32 KB more is nothing against ~14 MB free, and
             * the standing rule after the last stack bug is generous, not
             * incremental. The high-water mark is logged at exit so the next
             * person sizes this from a measurement instead of an argument. */
            BaseType_t wrc = xTaskCreatePinnedToCoreWithCaps(
                ft8_decode_worker_task, "ft8_dec0", 65536, wctx,
                tskIDLE_PRIORITY + 2, &worker, 0,
                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (wrc != pdPASS) {
                ESP_LOGW(TAG, "core-0 decode worker spawn failed (rc=%d); single-core decode", (int)wrc);
                worker = NULL;
            }
        }
        if (!worker) {
            if (wctx->jobs)   vQueueDelete(wctx->jobs);
            if (wctx->done)   vSemaphoreDelete(wctx->done);
            if (wctx->exited) vSemaphoreDelete(wctx->exited);
            free(wctx);
            wctx = NULL;
        }
    }

    ESP_LOGI(TAG, "decode task ready (core %d, dual-core=%s)",
             xPortGetCoreID(), worker ? "yes" : "no");

    while (true) {
        decode_job_t job;
        QueueHandle_t q = s_decode_queue;
        if (q == NULL) break;   // queue torn down (shutdown) — exit cleanly, never xQueueReceive(NULL)
        if (xQueueReceive(q, &job, pdMS_TO_TICKS(500)) != pdTRUE) {
            if (!s_ft8_running) break;
            continue;
        }
        if (job.mon_idx < 0) break;     // termination sentinel from capture task
        if (job.pool) {
            /* T132: an alternate sub-mode, RECEIVE ONLY. It deliberately does
             * NOT touch s_decode_jobs_done - that counter is one half of the
             * hold-for-decode TX gate (see FT8_TX_HOLD_DEADLINE_MS), paired
             * with s_decode_jobs_queued, which the capture task does not bump
             * for an alternate either. Counting it there would make our own
             * transmission wait on a decode that can never change what we are
             * about to send. */
            decode_alt_job(wctx, &job);
            s_alt_busy[job.mon_idx] = false;
            continue;
        }
        {
            const decode_ctx_t dc = {
                .expect_mon  = (ftx_protocol_t)job.expect_mon,
                .expect_mode = (ftx_protocol_t)job.expect_mode,
                .rx_only     = false,
                .budget_ms   = FT8_DECODE_BUDGET_MS,
                /* ⛔ FT4's own iteration count, picked HERE from the job's own
                 * protocol rather than read off s_pool_proto inside the
                 * candidate loop. Same value as before; it just no longer
                 * depends on a global that an alternate job would make lie. */
                .max_iters   = (job.expect_mon == (uint8_t)FTX_PROTOCOL_FT4)
                                   ? FT4_LDPC_MAX_ITERS : FT8_LDPC_MAX_ITERS,
            };
            decode_slot(wctx, s_mon_pool[job.mon_idx], &dc, job.slot_sec, job.slot_idx,
                        job.mon_idx, job.cap_ms, job.stft_ms, job.start_off_ms,
                        job.arm_backlog, job.drop_delta);
        }
        s_buf_busy[job.mon_idx] = false;   // hand the monitor back to the pool
        // Open the hold-for-decode gate ONLY here, after decode_slot() has
        // fully returned - by then ft8_qso_advance() has run and (on progress)
        // replaced the ARMED request with the fresh message.
        s_decode_jobs_done++;
#if FT8_WSX_PIECES
        /* HERE and not in decode_slot: the gate above is open, so the TX hold
         * never waits for this pass. */
        wsx_piece_pass(job.slot_sec);
#endif
    }

    // Stop the core-0 worker (blocked on its queue): send a NULL sentinel, then
    // JOIN — wait for the worker to actually reach its park (it gives
    // ctx->exited first) before deleting the queue/semaphore and returning.
    // The old code waited a FIXED 50 ms, which was not enough if the worker was
    // still holding a job pointer into this task's stack: freeing the stack out
    // from under it caused a "Load address misaligned" panic on FT8 exit. The
    // worker is idle here (decode_slot always joins on the done semaphore before
    // returning), so this normally returns in well under a millisecond; the
    // generous bound only guards a pathological in-flight decode.
    if (wctx) {
        worker_job_t *sentinel = NULL;
        xQueueSend(wctx->jobs, &sentinel, pdMS_TO_TICKS(1000));
        if (xSemaphoreTake(wctx->exited, pdMS_TO_TICKS(12000)) == pdTRUE) {
            /* The worker has finished and parked, so free its PSRAM stack
             * before the context it was reading from (#279). On a TIMEOUT we
             * deliberately do NOT reap - the same reasoning as the ctx leak
             * below, and vTaskDeleteWithCaps on a task that is still working
             * would be the use-after-free we are avoiding. */
            reap_pending_tasks();
            vQueueDelete(wctx->jobs);
            vSemaphoreDelete(wctx->done);
            vSemaphoreDelete(wctx->exited);
            free(wctx);
        } else {
            // The worker may still be alive holding this context - deleting
            // it now is the use-after-free/assert path (Dennis WN4FLA's
            // crash class). Leak it deliberately: ~few hundred bytes, only
            // on a pathological join timeout, and a leak beats a reboot.
            ESP_LOGW(TAG, "worker join timed out - LEAKING worker ctx (crash-safe)");
        }
        wctx = NULL;
    }

#if FT8_WSX_PIECES
    /* Hand the piece pass's PSRAM back to the other modes. s_pc_full stays
     * true so nothing can copy into the freed buffer; ft8_task clears it. */
    s_pc_full = true;
    s_pc_plan.ready = false;
    wsx_piece_release();
#endif
    ESP_LOGI(TAG, "decode task exiting");
    s_decode_task_alive = false;
    if (notify_target) xTaskNotify(notify_target, 1, eSetBits);
    task_park_and_reap();
}

// ---------------------------------------------------------------------------
// Capture task
// ---------------------------------------------------------------------------

static void ft8_task(void *arg)
{
    (void)arg;
    // Already set by ft8_self_test() BEFORE xTaskCreate - see the comment there.
    // Kept (idempotent) so the flag is still correct if this task is ever
    // started by some other route.
    s_ft8_task_alive = true;

#if FT8_OSD_ORDER0
    /* ⛔ WITHOUT THIS THE FLAG IS A SILENT NO-OP. ft8_osd_order0() returns
     * false until the generator table is built, so every candidate would
     * simply fail as before and the build would look like OSD bought nothing.
     *
     * HERE and not lazily inside the decoder: the table is shared mutable
     * state and both FT8 decode halves run concurrently on two cores. This
     * runs once, on this task, before any decode is queued. Idempotent. */
    ft8_osd_init();
    ESP_LOGI(TAG, "OSD order 0 enabled (max ndis %d)", FT8_OSD_MAX_NDIS);
#endif

    ft8_status_set("Waiting for QMX...");
    ESP_LOGI(TAG, "waiting for CAT (QMX USB + Q9 1; handshake)...");
    wait_for_cat_ready();

    // Query the QMX's RTC first so we have a working time source even with
    // no WiFi (POTA). Whether it's actually USED is decided inside
    // time_sync_notify_qmx() - SNTP wins whenever WiFi is up and has
    // synced, since the QMX's onboard RTC is no more accurate than that and
    // (on a plain, non-GPS QMX) drifts freely. Report whichever source is
    // truly authoritative, not just "the CAT query worked".
    ft8_status_set("Getting time from QMX...");
    bool applied_from_qmx = false;
    if (set_time_from_qmx_rtc(&applied_from_qmx)) {
        if (applied_from_qmx) {
            ft8_status_set("Time from QMX GPS/RTC");
            ESP_LOGI(TAG, "time set from QMX RTC/GPS");
        } else {
            ft8_status_set("Time from SNTP (WiFi)");
            ESP_LOGI(TAG, "QMX RTC query OK but SNTP already authoritative - kept SNTP time");
        }
    } else {
        // QMX RTC unavailable (TM; not supported or no response) - fall back to SNTP.
        ft8_status_set("Waiting for SNTP sync...");
        ESP_LOGW(TAG, "QMX RTC query failed - waiting for SNTP (up to %d ms)",
                 SNTP_WAIT_TIMEOUT_MS);
        if (!wait_for_sntp(SNTP_WAIT_TIMEOUT_MS)) {
            ESP_LOGE(TAG, "No time source (no QMX GPS/RTC, no SNTP) - check WiFi/QMX");
            ft8_status_set("No time source - check WiFi/QMX");
            /* Every other exit clears this; this one did not, so a boot with no
             * time source left the flag true for ever with no task behind it -
             * FT8 dead for the session AND the respawn watchdog refusing to
             * retry, which is precisely what the spawner's comment warns of. */
            s_ft8_task_alive = false;
            task_park_and_reap();
            return;
        }
    }

    // Capture scratch (decimated 12 kHz audio, reused every slot) + monitor
    // pool. The scratch is sized for the LONGEST slot (SLOT_SAMPLES_MAX) and shared by
    // FT4 (90000, fits inside). The pool is built for the CURRENT sub-mode; the
    // slot loop rebuilds it on an FT8<->FT4 toggle (reinit_pool_if_mode_changed).
    // s_mon_pool/s_cap_scratch are zeroed statics, so a partial-alloc frees clean.
    /* ⛔ RETRIED, BECAUSE THE PAGE WE JUST LEFT MAY STILL HOLD THE MEMORY.
     *
     * Switching WSPR -> FT8 asks for this scratch while wspr_rx is still
     * holding 11.25 MB: wspr_rx_stop() only sets a flag, and its loop frees on
     * its next pass - about 2.6 s later, measured. FT8 asked 147 ms after the
     * mode changed, failed, and deleted itself.
     *
     * ⛔ AND THE RECOVERY WAS WORSE THAN THE FAULT. The respawn watchdog then
     * retried once a SECOND for ever, and by then FT8's own entry had taken
     * ~34 KB of internal heap it never gave back - so every retry failed on
     * the TCB (`failed to spawn ft8_task (rc=0)`) with internal free at 4 KB
     * and a 0 KB largest block. The device was left degraded, which on this
     * board is the state that also breaks TLS, USB endpoint allocation and SD.
     *
     * The mirror of this exists in wspr_rx_task and was fixed a day earlier;
     * fixing one direction and not asking about the other is what let this
     * through. The memory genuinely arrives - wait for it.
     *
     * ⛔ AND WAIT FOR ALL OF IT, NOT JUST THE FIRST ALLOCATION. This loop used
     * to retry only the scratch, on the reasoning that it is the biggest single
     * block. It is - but it is not the whole bill. On 2026-09-11 the scratch
     * (720 KB) fitted into ~900 KB while WSPR was still releasing, the monitor
     * pool then could not, and the unchecked waterfall crashed the device (see
     * build_monitor_pool). So the WHOLE set is retried: a partial pool is freed
     * and the attempt repeated once the previous page has let go. */
    bool pool_ok = false;
    int  charged = 0;        /* iterations with nothing visibly holding it */
    for (int waited = 0;
         charged < FT8_ALLOC_TRIES && waited < FT8_ALLOC_MAX_WAIT_TRIES;
         waited++) {
        if (!s_cap_scratch)
            s_cap_scratch = heap_caps_malloc(SLOT_SAMPLES_MAX * sizeof(float), MALLOC_CAP_SPIRAM);
        if (s_cap_scratch && build_monitor_pool(proto_for_mode())) { pool_ok = true; break; }
        free_monitor_objects();                    /* partial pool; scratch kept */
        /* The holder we can name - see FT8_ALLOC_MAX_WAIT_TRIES. */
        if (!wspr_rx_running()) charged++;
        if (waited == 0)
            ESP_LOGW(TAG, "capture buffers not available yet (%u KB PSRAM free) - "
                          "waiting for the previous page to release",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        if (ui_mode_get() != UI_MODE_FT8) break;   /* left again while waiting */
        vTaskDelay(pdMS_TO_TICKS(FT8_ALLOC_WAIT_MS));
    }
    if (!pool_ok) {
        ESP_LOGE(TAG, "PSRAM alloc for the capture pool failed (%u KB free)",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        free_capture_pool();
        s_ft8_task_alive = false;
        task_park_and_reap();
        return;
    }

    s_decode_queue = xQueueCreate(DECODE_QUEUE_DEPTH, sizeof(decode_job_t));
    if (!s_decode_queue) {
        ESP_LOGE(TAG, "failed to create decode queue");
        free_capture_pool();
        s_ft8_task_alive = false;
        task_park_and_reap();
        return;
    }

    // Spawn decode task, passing our handle so it can notify us on exit.
    s_ft8_running = true;
    // Same defect as #199, second instance: this flag used to be set as
    // ft8_decode_task's first statement, so it meant "the decode task has begun
    // RUNNING" while ft8_self_test()'s guard needs "a decode task EXISTS". Both
    // tasks are tskIDLE_PRIORITY + 1 - the lowest on the board - so the gap
    // between creating one and its first slice is routinely long.
    //
    // The dangerous ordering is real: with the flag still false, ft8_task could
    // exit and clear s_ft8_task_alive, the 1 Hz respawn watchdog would spawn a
    // fresh ft8_task, BOTH guards would pass, and the new instance would run
    // alongside an orphaned decode task - which is precisely the overlap the
    // guard exists to refuse (Dennis WN4FLA's crash). Claim it before creating.
    s_decode_task_alive = true;
    BaseType_t rc = xTaskCreatePinnedToCoreWithCaps(
        ft8_decode_task, "ft8_dec", 65536,
        xTaskGetCurrentTaskHandle(),
        tskIDLE_PRIORITY + 1, NULL, 1,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "failed to spawn ft8_decode_task (rc=%d)", (int)rc);
        s_decode_task_alive = false;   // release, or FT8 never starts again
        s_ft8_running = false;
        vQueueDelete(s_decode_queue);
        s_decode_queue = NULL;
        free_capture_pool();
        s_ft8_task_alive = false;
        task_park_and_reap();
        return;
    }

    ESP_LOGI(TAG, "entering continuous slot loop (pooled, time-budgeted decode)");

    // Callsign hash table: create (first FT8 entry only) and seed our own
    // call. Nonstandard-call messages (i3=4) carry OUR call as a 12-bit hash
    // - without our own call in the table, a special-call station's answer
    // decodes as "<...> THEIRCALL" and is never recognised as addressed to us.
    ft8_hash_init();
    {
        qmx_settings_t id_cfg;
        settings_load_all(&id_cfg);
        if (id_cfg.my_callsign[0]) ft8_hash_seed(id_cfg.my_callsign);
    }

    // Fresh gate state for this ft8_task instance (the counters are static and
    // a previous instance may have torn down mid-flight).
    s_decode_jobs_queued = 0;
    s_decode_jobs_done   = 0;
#if FT8_WSX_PIECES
    s_pc_full = false;      /* left true by the last decode task's release */
#endif

    int slot_idx = 0;
    struct timeval tv_init;
    gettimeofday(&tv_init, NULL);
    int64_t now_ms_init   = (int64_t)tv_init.tv_sec * 1000 + tv_init.tv_usec / 1000;
    int     period_ms_init = ftx_protocol_slot_ms(proto_for_mode());
    int64_t last_boundary_ms = (now_ms_init / period_ms_init) * period_ms_init;

    while (ui_mode_get() == UI_MODE_FT8) {
        // Rebuild the monitor pool if the operator toggled FT8<->FT4 since the
        // last slot. Done at the top, before claiming a buffer, so the pool is
        // settled for this whole slot.
        reinit_pool_if_mode_changed();
        /* ⛔ ASKED PER PROTOCOL, NOT PER BOOL. This was
         *     is_ft4 ? FT4_SLOT_MS : FT8_SLOT_MS
         * which gave every JS8 submode FT8's 15 s. Turbo's slot is 6 s, so the
         * capture loop would have waited for the wrong boundary, captured 15 s
         * of a 6 s cycle and transmitted into somebody else's slot. */
        ftx_protocol_t sproto = (ftx_protocol_t)s_pool_proto;
        int    period_ms = ftx_protocol_slot_ms(sproto);
        int    slot_samples = period_ms * (SR_HZ / 1000);   // 72000 (Turbo) .. 360000 (Slow)
        /* ⛔ THE ONE PLACE THE BUFFER AND THE CAPACITY MEET, so it is the one
         * place that can check they agree. s_cap_scratch holds
         * SLOT_SAMPLES_MAX floats and dsp_ft8_capture_begin() is trusted with
         * whatever count it is given - it has no idea how big dst is. When
         * those two disagreed (JS8 Slow's 360000 against a buffer of 180000)
         * the decimator wrote 720 KB past the end and the crash landed in a
         * different task entirely, with no connection to this line visible
         * anywhere. Refuse loudly instead: a protocol that does not fit must
         * not capture at all. */
        /* T132: the alternate sub-mode monitor. After the SLOT_SAMPLES_MAX
         * refusal below would be too late - that branch `continue`s - so it
         * goes here, where `slot_samples` is known and the pool for this
         * protocol is already settled. Costs one settings read per slot. */
        reinit_alt_if_changed(sproto, slot_samples);

        if (slot_samples > SLOT_SAMPLES_MAX) {
            ESP_LOGE(TAG, "%s needs %d samples/slot but the capture scratch holds "
                          "%d - REFUSING to capture. Raise SLOT_SAMPLES_MAX.",
                     ftx_protocol_label(sproto), slot_samples, SLOT_SAMPLES_MAX);
            ft8_status_set("%s unsupported - capture buffer too small",
                           ftx_protocol_label(sproto));
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        // FT4 TX is implemented in ft8_tx.c and DOES key a connected radio.
        // ⚠ This comment used to say FT4 was "force-routed through the
        // simulation interlock ... never let an FT4 burst reach a connected
        // QMX". That interlock does not exist: ft8_tx_run()'s `sim` is
        // settings' sim_mode_en and nothing else, and CLAUDE.md records real
        // FT4 QSOs completed on air. The claim was left behind when FT4 TX was
        // enabled. Corrected 2026-08-09 - do not rely on a protocol-based TX
        // safety boundary here or in ft8_tx.c, because there isn't one.

        ESP_LOGI(TAG, "slot %d: waiting for next %s boundary...", slot_idx,
                 ftx_protocol_label((ftx_protocol_t)s_pool_proto));
        int64_t boundary_ms = wait_for_slot_boundary_ms(last_boundary_ms, period_ms);
        last_boundary_ms = boundary_ms;
        int64_t slot_sec = boundary_ms / 1000;   // whole-second slot id (record/aging)
        /* A band hop the gap before this boundary could not take (our own CQ
         * ended too late): take it now, before the latch and the TX check, so
         * this slot's CQ and capture are on the new band. No-op otherwise. */
        ft8_hop_run_at_boundary(boundary_ms);
        /* The dial THIS slot is captured on. Decodes land after the boundary,
         * and after a band hop the radio is already elsewhere - every spot and
         * band lookup for this slot reads the latch, not cat_get_frequency().
         * ft8_hop_dial_now(), not cat_get_frequency(): the FA poll confirms a
         * hop about a second later, so the first slot after a hop would be
         * latched on the OLD band. */
        ft8_slot_dial_latch(slot_sec, ft8_hop_dial_now());

        /* ⭐ TWO MARKS, ONE CLOCK - so a late key-down can be ATTRIBUTED.
         *
         * JS8 on 2026-10-09 went ACTIVE at +169 ms and +495 ms into the slot,
         * against FT8's measured +14 ms, and neither DT-follow nor the
         * late-fire rescue had fired. "going ACTIVE (+N ms)" in ft8_tx.c was
         * the FIRST timestamp anyone took, and by then the time was already
         * spent - one anchor cannot say where it went.
         *
         * These two say it. `woke` is how late this task got the boundary at
         * all (scheduling, or the previous slot's work overrunning); the delta
         * to the TX check is what this loop then does before it can key. Both
         * are gettimeofday against the same clock that defines boundary_ms,
         * which is the whole point - subtracting marks from different phases
         * is how a 60x-wrong "884 ms baseline" was once derived here. */
        int64_t woke_ms;
        {
            struct timeval tv_w;
            gettimeofday(&tv_w, NULL);
            woke_ms = (int64_t)tv_w.tv_sec * 1000 + tv_w.tv_usec / 1000;
        }

        ft8_tx_request_t txreq;
        // Hold-for-decode gate (see FT8_TX_HOLD_DEADLINE_MS): a TX is due this
        // slot, but the previous RX slot's decode is still in flight and the
        // QSO machine is mid-exchange - the decode's result (the partner's
        // reply) will replace the armed message ~1.7 s from now. Don't fire
        // the stale one at the boundary; fall into the RX branch below and let
        // the reply-on-immediate-slot poll fire the FRESH message once
        // ft8_qso_advance() has run (or the deadline passes). FT8-only, same
        // as the late-TX path itself.
        /* ⭐ FT4 TOO, and the exclusion was over-cautious (Gyula HA3HZ).
         *
         * His report is precisely what this gate exists to prevent: "with FT4,
         * when the decoded response appeared, my message had already been
         * transmitted, so it was sent out repeatedly" - and the partner gives up
         * and answers someone else. The fix was written for exactly that in
         * v1.0.0 and then switched off for the mode he uses, on the assumption
         * that a 7.5 s slot has no room to wait.
         *
         * The arithmetic says otherwise:
         *     FT8  15.0 s slot - 12.64 s burst (79 x 160 ms) = 2.36 s of room
         *     FT4   7.5 s slot -  5.04 s burst (105 x 48 ms) = 2.46 s of room
         * FT4 has MORE room, not less, because its burst shrinks faster than its
         * slot does. The existing 2300 ms deadline is that room minus a margin,
         * and it is comfortably safe for both.
         *
         * Safe by construction either way: if the decode has not landed by the
         * deadline the armed message fires anyway, so the worst case is exactly
         * today's behaviour - a repeat - and never a skipped slot.
         *
         * ⚠ HONEST LIMIT: an FT4 decode measures ~2.3 s, which is right at the
         * deadline, so this will help on the faster slots and do nothing on the
         * slower ones. It is not a promise that the repeat disappears. */
        /* ⛔ THE HOLD AND THE FIRE MUST AGREE ON WHICH PROTOCOLS THEY COVER.
         * v1.10.2 shipped with the hold enabled for FT4 (the #295 fix) while the
         * late-fire path below still carried its own `!is_ft4`. So an FT4 burst
         * was held at the boundary and then NEVER fired: FT4 stopped
         * transmitting altogether, on CQ and on a reply alike, with the slot
         * countdown running normally - reported within hours by Gyula HA3HZ.
         *
         * `ft8_qso_is_busy()` is true throughout a CQ run, which is why calling
         * CQ was hit and not just replies.
         *
         * One flag now drives BOTH, so the gate cannot be half-removed again.
         * Holding a burst that nothing is allowed to fire is the whole bug. */
        /* Both gates come from ft8_slot_gate.c, which is portable and
         * host-tested (test/ft8_slot_gate_harness.c, 9/9 mutations caught).
         * They share ONE ft8_gate_late_fire_enabled(), so the pair can no
         * longer be half-removed - which is exactly what broke FT4 transmit in
         * v1.10.2 and what the harness's first test now forbids.
         *
         * The three inputs are evaluated in the same short-circuit ORDER as
         * before: the two accessors are side-effect-free peeks, but reading
         * them only when needed keeps this off the hot path. */
        ft8_gate_boundary_t bgate = {
            .protocol         = sproto,
            .decode_in_flight = (s_decode_jobs_done != s_decode_jobs_queued),
            .qso_busy         = false,
            .tx_would_run     = false,
        };
        if (bgate.decode_in_flight) {
            bgate.qso_busy = ft8_qso_is_busy(NULL, 0);
            if (bgate.qso_busy) bgate.tx_would_run = ft8_tx_slot_would_run(boundary_ms);
        }
        bool hold_for_fresh = ft8_gate_should_hold(&bgate);
        /* ⛔ A HOLD IS ONLY RELEASED FROM INSIDE THE CAPTURE (Randy N4OPI,
         * 2026-12-03). The late-fire poll that fires a held request runs in
         * the RX capture below. When every monitor is still decoding, or a
         * sub-mode rebuild is draining the pool, that capture is skipped with
         * `continue` - and the held request was dropped with no line saying
         * so. With decodes at 22-35 s on a 15 s slot this happened on every
         * TX slot: the report stayed ARMED for six cycles and never keyed.
         * A decode that is a whole slot behind cannot land inside the hold
         * deadline anyway, so fire at the boundary: it is what the deadline
         * backstop would have sent. */
        if (hold_for_fresh && (s_pool_quiesce || find_free_buffer() < 0)) {
            hold_for_fresh = false;
            ESP_LOGW(TAG, "slot %d: TX due, decoder a whole slot behind - not holding, "
                          "nothing could release the hold", slot_idx);
        }
        if (hold_for_fresh)
            ESP_LOGI(TAG, "slot %d: TX due but previous slot still decoding - holding for fresh reply",
                     slot_idx);
        // Pass boundary_ms (exact, undistorted) not slot_sec - see the
        // ft8_tx_should_run_this_slot doc comment for why the whole-second
        // truncation breaks FT4 parity.
        // Set when this slot was spent transmitting. An ABORTED burst hands the
        // rest of its slot back, and we fall through to the normal RX capture
        // below rather than sitting idle until the next boundary (#136).
        bool slot_used_by_tx = false;
        /* ⛔ NEVER KEY A BURST THAT CANNOT FIT ITS SLOT (Randy N4OPI, 2026-12-03).
         * This loop can reach a boundary seconds after it passed: in his logs
         * the inline early decode took up to 19.8 s (busy 20 m, 39 decodes),
         * and wait_for_slot_boundary_ms() then hands back a boundary that is
         * already in the past. Nothing here checked how late that was, so
         * bursts keyed at up to +11.1 s, ran 12.6 s into the partner's slot,
         * and no exchange completed - "late to start and late to stop". The
         * late-fire path below always had this limit; this one did not. A
         * request left ARMED goes out on its next slot, as after any miss. */
        bool boundary_too_late = false;
        {
            struct timeval tv_l;
            gettimeofday(&tv_l, NULL);
            int64_t late_ms = (int64_t)tv_l.tv_sec * 1000 + tv_l.tv_usec / 1000 - boundary_ms;
            if (late_ms > ft8_gate_reply_window_ms(sproto)) {
                boundary_too_late = true;
                if (ft8_tx_slot_would_run(boundary_ms))
                    ESP_LOGW(TAG, "slot %d: reached the boundary +%lld ms late (limit %d ms) - "
                                  "not keying this slot, the burst would overrun it",
                             slot_idx, (long long)late_ms, ft8_gate_reply_window_ms(sproto));
            }
        }
        /* The second mark. Only printed when a burst is actually about to go
         * out, so it costs nothing on an RX slot and cannot swamp the link. */
        if (!hold_for_fresh && !boundary_too_late &&
            ft8_tx_should_run_this_slot(boundary_ms, &txreq)) {
            {
                struct timeval tv_c;
                gettimeofday(&tv_c, NULL);
                int64_t check_ms = (int64_t)tv_c.tv_sec * 1000 + tv_c.tv_usec / 1000;
                ESP_LOGI(TAG, "slot %d TX path: woke +%lld ms, TX check +%lld ms "
                              "(loop spent %lld ms), hold=%d decode_in_flight=%d",
                         slot_idx,
                         (long long)(woke_ms - boundary_ms),
                         (long long)(check_ms - boundary_ms),
                         (long long)(check_ms - woke_ms),
                         (int)hold_for_fresh, (int)bgate.decode_in_flight);
            }
            ft8_status_set("TX: %s", txreq.display_text);
            note_tx_slot(slot_sec, (int)(boundary_ms / period_ms));
            ft8_tx_run(&txreq);   // blocks ~12.7 s; always restores RX before returning
            ft8_qso_on_tx_complete();  // re-arm the current outgoing message
            ft8_screen_view_request_refresh();
            slot_used_by_tx = true;

            // Cancelled early? Listen to what is left. Roy KI0ER's point: what
            // we hear in the remainder is perfectly valid data for the tone
            // occupancy map, even though it is only part of a slot - and the
            // alternative is a window we transmitted into for half a second and
            // then learned nothing from.
            //
            // No second capture path is needed: the FT8 pre-ring runs
            // CONTINUOUSLY in FT8 mode (dsp.c fills it every window regardless
            // of what this task is doing), so the ordinary RX branch below,
            // which already backfills from the boundary, reconstructs the slot -
            // including the fraction we were keyed for. That is the same
            // machinery the late-arm case uses; it is not a new one.
            //
            // Only worth it if enough of the slot remains for a signal to still
            // decode: FT8's payload is ~12.6 s of a 15 s slot, so a late abort
            // leaves nothing but the tail. The threshold is deliberately
            // generous rather than clever - a wasted capture costs one monitor
            // from the pool and nothing else.
            int ab_ms = ft8_tx_last_abort_ms();
            if (ab_ms >= 0 && ab_ms <= (period_ms / 3)) {
                slot_used_by_tx = false;
                ESP_LOGI(TAG, "slot %d: TX aborted %d ms in - listening to the rest of the slot",
                         slot_idx, ab_ms);
                ft8_status_set("TX cancelled - listening");
            } else {
                ft8_status_set("TX done - waiting for next slot");
            }
            /* Band hop after a TX slot. Since 2026-11-26 the hop runs under a
             * CQ run, and with CQ on ODD the last slot of a stay is our own
             * burst: no capture follows, so the call after the capture below
             * never runs for it. The burst has ended (ft8_tx_run returned) and
             * RX is restored; the lead check in ft8_hop_run() still applies. */
            if (slot_used_by_tx) ft8_hop_run(boundary_ms + period_ms);
        }
        if (!slot_used_by_tx) {
            // RX this slot. We capture every non-TX slot, including the
            // parity opposite an armed TX: with ping-pong decode a capture is
            // exactly one slot long (15 s) and ends right on the next
            // boundary, so the armed burst still fires on time - and capturing
            // the opposite slot is the only way to hear the station we're
            // working (they transmit on the slot opposite ours). Skipping it
            // would make CQ-replies and QSO responses invisible.
            /* A sub-mode rebuild is waiting for the queue to drain: claim
             * nothing, so the decodes in flight are the last ones. */
            if (s_pool_quiesce) {
                ft8_status_set("RX: switching sub-mode...");
                slot_idx++;
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            int bi = find_free_buffer();
            if (bi < 0) {
                // All monitors in flight: the decoder has fallen behind (a run of
                // very busy slots). Skip this capture rather than overwrite a
                // waterfall still being decoded. The decode budget makes this
                // rare and self-correcting; log it so a persistent backlog shows.
                ESP_LOGW(TAG, "slot %d: all %d monitors busy - decoder behind, skipping slot",
                         slot_idx, FT8_NUM_BUFFERS);
                ft8_status_set("RX: decoder catching up...");
                slot_idx++;
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            s_buf_busy[bi] = true;
            monitor_t *mon = s_mon_pool[bi];
            monitor_reset(mon);

            /* ⛔ ONLY UNTIL THE FIRST CYCLE HAS DECODED.
             *
             * This write and the decode task's count are the SAME single
             * slot, and they land within a few hundred ms of each other every
             * slot - whichever writes last owns the line for the next 15 s.
             * MEASURED on bench1 2026-11-22 from the status-change log: of 32
             * counts, the median survived 214 ms before this line replaced
             * it, the shortest 9 ms. That is what the operator saw - "two
             * 'RX: xx decoded' during one cycle, then next cycle none, only
             * RX: capturing...". The pattern looked random because it is a
             * race, not a rule.
             *
             * Once a cycle has decoded, the count IS the liveness signal: it
             * changes every slot, and it carries a number worth reading.
             * "capturing..." carried neither. It is still shown before the
             * first decode, which is the only time it says something the
             * count cannot. */
            if (s_cyc_valid == 0) ft8_status_set("RX: capturing...");
            // Capture-start offset from the UTC slot boundary. Should stay ~0;
            // if it climbs ~0.2 s/slot the capture window is drifting off the
            // FT8 timing grid (the ~3-min decode-death bug). Self-anchors: it's
            // remeasured every slot from gettimeofday, so a small overrun past
            // the boundary doesn't accumulate.
            struct timeval tv_cap;
            gettimeofday(&tv_cap, NULL);
            int64_t now_ms_cap = (int64_t)tv_cap.tv_sec * 1000 + tv_cap.tv_usec / 1000;
            int start_off_ms = (int)(now_ms_cap - boundary_ms);
            // Cap the capture at the next UTC slot boundary so the window stays
            // anchored to the protocol's timing grid (period_ms = 15000 FT8 /
            // 7500 FT4). Without this the window slides ~0.2 s/slot (capture
            // takes a touch over a slot) and decoding dies after a few min; the
            // finalize step zero-pads any shortfall.
            int ms_to_boundary = period_ms - start_off_ms;
            if (ms_to_boundary < 2000)                  ms_to_boundary = 2000;
            if (ms_to_boundary > (int)SLOT_TIMEOUT_MS)  ms_to_boundary = SLOT_TIMEOUT_MS;

            // Early-decode cut point (see FT8_RX_LATENCY_GUARD_MS). Stop
            // capturing once the signal has ended plus a guard, so the decode
            // runs and arms the fresh reply in time to fire at dt~=0. The
            // capture buffer stays full-size (begin() got slot_samples);
            // finish() zero-pads the tail we skipped, so the decoder sees a
            // shorter but otherwise normal waterfall and bounds-checks against
            // wf.num_blocks. Both protocols; full-slot when the toggle is off
            // and nothing is pending, for max band yield.
            int cap_target = slot_samples;
            // Early-cut whenever a QSO is running OR a reply is merely ARMED
            // (a hand-tapped Transmit/pounce that hasn't fired yet): both mean
            // the partner's next message must decode BEFORE the boundary so the
            // fresh reply can arm and fire at DT~0. The armed case is what lets
            // a manual exchange land on-beat instead of a cycle late.
            //
            // With ft8_early_decode ON (default) the cut ALSO runs during plain
            // monitoring, so EVERY decode surfaces before the boundary the way
            // WSJT-X does - this is what makes a COLD pounce (first reply to a
            // fresh CQ) able to fire in its own slot instead of a cycle later.
            // The trade-off is weak/late-station yield: capture stops at
            // period-RESERVE (~13.2 s), so a station transmitting late enough
            // that its tail lands past that point (our ~560 ms RX latency eats
            // into the margin) can be clipped and miss decoding. Operator-
            // toggleable so it can be turned off if a given band's yield suffers.
            qmx_settings_t cut_cfg;
            settings_load_all(&cut_cfg);
            bool want_early_cut = ft8_qso_is_busy(NULL, 0) ||
                                  (ft8_tx_get_status(NULL, 0, NULL) == FT8_TX_ARMED) ||
                                  cut_cfg.ft8_early_decode ||
                                  /* A band hop at the end of this slot needs
                                   * the gap the early cut makes: the burst
                                   * ends at 12.64 s, so nothing is lost. */
                                  ft8_hop_due(boundary_ms + period_ms);
            if (want_early_cut) {
                /* ⛔ FT4 WAS EXCLUDED FOR NO STATED REASON, and it needed this
                 * MORE than FT8 did.
                 *
                 * 3c6bcf8 wrote "FT8-only" with no obstacle given - Steve N0SZ
                 * had reported it on FT8 and the fix was scoped to his mode.
                 * Meanwhile FT4's own arithmetic was the worse of the two: the
                 * burst ends at 5040 ms of a 7500 ms slot, so 2460 ms of dead
                 * tail was captured before the decode could even be queued.
                 * Decode then takes ~2 s, landing ~2000 ms into the next slot
                 * against a hold deadline of 2060 ms. Every FT4 reply was
                 * arriving within 60 ms of missing its slot - a structural
                 * one-cycle-late risk, not bad luck.
                 *
                 * Cutting at 5600 ms queues the decode 1900 ms earlier, which
                 * lands it ~100 ms into the next slot instead of ~2000.
                 *
                 * Safe by the same mechanism FT8 already relies on: a short
                 * capture simply yields a shorter waterfall. monitor_process()
                 * counts the blocks it stored into wf.num_blocks, and every
                 * access in ft8_lib's decode.c bounds-checks against it -
                 * including the FT4 sync branches. Nothing assumes a full
                 * 156-block slot. capture_finish() zero-pads the skipped tail.
                 *
                 * ⚠ FT4 is the thing this project has broken before by
                 * half-removing a gate. This removes the gate WHOLE: there is
                 * now one code path, one guard constant and one operator
                 * toggle for both protocols. */
                int cut = (ft8_gate_burst_ms(sproto) + FT8_RX_LATENCY_GUARD_MS)
                          * (SR_HZ / 1000);
                if (cut > slot_samples) cut = slot_samples;   // guard exceeds the tail
                if (cut < slot_samples) cap_target = cut;     // else: no early cut
            }

            // Streaming STFT: arm capture, then FFT each symbol block (1920 @ FT8,
            // 576 @ FT4) the instant it lands, so the waterfall is fully built by
            // the time the signal ends. The STFT cost overlaps capture instead of
            // being paid in the post-slot decode window.
            int64_t t0 = esp_timer_get_time();
            // Diag: ring backlog about to be discarded by the arm-time flush
            // (this is the accumulated latency that was time-shifting later
            // captures), and a per-slot drop counter snapshot. Both logged in
            // the per-slot decode line so the cliff is directly observable.
            int arm_backlog = (int)audio_ring_backlog_pairs();
            uint32_t drop_before = audio_get_dropped_total();
            // Backfill the boundary->arm gap from the continuous pre-ring: the
            // slot's opening audio (incl. the Costas sync array) that arrived
            // while this low-priority task was still getting scheduled. Anchors
            // the capture window to the UTC boundary, not to wake time — the fix
            // for the "great decodes only on the first slot" collapse.
            uint32_t backfill = (start_off_ms > 0)
                              ? (uint32_t)start_off_ms * (SR_HZ / 1000) : 0;
            esp_err_t e = dsp_ft8_capture_begin(s_cap_scratch, slot_samples, backfill);
            int     blk       = mon->block_size;        // 1920 (FT8) / 576 (FT4)
            int     n_blocks  = slot_samples / blk;      // 93 (FT8) / 156 (FT4)
            int     processed = 0;
            int64_t stft_us   = 0;
            ft8_tx_request_t late_txreq;
            bool    late_tx   = false;
#ifdef FT8_DECODER_WSJTX
            bool wsx_early_done = false;
#endif
            if (e == ESP_OK) {
                while (processed < n_blocks) {
                    int avail = dsp_ft8_capture_progress();
                    while ((processed + 1) * blk <= avail && processed < n_blocks) {
                        int64_t ts = esp_timer_get_time();
                        monitor_process(mon, &s_cap_scratch[processed * blk]);
                        stft_us += esp_timer_get_time() - ts;
                        processed++;
                    }
#ifdef FT8_DECODER_WSJTX
                    /* WSJT-X's nzhsym-41 decode, at 11.8 s - see wsx_early_call. */
                    if (!wsx_early_done && avail >= WSX_EARLY_SAMPLES &&
                        sproto == FTX_PROTOCOL_FT8 && proto_for_mode() == FTX_PROTOCOL_FT8) {
                        wsx_early_done = true;
                        if (wsx_early_affordable())
                            wsx_early_call(s_cap_scratch, slot_sec);
                    }
#endif
                    if (avail >= cap_target) break;             // slot in (or early-decode cut)
                    int into_slot_ms = (int)((esp_timer_get_time() - t0) / 1000);
                    if (into_slot_ms >= ms_to_boundary) break;                          // boundary
                    // Reply-on-the-immediate-slot: if the prior slot's decode just
                    // armed a reply matching THIS slot's parity, fire it now instead
                    // of waiting a full cycle. See FT8_REPLY_TX_WINDOW_MS. Safe -
                    // should_run only returns a legitimately-armed, correct-parity
                    // request, so this can never misfire a spurious/wrong-parity TX.
                    // ⚠ THIS COMMENT WAS STALE and said the opposite of the code.
                    // It claimed FT8-only, "FT4 currently only supports CQ, no
                    // auto-reply". Neither half is true any more: the decision
                    // moved into ft8_gate_should_late_fire(), whose
                    // ft8_gate_late_fire_enabled() deliberately answers the same
                    // for both protocols, and ft8_qso.c carries FT4 throughout
                    // (slot formula, period_ms, ADIF MODE). Left uncorrected it
                    // would have talked the next reader out of a path that is
                    // already live for FT4.
                    //
                    // hold_for_fresh (set at the boundary): the ARMED request was
                    // deliberately NOT fired at the boundary because the previous
                    // slot's decode could supersede it. Keep holding until that
                    // decode has fully landed (jobs_done catches up - by then
                    // ft8_qso_advance() has replaced the armed content) or the
                    // deadline passes (fire whatever is armed = old behaviour).
                    bool decode_landed = (s_decode_jobs_done == s_decode_jobs_queued);
                    /* tx_should_run is set true here and the REAL check is
                     * left as the last term below, deliberately: unlike the
                     * peeks above, ft8_tx_should_run_this_slot() fills
                     * late_txreq and is the commit path, so it must stay behind
                     * the short circuit and must not be called speculatively. */
                    /* ⛔ into_slot_ms counts from t0, the CAPTURE start, which
                     * is start_off_ms after the boundary. The window is a
                     * limit on the SLOT, so the gate gets the sum. With t0
                     * alone it passed a reply at "+2050 ms" that keyed at
                     * +9614 ms into the slot (Randy, 2026-12-03). */
                    ft8_gate_late_t lgate = {
                        .protocol      = sproto,
                        .held          = hold_for_fresh,
                        .decode_landed = decode_landed,
                        .tx_should_run = true,
                        .into_slot_ms  = into_slot_ms + (start_off_ms > 0 ? start_off_ms : 0),
                    };
                    if (ft8_gate_should_late_fire(&lgate) &&
                        ft8_tx_should_run_this_slot(boundary_ms, &late_txreq)) {
                        late_tx = true;
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(15));
                }
                // Disarm capture (stop the dsp FT8 branch writing) before we
                // either queue the decode or switch to TX on this slot.
                e = dsp_ft8_capture_finish(60);
            }

            /* ⭐ THE INSTRUMENT THAT WOULD HAVE SEEN THE JS8 SLOW CRASH COMING.
             *
             * monitor_process() held two nfft-sized arrays on THIS task's stack
             * until 2026-10-14. At FT8's nfft of 3840 that was ~30 KB of 64 KB -
             * comfortable-looking, and completely silent. JS8 Slow doubles nfft,
             * the pair became ~61 KB, and the first Slow capture took a Stack
             * protection fault with the SP 4112 bytes past the end. The arrays
             * are off the stack now, but the lesson is that a per-protocol stack
             * cost had no reading anywhere - the decode worker logs its
             * high-water on exit and ft8_task logged nothing at all.
             *
             * So: report it once per protocol, right after the capture that
             * drives the peak. One line per sub-mode change, not per slot. */
            {
                static int s_hw_logged_proto = -1;
                if (s_hw_logged_proto != (int)sproto) {
                    s_hw_logged_proto = (int)sproto;
                    ESP_LOGI(TAG, "ft8_task stack high-water on %s (nfft %d): "
                                  "%u bytes still free",
                             ftx_protocol_label(sproto),
                             s_mon_pool[bi] ? s_mon_pool[bi]->nfft : -1,
                             (unsigned)(uxTaskGetStackHighWaterMark(NULL) *
                                        sizeof(StackType_t)));
                }
            }

            if (late_tx) {
                // Abort this slot's RX - we're transmitting the freshly-armed reply
                // on it. Discard the partial capture (we don't RX our own TX slot).
                s_buf_busy[bi] = false;
                ESP_LOGI(TAG, "slot %d: reply armed mid-slot (+%dms) - TX on immediate slot: %s",
                         slot_idx, (int)((esp_timer_get_time() - t0) / 1000), late_txreq.display_text);
                ft8_status_set("TX: %s", late_txreq.display_text);
                note_tx_slot(slot_sec, (int)(boundary_ms / period_ms));
                ft8_tx_run(&late_txreq);          // blocks ~12.7 s; always restores RX
                ft8_qso_on_tx_complete();
                ft8_status_set("TX done - waiting for next slot");
                ft8_screen_view_request_refresh();
            } else if (e == ESP_OK) {
                // We genuinely LISTENED to this slot, so the occupancy picture
                // for its parity is current as of now. This is the only honest
                // source for "do we know what is in that window": a station
                // count cannot tell an EMPTY window from one we transmitted
                // into, and both otherwise render as "free" (#135).
                {
                    int64_t sidx = boundary_ms / period_ms;
                    if ((sidx % 2) == 0) s_last_rx_utc_even = slot_sec;
                    else                 s_last_rx_utc_odd  = slot_sec;
                }
                // FFT any remaining whole blocks (late in-flight samples or the
                // zero-padded dead-air tail -> noise), then queue the decode.
                while ((processed + 1) * blk <= slot_samples) {
                    int64_t ts = esp_timer_get_time();
                    monitor_process(mon, &s_cap_scratch[processed * blk]);
                    stft_us += esp_timer_get_time() - ts;
                    processed++;
                }
                /* The corpus snapshot. Here and not earlier: the loop above
                 * has just zero-padded the dead-air tail, so the buffer is
                 * now exactly the 15 s the decoder will work on. */
                slotcap_take(s_cap_scratch, (uint32_t)slot_samples, slot_sec,
                             ft8_op_mode_name());
#if FT8_WSX_PIECES
                /* Same buffer, same moment, for the WSJT-X piece pass. */
                wsx_piece_take_audio(s_cap_scratch, slot_samples, sproto, slot_sec);
#endif
#if FT8_SUBTRACT_PASSES > 1
                /* The decode task cannot read s_cap_scratch - by the time it
                 * runs, THIS task is filling it with the next slot. Copy it,
                 * exactly as the alternate sub-mode path does, and for the
                 * same reason. A memcpy of ~720 KB is a few ms and the STFT
                 * and the subtraction both happen on the decode task, so
                 * nothing is added to the path to the next UTC boundary. */
                if (ensure_sub_pass(sproto, slot_samples)) {
                    memcpy(s_sub_audio, s_cap_scratch,
                           (size_t)slot_samples * sizeof(float));
                    s_sub_audio_samples = slot_samples;
                } else {
                    s_sub_audio_samples = 0;
                }
#endif
                int cap_ms  = (int)((esp_timer_get_time() - t0) / 1000);
                int stft_ms = (int)(stft_us / 1000);
                int drop_delta = (int)(audio_get_dropped_total() - drop_before);
                /* ⛔ DESIGNATED INITIALISERS, not the positional list this
                 * used to be. decode_job_t grew a pool selector and two
                 * protocol stamps for T132; a positional list would have put
                 * slot_sec into `pool` and sent every decode to the wrong
                 * pool, silently, with the compiler happy. */
                decode_job_t job = {
                    .mon_idx      = bi,
                    .pool         = 0,
                    .expect_mon   = (uint8_t)sproto,
                    .expect_mode  = (uint8_t)proto_for_mode(),
                    .slot_sec     = slot_sec,
                    .slot_idx     = slot_idx,
                    .cap_ms       = cap_ms,
                    .stft_ms      = stft_ms,
                    .start_off_ms = start_off_ms,
                    .arm_backlog  = arm_backlog,
                    .drop_delta   = drop_delta,
                };
                if (xQueueSend(s_decode_queue, &job, 0) != pdTRUE) {
                    // Shouldn't happen (queue depth == pool size), but if it
                    // does, release the monitor so it isn't lost from the pool.
                    s_buf_busy[bi] = false;
                    ESP_LOGW(TAG, "slot %d: decode queue full - slot dropped", slot_idx);
                } else {
                    s_decode_jobs_queued++;   // hold-for-decode gate bookkeeping
                }

                /* Band hop: the capture is done and the decode is queued, so
                 * this is the gap before the next boundary. No-op unless the
                 * next boundary ends a 2 min dwell and the page is idle. */
                ft8_hop_run(boundary_ms + period_ms);

                /* ---- T132: the alternate sub-mode, on a duty cycle --------
                 *
                 * AFTER the primary job, always. The primary decode carries
                 * the QSO - an alternate ahead of it in the queue would delay
                 * our own reply by its whole decode, which is the latency
                 * problem the early-advance work already fought once.
                 *
                 * The work here is a memcpy and a queue send; the STFT and
                 * the decode both run on the decode task (see s_alt_audio),
                 * so this adds nothing to the capture task's path to the next
                 * UTC boundary. */
                for (int ai = 0; ai < FT8_NUM_ALT_BUFFERS; ai++) {
                    if (!s_alt_pool[ai] || !s_alt_audio[ai] || s_alt_proto[ai] < 0)
                        continue;
                    ftx_protocol_t alt = FTX_PROTOCOL_FT8;
                    int alt_offs[JS8_ALT_MAX_WINDOWS];
                    int alt_n = 0;
                    if (js8_alt_select(sproto, alt_submode_for_proto((ftx_protocol_t)s_alt_proto[ai]),
                                       slot_sec, &alt, alt_offs,
                                       JS8_ALT_MAX_WINDOWS, &alt_n) &&
                        (int)alt == s_alt_proto[ai] &&
                        slot_samples <= s_alt_audio_samples[ai]) {
                        if (s_alt_busy[ai]) {
                            /* The last alternate decode has not finished. It
                             * is optional work, so skip this visit rather
                             * than wait or allocate a second waterfall - but
                             * SAY SO, because a persistent backlog here means
                             * the budget arithmetic in js8_alt.h is wrong and
                             * nothing else would report it. */
                            ESP_LOGW(TAG, "slot %d: alt %s monitor still busy "
                                          "- skipping this alternate window",
                                     slot_idx, ftx_protocol_label(alt));
                        } else {
                            memcpy(s_alt_audio[ai], s_cap_scratch,
                                   (size_t)slot_samples * sizeof(float));
                            s_alt_busy[ai] = true;
                            decode_job_t ajob = {
                                .mon_idx     = ai,
                                .pool        = 1,
                                .expect_mon  = (uint8_t)alt,
                                .expect_mode = (uint8_t)proto_for_mode(),
                                .alt_n       = alt_n,
                                .slot_sec    = slot_sec,
                                .slot_idx    = slot_idx,
                            };
                            for (int w = 0; w < alt_n && w < JS8_ALT_MAX_WINDOWS; w++)
                                ajob.alt_offs[w] = alt_offs[w];
                            if (xQueueSend(s_decode_queue, &ajob, 0) != pdTRUE) {
                                s_alt_busy[ai] = false;
                                ESP_LOGW(TAG, "slot %d: decode queue full - "
                                              "alternate window dropped", slot_idx);
                            }
                        }
                    }
                }
            } else {
                s_buf_busy[bi] = false;   // capture failed: release the monitor
                qmx_settings_t sim_chk;
                settings_load_all(&sim_chk);
                if (sim_chk.sim_mode_en) {
                    // Sim mode with no QMX audio: capture timing out is the
                    // NORMAL case, not an error. The phantom stations inject
                    // decodes directly (ft8_sim.c -> ft8_screen_record_decode),
                    // bypassing audio entirely - but ft8_qso_advance() normally
                    // only runs from the decode task after a successful capture,
                    // so without this the injected replies sat unread and the
                    // QSO machine re-sent the same message forever. Run the
                    // same end-of-slot bookkeeping decode_slot() would have.
                    // Safe here: with no audio no decode job was queued for
                    // this slot, so no decode-task advance() can race this one.
                    ft8_status_set("SIM RX slot (no audio)");
                    // Honor the Fast-pounce toggle's timing in sim: with the
                    // early-decode cut OFF a real decode pass lands ~1.5-3.5 s
                    // AFTER the boundary, and ft8_sim delays its phantom-reply
                    // injection to match - so wait the same before consuming,
                    // or the advance would scan before the reply exists. With
                    // it ON both the injection and this advance run before /
                    // at the boundary (the whole point of the toggle).
                    if (!sim_chk.ft8_early_decode) vTaskDelay(pdMS_TO_TICKS(3500));
                    ESP_LOGI(TAG, "slot %d UTC %lld: no audio (sim) - running QSO advance%s",
                             slot_idx, (long long)slot_sec,
                             sim_chk.ft8_early_decode ? "" : " (late, early-decode OFF)");
                    if (ft8_hop_slot_on_current_band(slot_sec))   /* see decode_slot() */
                        ft8_qso_advance(slot_sec);
                    // Robot auto-answer must tick here too - it normally runs
                    // from decode_slot() after a successful capture, which a
                    // no-audio sim slot never reaches, so "Auto-answer CQ"
                    // silently did nothing in QMX-less simulation. Same
                    // ordering as decode_slot(): advance first, robot second.
                    //
                    // ⚠ ANY per-slot tick added to decode_slot() needs adding
                    // HERE as well, or it does nothing in simulation - which is
                    // the one place the feature can be tested with the radio off.
                    // Fox/Hound learned this the hard way on 2026-08-10: the
                    // phantom Fox was decoded perfectly and ft8_hound_tick() was
                    // never called, so it looked like detection was broken.
                    if (ft8_hop_slot_on_current_band(slot_sec)) {
                        ft8_hound_tick(slot_sec);
                        ft8_robot_tick(slot_sec);
                    }
                    ft8_screen_view_request_refresh();
                } else {
                    ft8_status_set("RX: capture error");
                    ESP_LOGW(TAG, "slot %d UTC %lld: capture failed (%d)",
                             slot_idx, (long long)slot_sec, e);
                }
            }
        }

        slot_idx++;
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    // Signal decode task to stop, then wait for it to drain and exit.
    s_ft8_running = false;
    decode_job_t sentinel = { .mon_idx = -1, .slot_sec = -1LL };
    xQueueSend(s_decode_queue, &sentinel, pdMS_TO_TICKS(1000));
    // Clear any stale notification, then wait for decode task exit (which
    // also tears down its core-0 worker before notifying us). 15 s: must
    // OUTLAST the decode task's own 12 s worker join, or ft8_task declares
    // itself dead while the decode task still runs - the overlap window
    // behind Dennis WN4FLA's crash (the 10 s it used to be was shorter than
    // the join bound it was waiting on).
    bool joined = (xTaskNotifyWait(0x01, 0x01, NULL, pdMS_TO_TICKS(15000)) == pdTRUE);

    /* The decode task has notified us and parked; free its 64 KB stack (#279).
     * If the wait TIMED OUT it has not parked and is not on the list, so this
     * reaps nothing - which is the safe outcome, not a missed one. */
    reap_pending_tasks();

    if (joined) {
        vQueueDelete(s_decode_queue);
        s_decode_queue = NULL;
        free_capture_pool();
    } else {
        /* ⛔ THE TIMEOUT PATH MUST FREE NOTHING. Hardware-captured 2026-09-01:
         * this branch logged `ft8_task exiting` at 457.114 s and the still-live
         * core-0 worker took a Load access fault at 477.268 s in
         * estimate_snr_db, reading a waterfall this function had freed.
         *
         * BOTH objects are unsafe here, not just the pool. The decode task
         * blocks on a LOCAL COPY of the queue handle (`QueueHandle_t q =
         * s_decode_queue`), so vQueueDelete() under it is the same
         * use-after-free one layer down; its NULL check only guards the NEXT
         * iteration. Clearing the global is what makes that iteration exit.
         *
         * So: clear the references, free neither, and say so loudly. The
         * decode task finishes on its own, joins its worker and parks; what it
         * was reading stays valid the whole time. */
        s_decode_queue = NULL;
        forget_capture_pool();
        ESP_LOGW(TAG, "decode task did not exit in 15 s - LEAKING its queue and "
                      "the capture pool rather than freeing memory a live worker "
                      "may still be reading (crash-safe; see forget_capture_pool)");
    }

    ESP_LOGI(TAG, "ft8_task exiting; processed %d slots", slot_idx);
    s_ft8_task_alive = false;
    task_park_and_reap();
}

// ---------------------------------------------------------------------------
// ARRL Field Day end-to-end self-test: encode -> GFSK audio synthesis ->
// the REAL on-device STFT/candidate-search/LDPC decode pipeline -> decode.
// Heap-allocated port of ft8_lib's own gen_ft8.c demo synthesizer (synth_gfsk/
// gfsk_pulse) - the original uses ~620 KB of stack-allocated VLAs, which is
// fine on a PC demo but would blow any ESP32 task stack, so every array here
// is heap_caps_malloc'd (PSRAM) instead. This is the closest thing to "did we
// just hear a real Field Day station" without an actual second radio: it
// exercises the exact same monitor_process/ftx_find_candidates/
// ftx_decode_candidate code path that runs on live RF, just fed a synthetic
// (noise-free) waveform instead of USB audio.
// ---------------------------------------------------------------------------

#define FD_E2E_GFSK_BT     2.0f          // FT8 GFSK shaping bandwidth factor
#define FT4_GFSK_BT        1.0f          // FT4's is narrower (ft8_lib's own demo)
#define FD_E2E_GFSK_K      5.336446f     // pi * sqrt(2 / log(2))

static bool synth_gfsk_heap(const uint8_t *symbols, int n_sym, float f0,
                            float symbol_bt, float symbol_period,
                            int signal_rate, float *signal)
{
    int n_spsym = (int)(0.5f + signal_rate * symbol_period);
    int n_wave  = n_sym * n_spsym;
    float dphi_peak = 2.0f * (float)M_PI / n_spsym;  // hmod = 1.0

    float *dphi  = heap_caps_malloc((size_t)(n_wave + 2 * n_spsym) * sizeof(float), MALLOC_CAP_SPIRAM);
    float *pulse = heap_caps_malloc((size_t)(3 * n_spsym) * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!dphi || !pulse) {
        if (dphi) heap_caps_free(dphi);
        if (pulse) heap_caps_free(pulse);
        return false;
    }

    for (int i = 0; i < n_wave + 2 * n_spsym; i++) {
        dphi[i] = 2.0f * (float)M_PI * f0 / signal_rate;
    }

    for (int i = 0; i < 3 * n_spsym; i++) {
        float t = i / (float)n_spsym - 1.5f;
        float arg1 = FD_E2E_GFSK_K * symbol_bt * (t + 0.5f);
        float arg2 = FD_E2E_GFSK_K * symbol_bt * (t - 0.5f);
        pulse[i] = (erff(arg1) - erff(arg2)) / 2.0f;
    }

    for (int i = 0; i < n_sym; i++) {
        int ib = i * n_spsym;
        for (int j = 0; j < 3 * n_spsym; j++) {
            dphi[j + ib] += dphi_peak * symbols[i] * pulse[j];
        }
    }
    for (int j = 0; j < 2 * n_spsym; j++) {
        dphi[j]                  += dphi_peak * pulse[j + n_spsym] * symbols[0];
        dphi[j + n_sym * n_spsym] += dphi_peak * pulse[j] * symbols[n_sym - 1];
    }

    float phi = 0;
    for (int k = 0; k < n_wave; k++) {
        signal[k] = sinf(phi);
        phi = fmodf(phi + dphi[k + n_spsym], 2.0f * (float)M_PI);
    }
    int n_ramp = n_spsym / 8;
    for (int i = 0; i < n_ramp; i++) {
        float env = (1.0f - cosf(2.0f * (float)M_PI * i / (2 * n_ramp))) / 2.0f;
        signal[i] *= env;
        signal[n_wave - 1 - i] *= env;
    }

    heap_caps_free(dphi);
    heap_caps_free(pulse);
    return true;
}

// Runs on its own task (see ft8_arrl_fd_e2e_selftest() below) - the
// FFT/monitor machinery needs a large stack (same as ft8_task's 65536 bytes),
// far more than the "main" task's 8 KB (CONFIG_ESP_MAIN_TASK_STACK_SIZE).
// Running this directly in app_main's call stack caused an immediate stack
// protection fault.
static void ft8_arrl_fd_e2e_selftest_task(void *arg)
{
    (void)arg;
    const char *call_to = "K1ABC";
    const char *call_de = "OZ1LAV";
    const char *extra   = "R 16A EMA";
    const float tone_hz = 1500.0f;

    ftx_message_t msg;
    if (ftx_message_encode_arrl_fd(&msg, NULL, call_to, call_de, extra) != FTX_MESSAGE_RC_OK) {
        ESP_LOGE(TAG, "FD e2e selftest: FAIL (encode)");
        task_park_and_reap();
        return;
    }

    uint8_t tones[FT8_NN];
    ft8_encode(msg.payload, tones);

    int n_spsym = (int)(0.5f + SR_HZ * FT8_SYMBOL_PERIOD);  // 1920
    int n_wave  = FT8_NN * n_spsym;                          // 151680 (~12.64 s)

    float *signal = heap_caps_malloc(SLOT_SAMPLES * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!signal) {
        ESP_LOGE(TAG, "FD e2e selftest: FAIL (signal alloc)");
        task_park_and_reap();
        return;
    }
    memset(signal, 0, SLOT_SAMPLES * sizeof(float));

    // Start ~0.5s in, like a real capture's burst-within-slot framing.
    int start = (int)(0.5f * SR_HZ);
    if (start + n_wave > SLOT_SAMPLES) start = 0;
    bool synth_ok = synth_gfsk_heap(tones, FT8_NN, tone_hz, FD_E2E_GFSK_BT,
                                    FT8_SYMBOL_PERIOD, SR_HZ, signal + start);
    if (!synth_ok) {
        ESP_LOGE(TAG, "FD e2e selftest: FAIL (synth alloc)");
        heap_caps_free(signal);
        task_park_and_reap();
        return;
    }

    const monitor_config_t cfg = {
        .f_min = 200.0f, .f_max = 3000.0f, .sample_rate = SR_HZ,
        .time_osr = 2, .freq_osr = 2, .protocol = FTX_PROTOCOL_FT8,
    };
    monitor_t *mon = heap_caps_malloc(sizeof(monitor_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mon) {
        ESP_LOGE(TAG, "FD e2e selftest: FAIL (monitor alloc)");
        heap_caps_free(signal);
        task_park_and_reap();
        return;
    }
    monitor_init(mon, &cfg);
    if (!monitor_alloc_ok(mon)) {      /* see build_monitor_pool() */
        ESP_LOGE(TAG, "FD e2e selftest: FAIL (monitor buffers)");
        monitor_free(mon);
        heap_caps_free(mon);
        heap_caps_free(signal);
        task_park_and_reap();
        return;
    }

    int blk = mon->block_size;
    int n_blocks = SLOT_SAMPLES / blk;
    for (int i = 0; i < n_blocks; i++) {
        monitor_process(mon, &signal[i * blk]);
    }

    ftx_candidate_t cands[FT8_MAX_CANDIDATES];
    int n_cand = ftx_find_candidates(&mon->wf, FT8_MAX_CANDIDATES, cands, FT8_FIND_MIN_SCORE);

    bool found = false;
    for (int i = 0; i < n_cand; i++) {
        ftx_message_t dec_msg;
        ftx_decode_status_t st;
        if (!ftx_decode_candidate(&mon->wf, &cands[i], FT8_LDPC_MAX_ITERS, &dec_msg, &st)) continue;
        if (ftx_message_get_type(&dec_msg) != FTX_MESSAGE_TYPE_ARRL_FD) continue;

        char dec_to[16], dec_de[16], dec_extra[20];
        ftx_field_t ft[FTX_MAX_MESSAGE_FIELDS];
        if (ftx_message_decode_arrl_fd(&dec_msg, NULL, dec_to, dec_de, dec_extra, ft) != FTX_MESSAGE_RC_OK) continue;

        bool ok = strcmp(dec_to, call_to) == 0 && strcmp(dec_de, call_de) == 0 && strcmp(dec_extra, extra) == 0;
        ESP_LOGI(TAG, "FD e2e selftest: candidate -> '%s' '%s' '%s' (score=%d, match=%d)",
                 dec_to, dec_de, dec_extra, cands[i].score, ok);
        if (ok) { found = true; break; }
    }

    if (found) {
        ESP_LOGI(TAG, "FD e2e selftest: PASS - full encode->GFSK-audio->STFT->LDPC->decode "
                       "pipeline round-tripped '%s' '%s' '%s' (%d candidate(s) total)",
                 call_to, call_de, extra, n_cand);
    } else {
        ESP_LOGE(TAG, "FD e2e selftest: FAIL - %d candidate(s) found, none matched", n_cand);
    }

    monitor_free(mon);
    heap_caps_free(mon);
    heap_caps_free(signal);
    task_park_and_reap();
}

bool ft8_synth_and_decode(const ftx_message_t *msg, float tone_hz,
                          char *out_text, size_t out_len,
                          int *out_snr_db, int *out_score)
{
    // The original, noiseless behaviour. Every boot self-test comes through
    // here and must keep reading what it always read.
    return ft8_synth_and_decode_at(msg, tone_hz, FT8_SIM_SNR_CLEAN,
                                   out_text, out_len, out_snr_db, out_score);
}

/* true when the last ft8_synth_and_decode*() returned false because a PSRAM
 * buffer could not be allocated, not because nothing decoded. 2026-11-11: the
 * boot self-test lost its 622 KB buffer to the WSPR page (restored at boot,
 * allocating at the same moment) and logged "FAIL (no candidate decoded)" -
 * a memory collision reported as a decoder fault. */
static bool s_synth_nomem;
bool ft8_synth_last_was_nomem(void) { return s_synth_nomem; }

bool ft8_synth_and_decode_at(const ftx_message_t *msg, float tone_hz,
                             int want_snr_db,
                             char *out_text, size_t out_len,
                             int *out_snr_db, int *out_score)
{
    s_synth_nomem = false;
    if (!msg || !out_text || !out_len) return false;

    // Whichever protocol is running. The simulator used to be FT8-only and said
    // so - "no concept of the FT8/FT4 sub-mode" - which is why sim mode switched
    // itself off in FT4 and no FT4 change could be exercised without a partner
    // on the air (#256). FT4 is 105 symbols of 48 ms with narrower shaping;
    // everything else about this function is the same.
    bool  ft4       = (ft8_op_mode_get() == FT8_OP_MODE_FT4);
    int   n_sym     = ft4 ? FT4_NN : FT8_NN;
    float sym_per   = ft4 ? FT4_SYMBOL_PERIOD : FT8_SYMBOL_PERIOD;
    float gfsk_bt   = ft4 ? FT4_GFSK_BT : FD_E2E_GFSK_BT;
    int   slot_samp = ft4 ? (int)(SR_HZ * 7.5f) : SLOT_SAMPLES;

    uint8_t tones[FT4_NN];              // FT4_NN (105) > FT8_NN (79)
    if (ft4) ft4_encode(msg->payload, tones);
    else     ft8_encode(msg->payload, tones);

    int n_spsym = (int)(0.5f + SR_HZ * sym_per);
    int n_wave  = n_sym * n_spsym;

    float *signal = heap_caps_malloc((size_t)slot_samp * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!signal) { s_synth_nomem = true; return false; }
    memset(signal, 0, (size_t)slot_samp * sizeof(float));

    // A NOISE FLOOR TO MEASURE AGAINST (#265). Without it the buffer is silent
    // and the estimator has nothing but the signal's own leakage to compare to,
    // which scales with the signal - so every phantom came out at the same
    // +9/+10 dB however loud it was meant to be.
    //
    // Uniform noise is enough here: the estimator averages power in bins, and
    // what matters is that the floor is flat and independent of the signal.
    // xorshift32 rather than rand(), to keep this off the C library's global
    // state - this runs on the FT8 tasks.
    float amp = 1.0f;
    if (want_snr_db != FT8_SIM_SNR_CLEAN) {
        const float sigma = 0.10f;                  // noise RMS
        uint32_t x = 0x1234567u ^ (uint32_t)(tone_hz * 7.0f) ^ (uint32_t)esp_timer_get_time();
        if (!x) x = 1;
        const float scale = sigma * 1.7320508f;     // uniform[-s,s] has RMS s/sqrt(3)
        for (int i = 0; i < slot_samp; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            signal[i] = scale * ((float)(int32_t)x / 2147483648.0f);
        }
        // Amplitude for the wanted ratio, in FT8's 2500 Hz reference bandwidth:
        //   SNR = (a^2 / 2) / (sigma^2 * 2500 / (SR/2))
        float nb = sigma * sigma * (2500.0f / (SR_HZ / 2.0f));
        amp = sqrtf(2.0f * nb * powf(10.0f, (float)want_snr_db / 10.0f));
    }

    int start = (int)(0.5f * SR_HZ);
    if (start + n_wave > slot_samp) start = 0;
    float *tone_buf = signal + start;
    if (want_snr_db != FT8_SIM_SNR_CLEAN) {
        // Synthesise into scratch, then ADD it to the noise at the chosen level.
        tone_buf = heap_caps_malloc((size_t)n_wave * sizeof(float), MALLOC_CAP_SPIRAM);
        if (!tone_buf) { heap_caps_free(signal); s_synth_nomem = true; return false; }
        memset(tone_buf, 0, (size_t)n_wave * sizeof(float));
    }
    if (!synth_gfsk_heap(tones, n_sym, tone_hz, gfsk_bt, sym_per, SR_HZ, tone_buf)) {
        /* It fails only when its dphi/pulse buffers cannot be allocated -
         * dphi is the 622,080 B that lost to the WSPR page at boot. */
        if (tone_buf != signal + start) heap_caps_free(tone_buf);
        heap_caps_free(signal);
        s_synth_nomem = true;
        return false;
    }
    if (tone_buf != signal + start) {
        for (int i = 0; i < n_wave; i++) signal[start + i] += amp * tone_buf[i];
        heap_caps_free(tone_buf);
    }

    const monitor_config_t cfg = {
        .f_min = 200.0f, .f_max = 3000.0f, .sample_rate = SR_HZ,
        .time_osr = 2, .freq_osr = 2,
        .protocol = ft4 ? FTX_PROTOCOL_FT4 : FTX_PROTOCOL_FT8,
    };
    monitor_t *mon = heap_caps_malloc(sizeof(monitor_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mon) {
        heap_caps_free(signal);
        s_synth_nomem = true;
        return false;
    }
    monitor_init(mon, &cfg);
    if (!monitor_alloc_ok(mon)) {      /* see build_monitor_pool() */
        monitor_free(mon);
        heap_caps_free(mon);
        heap_caps_free(signal);
        s_synth_nomem = true;
        return false;
    }

    int blk = mon->block_size;
    int n_blocks = SLOT_SAMPLES / blk;
    for (int i = 0; i < n_blocks; i++) {
        monitor_process(mon, &signal[i * blk]);
    }

    ftx_candidate_t cands[FT8_MAX_CANDIDATES];
    int n_cand = ftx_find_candidates(&mon->wf, FT8_MAX_CANDIDATES, cands, FT8_FIND_MIN_SCORE);

    bool found = false;
    float noise_db = 0.0f;
    bool have_noise = false;
    for (int i = 0; i < n_cand; i++) {
        ftx_message_t dec_msg;
        ftx_decode_status_t st;
        if (!ftx_decode_candidate(&mon->wf, &cands[i], FT8_LDPC_MAX_ITERS, &dec_msg, &st)) continue;
        /* The live receive path's unpack rules (ft8_wsjtx.c), not ft8_lib's
         * alone: ftx_message_decode() has no Fox/Hound compound unpacker, so
         * the phantom Fox's "c1 RR73; c2 <fox> rpt" failed here (bench1,
         * 2026-12-01, "synth/decode failed for 'JA3ABC' 'K0FOX' '-12'"). */
        char unpacked[64];
        if (!wsx_unpack_payload(dec_msg.payload, ft8_hash_if(), unpacked)) continue;
        snprintf(out_text, out_len, "%s", unpacked);

        if (out_score) *out_score = cands[i].score;
        if (out_snr_db) {
            if (!have_noise) { noise_db = ft8_estimate_noise_db(mon); have_noise = true; }
            *out_snr_db = (int)lroundf(ft8_estimate_snr_db(mon, &cands[i], noise_db));
        }
        found = true;
        break;
    }

    monitor_free(mon);
    heap_caps_free(mon);
    heap_caps_free(signal);
    return found;
}

// Quick check that ft8_synth_and_decode() also round-trips a plain STANDARD
// message (not just ARRL FD) - the FT8 simulation mode's phantom CQ stations
// use this exact path with ordinary "CQ <call> <grid>" text, so this is the
// fastest way to confirm/rule out the synth+decode pipeline itself as the
// cause if sim mode silently does nothing.
static void ft8_sim_synth_selftest_task(void *arg)
{
    (void)arg;
    ftx_message_t msg;
    if (ftx_message_encode_std(&msg, NULL, "CQ", "W1AW", "FN31") != FTX_MESSAGE_RC_OK) {
        ESP_LOGE(TAG, "sim synth selftest: FAIL (encode)");
        task_park_and_reap();
        return;
    }
    char text[FTX_MAX_MESSAGE_LENGTH];
    int snr = 0, score = 0;
    if (ft8_synth_and_decode(&msg, 800.0f, text, sizeof(text), &snr, &score)) {
        bool ok = (strcmp(text, "CQ W1AW FN31") == 0);
        ESP_LOGI(TAG, "sim synth selftest: %s decoded='%s' snr=%d score=%d",
                 ok ? "PASS" : "FAIL (mismatch)", text, snr, score);
    } else if (ft8_synth_last_was_nomem()) {
        ESP_LOGW(TAG, "sim synth selftest: SKIPPED - no PSRAM for its buffers "
                      "(free %u KB, largest block %u KB; another page holds it)",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    } else {
        ESP_LOGE(TAG, "sim synth selftest: FAIL (no candidate decoded)");
    }
    task_park_and_reap();
}

void ft8_sim_synth_selftest(void)
{
    reap_pending_tasks();   /* the previous one-shot, if it has finished (#279) */
    BaseType_t rc = xTaskCreatePinnedToCoreWithCaps(
        ft8_sim_synth_selftest_task, "sim_synth_test", 65536, NULL,
        tskIDLE_PRIORITY + 1, NULL, 1,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "sim synth selftest: failed to spawn task (rc=%d)", (int)rc);
    }
}

void ft8_arrl_fd_e2e_selftest(void)
{
    reap_pending_tasks();   /* the previous one-shot, if it has finished (#279) */
    BaseType_t rc = xTaskCreatePinnedToCoreWithCaps(
        ft8_arrl_fd_e2e_selftest_task, "fd_e2e_test", 65536, NULL,
        tskIDLE_PRIORITY + 1, NULL, 1,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "FD e2e selftest: failed to spawn test task (rc=%d)", (int)rc);
    }
}

// ---------------------------------------------------------------------------
// ARRL Field Day encode/decode round-trip self-test
// ---------------------------------------------------------------------------

void ft8_arrl_fd_selftest(void)
{
    struct { const char *call_to, *call_de, *extra; } cases[] = {
        { "WA9XYZ", "KA1ABC", "R 16A EMA" },
        { "WA9XYZ", "KA1ABC", "R 32A EMA" },
        { "K1ABC",  "W2DEF",  "3A NNJ" },
        { "AA1AA",  "BB2BB",  "1A DX" },
        { "AA1AA",  "BB2BB",  "32F TER" },
        { "AA1AA",  "BB2BB",  "16A WCF" },
        { "AA1AA",  "BB2BB",  "17A WCF" },
    };
    int n_pass = 0;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ftx_message_t msg;
        ftx_message_rc_t rc = ftx_message_encode_arrl_fd(&msg, NULL, cases[i].call_to, cases[i].call_de, cases[i].extra);
        if (rc != FTX_MESSAGE_RC_OK) {
            ESP_LOGE(TAG, "ARRL FD selftest FAIL (encode rc=%d): '%s' '%s' '%s'",
                     (int)rc, cases[i].call_to, cases[i].call_de, cases[i].extra);
            continue;
        }
        if (ftx_message_get_type(&msg) != FTX_MESSAGE_TYPE_ARRL_FD) {
            ESP_LOGE(TAG, "ARRL FD selftest FAIL (wrong type): '%s' '%s' '%s'",
                     cases[i].call_to, cases[i].call_de, cases[i].extra);
            continue;
        }
        char dec_to[16], dec_de[16], dec_extra[20];
        ftx_field_t field_types[FTX_MAX_MESSAGE_FIELDS];
        rc = ftx_message_decode_arrl_fd(&msg, NULL, dec_to, dec_de, dec_extra, field_types);
        bool ok = (rc == FTX_MESSAGE_RC_OK) &&
                  strcmp(dec_to, cases[i].call_to) == 0 &&
                  strcmp(dec_de, cases[i].call_de) == 0 &&
                  strcmp(dec_extra, cases[i].extra) == 0;
        if (ok) {
            n_pass++;
            ESP_LOGI(TAG, "ARRL FD selftest PASS: '%s' '%s' '%s'",
                     cases[i].call_to, cases[i].call_de, cases[i].extra);
        } else {
            ESP_LOGE(TAG, "ARRL FD selftest FAIL (roundtrip): sent '%s' '%s' '%s' -> got '%s' '%s' '%s' (rc=%d)",
                     cases[i].call_to, cases[i].call_de, cases[i].extra,
                     dec_to, dec_de, dec_extra, (int)rc);
        }
    }
    int n_total = (int)(sizeof(cases) / sizeof(cases[0]));
    if (n_pass == n_total) {
        ESP_LOGI(TAG, "ARRL FD selftest: ALL %d/%d PASSED", n_pass, n_total);
    } else {
        ESP_LOGE(TAG, "ARRL FD selftest: ONLY %d/%d PASSED", n_pass, n_total);
    }
}

// ---------------------------------------------------------------------------
// Public entry point: spawn the capture task
// ---------------------------------------------------------------------------

void ft8_self_test(void)
{
    // Single-instance guard: never spawn a second ft8_task while one is still
    // alive (e.g. a fast Panadapter<->FT8 toggle before the previous capture
    // task finished its slot/teardown). Two instances clobber the shared
    // s_decode_queue and crash one decode task on xQueueReceive(NULL). The
    // surviving task keeps serving FT8 (its loop re-checks ui_mode each slot).
    if (s_ft8_task_alive) {
        /* INFO: this is the ORDINARY case on an FT8 re-entry, not a fault.
         * Teardown takes ~10 s (measured), so any toggle quicker than that
         * lands here, and the 1 Hz watchdog in ft8_screen_view.c starts the
         * new session about a second later. Refusing IS the correct answer -
         * see the double-spawn history below (#199). It was a WARN, which
         * made every normal toggle look like a defect (#280). */
        ESP_LOGI(TAG, "ft8_self_test: previous FT8 session is still tearing "
                      "down; the watchdog will start the new one");
        return;
    }
    // The decode task can outlive ft8_task (ft8_task's teardown wait is
    // bounded, and the decode task's own worker join can outlast it). A new
    // session starting in that window is what crossed the old shared worker
    // handles (Dennis WN4FLA's crash) - now the handles are per-instance,
    // but still refuse the overlap: the old instance also still owns monitor
    // pool buffers and the decode list mutex path.
    if (s_decode_task_alive) {
        /* Same: routine, and the watchdog retries. See above (#280). */
        ESP_LOGI(TAG, "ft8_self_test: previous decode task is still exiting; "
                      "the watchdog will start the new one");
        return;
    }
    // ⛔ CLAIM THE SLOT BEFORE CREATING THE TASK, NOT INSIDE IT (#199).
    //
    // s_ft8_task_alive used to be set as ft8_task's first statement, so the
    // flag meant "an ft8_task has begun RUNNING" - and the guard above, and the
    // 1 Hz respawn watchdog in ft8_screen_view.c, both need it to mean "an
    // ft8_task EXISTS". Between those two readings sits the whole scheduling
    // delay, and ft8_task is created at tskIDLE_PRIORITY + 1: the LOWEST
    // priority on the board. On a busy core - capture, fft_task (4), taskLVGL,
    // the feeds (2) and httpd (5) all above it - taking more than a second to
    // get its first slice is ordinary, not exceptional. The same starvation is
    // measured directly in ft8_screen.c's record_decode comment.
    //
    // So the FT8-entry path spawned the task, the watchdog looked one second
    // later, saw a flag still false, logged "no ft8_task alive - respawning"
    // and spawned a SECOND one. Both then built the monitor pool - four
    // "Block size" lines where one build emits two - and the second build
    // double-freed the shared FFT scratch: `assert failed: tlsf_free ... block
    // already marked as free`, ft8_task -> build_monitor_pool -> free(). That
    // is almost certainly the unreproduced tlsf_free double-free reboot open
    // since v1.3.0.
    //
    // Setting the flag here closes the window by construction rather than by
    // timing: a grace period in the watchdog would only have made the race
    // rarer, and this file's history is emphatic that timing changes the odds
    // of a race, not the race.
    /* NOTHING JOINS ft8_task, so its spawner is the owner. The previous
     * instance parked on its way out and is still holding 64 KB of PSRAM;
     * free it here, before asking for another 64 KB (#279). Doing it at the
     * spawn rather than at the exit is what makes it safe - we are on the
     * LVGL task, an ordinary context, and the target is provably parked. */
    reap_pending_tasks();

    s_ft8_task_alive = true;
    BaseType_t rc = xTaskCreatePinnedToCoreWithCaps(
        ft8_task, "ft8", 65536, NULL,
        tskIDLE_PRIORITY + 1, NULL, 1,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (rc != pdPASS) {
        // Nothing will ever clear it, so release the claim here or FT8 is dead
        // for the rest of the session with the watchdog refusing to retry.
        s_ft8_task_alive = false;
        ESP_LOGE(TAG, "failed to spawn ft8_task (rc=%d)", (int)rc);
    }
}

bool ft8_task_is_alive(void)
{
    return s_ft8_task_alive;
}

const char *ft8_rx_stuck_note(void)
{
    return s_stuck_note;
}
