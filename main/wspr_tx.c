// WSPR TX core - single burst, CAT-driven. See wspr_tx.h for the design
// overview and docs/wspr-scope.md for the CAT sequence rationale (same
// TA; "Transmit Audio" technique as ft8_tx.c).

#include "wspr_tx.h"
#include "ui.h"
#include "tx_band_guard.h"   // T48: refuse to key outside the region's allocation        // ui_toast_ms - a refusal the operator can act on must reach the screen
#include "ui/power_cal_modal.h"   // power_cal_dbm_for_watts - the ONE watts->dBm rule
#include "wspr_proto.h"
#include "wspr_fano.h"

#include <string.h>
#include <math.h>
#include <stdio.h>
#include <time.h>
#include <sys/time.h>

#include "esp_log.h"
#include "esp_random.h"
#include "settings.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "cat/cat.h"
#include "ft8_tx.h"   // ft8_tx_trip_swr / ft8_tx_swr_tripped - the STATION SWR latch
#include "storage/settings.h"
#include "util/psram_task.h"
#include "adif/adif_log.h"   /* adif_log_band_for_freq() - for the burst-start log's watts figure */

/* Same re-declaration approach as wspr_rx.c: power_cal_modal.h also pulls in
 * lvgl.h for its UI declarations, which this (non-UI) file has no other
 * reason to need. Definition in power_cal_modal.c. */
extern bool power_cal_watts_for_voltage(const char *band, uint16_t v_x10, uint16_t *out_w_x100);

static const char *TAG = "wspr_tx";

// Compile-time safety switch, same purpose and same default-OFF posture as
// ft8_tx.c's FT8_TX_SEND_LIVE (see that file's comment for the full
// reasoning). This module HAS keyed a real radio and been spotted worldwide;
// see the note on WSPR_TX_SEND_LIVE below for when that stopped being a
// local-only experiment.
/* ⭐ LIVE as of the 2026-08-28 launch. It was 0 - a dry run that logged a
 * perfect burst and sent zero bytes - which was right while WSPR shipped dark
 * and unreachable. It is the wrong default the moment the page is in the swipe
 * cycle with a TX switch on it: the operator would arm TX, watch the burst run,
 * and never be spotted by anybody. A control that reports success and does
 * nothing is the worst outcome available.
 *
 * The on-air proof came from commit 3db70a8 ("ON THE AIR - 50 spots worldwide,
 * zero drift, all fields correct"), which was built with this flipped locally
 * while the committed source stayed at 0 - so the evidence and the default
 * disagreed for weeks without anyone noticing.
 *
 * What still stands between this and an unexpected transmission, all of which
 * predate this change: wspr_tx_en defaults OFF, the callsign and grid must be
 * set or the slot loop refuses, simulation mode interlocks every byte, and
 * tx_cmd_critical() retries the stop-transmit rather than leaving a radio
 * keyed. */
#ifndef WSPR_TX_SEND_LIVE
#define WSPR_TX_SEND_LIVE 1
#endif

/* SIMULATION INTERLOCK. ft8_tx.c carries the identical check and for the
 * identical reason: with simulation on, a burst must not put one byte on the
 * CAT link, even though the radio may be connected and perfectly willing. The
 * check reads the SETTING on every call rather than a cached copy, so switching
 * simulation on takes effect immediately rather than at the next boot. */
static bool sim_active(void)
{
    SETTINGS_ON_HEAP(s);
    settings_load_all(s);
    return s->sim_mode_en;
}

#define WSPR_SYMBOL_PERIOD_US   682667  // 8192/12000 s, in microseconds
#define WSPR_TONE_SPACING_HZ    1.46484375f
#define WSPR_TX_KEYUP_TONE_HZ   0.0f    // "any value < 10 Hz" keys up (CAT manual)
#define WSPR_TX_ENVELOPE_SETTLE_MS  5

/* How often the burst re-measures power and SWR, in symbols. 20 symbols is
 * 13.7 s, so a 162-symbol burst is sampled about eight times instead of once -
 * the difference between noticing a fault that arrives at 60 s and finding it
 * in the log afterwards. Each cycle costs one PC;SW; round trip, bounded at
 * ~600 ms against a 683 ms symbol, and the read lands 4 symbols after the
 * send, so it never competes with the tone clock. */
#define WSPR_SWR_SAMPLE_EVERY       20
#define WSPR_TX_STOP_RETRIES     8      // mirrors ft8_tx.c's tx_cmd_critical()
#define WSPR_TX_MODE_POLL_MS    100
#define WSPR_TX_MODE_POLL_TRIES  10     // ~1s worst case
#define WSPR_TX_WAIT_POLL_MS    500     // how often the ARMED wait loop checks for disarm

static SemaphoreHandle_t s_lock = NULL;
static wspr_tx_state_t   s_state = WSPR_TX_IDLE;
static wspr_tx_request_t s_armed;
static volatile bool     s_disarm_requested = false;

/* ⭐ THE MODE WE BORROWED THE RADIO FROM, so we can give it back (2026-09-23).
 *
 * WSPR has to transmit in DiGi, so arm() switches the radio there. Nothing
 * ever switched it back, and on a scheduled beacon that means the radio is
 * pushed into DiGi every cycle and simply left there - the QMX remembers the
 * mode in its own memory, so it then powers up in DiGi too. The operator's
 * report: "the CW (or mode in general) is always waking up in DiGi mode".
 * Nothing was failing to persist his mode; WSPR was actively overwriting it.
 *
 * Empty string = we did not switch (the radio was already in DiGi, e.g. the
 * operator is working FT8 on purpose), so there is nothing to hand back and
 * we must not touch the mode. One-shot: cleared as it is used, so a restore
 * can never fire twice or fight a mode the operator chose meanwhile. */
static char s_mode_before[12] = { 0 };

/* Give the radio back. Uses cat_request_mode(), which defers the write to the
 * poll task that owns the CDC pipe, NOT cat_set_mode() - we are called right
 * after run_burst() has been driving TX;/TA;/RX; down that same pipe, and the
 * deferred path is the one this project already established as safe there
 * (see memory_modal.c's note on the direct-call race). */
static void release_mode_after_burst(void)
{
    if (!s_mode_before[0]) return;
    char want[sizeof(s_mode_before)];
    snprintf(want, sizeof(want), "%s", s_mode_before);
    s_mode_before[0] = '\0';
    const char *now = cat_get_mode_str();
    if (now && strcmp(now, want) == 0) return;   /* already back, nothing to do */
    ESP_LOGI(TAG, "burst finished - handing the radio back to %s", want);
    cat_request_mode(want);
}
static volatile bool     s_abort_requested  = false;
/* Latched once at the top of run_burst(), not read per symbol: settings_load_all()
 * 162 times a burst would be absurd, and the answer cannot meaningfully change
 * inside 110 seconds. */
static bool              s_burst_sim = false;

/* Last MEASURED output of a WSPR burst - the radio's own PC;/SW; answer, not
 * the declared figure. The Tab5 cannot know what the radio delivers, so it
 * asks while keyed. -1 until a burst has reported one. */
static float             s_last_power_w = -1.0f;
static float             s_last_swr     = -1.0f;

void wspr_tx_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
}

static inline void lock(void)   { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
static inline void unlock(void) { if (s_lock) xSemaphoreGive(s_lock); }

bool wspr_tx_build_request(const char *callsign, const char *grid,
                            int power_dbm, int audio_freq_hz,
                            wspr_tx_request_t *out_req,
                            char *out_err, size_t out_err_len)
{
    if (out_err && out_err_len) out_err[0] = '\0';
    if (!callsign || !grid || !out_req) {
        if (out_err) snprintf(out_err, out_err_len, "Internal error: missing argument");
        return false;
    }
    char grid4[5];
    snprintf(grid4, sizeof(grid4), "%.4s", grid); // WSPR's grid field is 4 chars; a
                                                    // longer (6-char) setting is truncated

    wspr_msg_bytes_t msg;
    if (!wspr_pack_message(callsign, grid4, power_dbm, &msg)) {
        if (out_err) snprintf(out_err, out_err_len,
                              "Can't encode '%s'/'%s'/%d dBm - check callsign/grid format",
                              callsign, grid4, power_dbm);
        return false;
    }

    uint8_t raw[WSPR_NSYM], channel[WSPR_NSYM];
    wspr_convolve_encode(&msg, raw);
    wspr_interleave(raw, channel);
    wspr_symbols_to_tones(channel, out_req->tones);

    strncpy(out_req->callsign, callsign, sizeof(out_req->callsign) - 1);
    out_req->callsign[sizeof(out_req->callsign) - 1] = '\0';
    strncpy(out_req->grid, grid4, sizeof(out_req->grid) - 1);
    out_req->grid[sizeof(out_req->grid) - 1] = '\0';
    out_req->power_dbm = power_dbm;
    out_req->audio_freq_hz = (audio_freq_hz >= WSPR_TX_TONE_MIN_HZ
                               && audio_freq_hz <= WSPR_TX_TONE_MAX_HZ)
                                  ? audio_freq_hz : WSPR_TX_DEFAULT_FREQ_HZ;
    return true;
}

int wspr_tx_seconds_until_next_slot(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    time_t now = tv.tv_sec;
    int sec_in_minute = (int)(now % 60);
    int minute_is_even = ((now / 60) % 2) == 0;
    int secs;
    /* ⚠ STRICTLY LESS THAN. `<=` admitted the whole of second 2, i.e. up to
     * 2.999 s, and the first live burst went out at 2965 ms while the log
     * cheerfully called it "inside the 2 s grace" (caught on air, 2026-09-01).
     * The operator set the bound at 2 s; this makes the latest possible start
     * 1.999 s. An arm at second 2 now waits for the next slot instead - which
     * costs nothing on screen, because wspr_rx.c keeps receiving while the
     * burst is a cycle away. */
    if (minute_is_even && sec_in_minute < WSPR_TX_LATE_GRACE_S) {
        /* ⭐ A GRACE WINDOW, NOT AN EXACT SECOND (Dirk, 2026-09-01).
         *
         * This used to require `sec_in_minute == 0` - a ONE-SECOND window -
         * and wspr_rx.c's loop cannot reliably hit it: between the cycle
         * boundary and the arm it does settings_load_all(), the PA guard
         * (which can issue MM writes and MU; over CAT) and two status polls.
         * Miss by a single second and the burst was scheduled for the NEXT
         * even minute, 119 s away, with the receiver stood down for the whole
         * wait - so the waterfall died for TWO cycles instead of one.
         *
         * MEASURED on the dev bench, not reasoned: of seven real arms,
         * 2 x (0 s), 1 x (40 s) and FOUR x (119 s). More than half of all
         * transmissions cost an entire extra receive cycle.
         *
         * The grace is bounded at 2 s by the operator, and it is spent where
         * it is affordable: run_burst() delays only the REMAINDER of
         * WSPR_TX_START_OFFSET_MS, so a late arm still fires as close to +1 s
         * as it can and never later than the grace itself. The five reference
         * stations in WSJT's own capture start at 1.109-2.133 s, so a burst
         * inside this window is still within the population every receiver is
         * already searching around. */
        secs = 0;
    } else if (minute_is_even) {
        // this minute is even but already started - next even minute is 2 away
        secs = (120 - sec_in_minute);
    } else {
        // odd minute - next even minute starts at the top of the next minute
        secs = (60 - sec_in_minute);
    }
    return secs;
}

// ---- CAT send helpers - mirror ft8_tx.c's tx_cmd()/tx_cmd_critical() ----

// Returns whether the send actually reached the radio, so callers that need
// to know (the tone loop's failure count; formerly nobody did) can find out
// without re-deriving it from the log. A dry run or sim counts as "sent".
static bool tx_cmd(int64_t t0, const char *fmt_freq)
{
    if (s_burst_sim) {   /* simulation: the radio must not hear a thing */
        ESP_LOGI(TAG, "[SIM t+%6lldus] %s", (long long)(esp_timer_get_time() - t0), fmt_freq);
        return true;
    }
#if WSPR_TX_SEND_LIVE
    esp_err_t err = cat_send_raw_cmd("%s", fmt_freq);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "send failed (0x%x): %s - continuing burst (radio may be disconnected)",
                 err, fmt_freq);
        return false;
    }
    return true;
#else
    ESP_LOGI(TAG, "[DRY RUN t+%6lldus] %s", (long long)(esp_timer_get_time() - t0), fmt_freq);
    return true;
#endif
}

// The one CAT write whose failure has a physical consequence - see
// ft8_tx.c's tx_cmd_critical() for the full reasoning (Roy KI0ER, #? - a
// dropped stop-transmit command with no retry left a radio keyed until a
// manual power cycle). Retries hard and hands off to the CAT layer's own
// force-RX reassert if it never gets through.
//
// ⛔ STOPS ONLY. cat_request_force_rx() logs "the radio may still be
// transmitting", which is false for a key-down that never got through.
// Randy N4OPI's log, 2026-11-26: the QMX had left USB, a slot ran anyway, and
// TX; failing here raised that alarm for a radio that was never keyed. The
// key-down uses tx_cmd_keydown() below.
static bool tx_cmd_critical(int64_t t0, const char *cmd)
{
    if (s_burst_sim) {
        ESP_LOGI(TAG, "[SIM t+%6lldus] %s", (long long)(esp_timer_get_time() - t0), cmd);
        return true;
    }
#if WSPR_TX_SEND_LIVE
    for (int i = 0; i < WSPR_TX_STOP_RETRIES; i++) {
        esp_err_t err = cat_send_raw_cmd("%s", cmd);
        if (err == ESP_OK) {
            if (i) ESP_LOGW(TAG, "%s succeeded on attempt %d - radio is back in receive", cmd, i + 1);
            return true;
        }
        ESP_LOGW(TAG, "%s FAILED (0x%x), attempt %d/%d - retrying", cmd, err, i + 1, WSPR_TX_STOP_RETRIES);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_LOGE(TAG, "WSPR TX: %s NEVER GOT THROUGH - handing to CAT to re-assert", cmd);
    cat_request_force_rx();
    return false;
#else
    ESP_LOGI(TAG, "[DRY RUN t+%6lldus] %s", (long long)(esp_timer_get_time() - t0), cmd);
    return true;
#endif
}

// The key-down: same retries as a stop, but a failure is NOT handed to the
// force-RX path. *link_gone is set when the CDC device vanished (the bytes
// never left the Tab5), so the caller knows nothing can be keyed.
static bool tx_cmd_keydown(int64_t t0, const char *cmd, bool *link_gone)
{
    *link_gone = false;
    if (s_burst_sim) {
        ESP_LOGI(TAG, "[SIM t+%6lldus] %s", (long long)(esp_timer_get_time() - t0), cmd);
        return true;
    }
#if WSPR_TX_SEND_LIVE
    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < WSPR_TX_STOP_RETRIES; i++) {
        err = cat_send_raw_cmd("%s", cmd);
        if (err == ESP_OK) {
            if (i) ESP_LOGW(TAG, "%s succeeded on attempt %d", cmd, i + 1);
            return true;
        }
        ESP_LOGW(TAG, "%s FAILED (0x%x), attempt %d/%d - retrying", cmd, err, i + 1, WSPR_TX_STOP_RETRIES);
        if (err == ESP_ERR_INVALID_STATE) break;   // no CDC device: retrying cannot help
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    *link_gone = (err == ESP_ERR_INVALID_STATE) || !cat_is_ready();
    return false;
#else
    ESP_LOGI(TAG, "[DRY RUN t+%6lldus] %s", (long long)(esp_timer_get_time() - t0), cmd);
    return true;
#endif
}

static void sleep_until(int64_t t0, int64_t offset_us)
{
    int64_t target = t0 + offset_us;
    int64_t now = esp_timer_get_time();
    if (target > now) {
        vTaskDelay(pdMS_TO_TICKS((uint32_t)((target - now) / 1000)));
    }
}

// Runs the actual ~110.6 s CAT burst. Called from the worker task once the
// even-minute boundary has arrived and the state is already ACTIVE.
/* WSPR declares power as one of a fixed set of dBm steps. This is the WHOLE
 * protocol set, not our shorter menu list - the advice has to be able to name
 * 37 dBm (5 W) if that is genuinely what went out, or it is not advice. */
static const int kWsprDbmSteps[] = { 0, 3, 7, 10, 13, 17, 20, 23, 27, 30,
                                     33, 37, 40, 43, 47, 50, 53, 57, 60 };

/* Nearest legal declaration for a measured power. -1 if nothing measured yet.
 *
 * ⭐ THIS IS THE POINT OF MEASURING. Declared power is published worldwide with
 * every spot and other operators reason from it, but the Tab5 cannot know what
 * the radio delivers - so it was a dropdown, i.e. a guess the operator had to
 * maintain by hand. It stayed wrong in both directions on the bench: 27 dBm
 * declared while transmitting 5.4 W (37 dBm), then 27 declared while the guard
 * held it to 1.6 W (32 dBm). PC; answers the question the dropdown was asking. */
int wspr_tx_advised_dbm(void)
{
    if (s_last_power_w <= 0.0f) return -1;
    float dbm = 10.0f * log10f(s_last_power_w * 1000.0f);
    int best = kWsprDbmSteps[0];
    float bestd = 1e9f;
    for (unsigned i = 0; i < sizeof(kWsprDbmSteps)/sizeof(kWsprDbmSteps[0]); i++) {
        float d = dbm - (float)kWsprDbmSteps[i];
        if (d < 0) d = -d;
        if (d < bestd) { bestd = d; best = kWsprDbmSteps[i]; }
    }
    return best;
}

/* Last measured burst output. Returns false until a burst has reported one. */
bool wspr_tx_get_last_power_swr(float *power_w, float *swr)
{
    if (s_last_power_w < 0.0f) return false;
    if (power_w) *power_w = s_last_power_w;
    if (swr)     *swr     = s_last_swr;
    return true;
}

int wspr_tx_pick_tone_hz(void)
{
    /* ⭐ A PINNED TONE WINS. The operator can tap the WSPR waterfall to place
     * the transmission in a gap they can actually see - which is what WSJT-X
     * users do, and what this page's own 1360-1650 Hz display was already
     * showing without offering. 0 means nothing is pinned, which is the
     * default and the one that randomises. */
    uint16_t pinned = settings_get_wspr_tx_tone_hz();
    if (pinned) return (int)pinned;

    /* esp_random() is the hardware RNG and needs no seeding - important here,
     * because a PRNG seeded from the clock would give every Tab5 that booted in
     * the same second the same sequence, which is the collision this exists to
     * prevent wearing a disguise. */
    uint32_t r = esp_random() % (uint32_t)(2 * WSPR_TX_RANDOM_SPAN_HZ + 1);
    return WSPR_TX_DEFAULT_FREQ_HZ - WSPR_TX_RANDOM_SPAN_HZ + (int)r;
}

static void run_burst(const wspr_tx_request_t *req)
{
    s_abort_requested = false;
    s_burst_sim = sim_active();
    /* ⛔ Armed in simulation, sim now OFF: never keyed for real (2026-11-26,
     * the FT8 phantom reply that keyed 40 m). Same shape as the refusals
     * below: back to IDLE, nothing keyed. */
    if (req->armed_in_sim && !s_burst_sim) {
        ESP_LOGW(TAG, "WSPR burst refused: armed in simulation mode, which is now off - not keyed");
        s_state = WSPR_TX_IDLE;
        return;
    }
    /* ⭐ SELF-LABELLING. The PA voltage in force goes in the burst's OWN start
     * line, because attributing a burst to a voltage AFTERWARDS from separate
     * log lines is exactly what went wrong on 2026-08-29: three bursts, two
     * firmwares and one supply-current reading that got filed against the wrong
     * one. A measurement that cannot be attributed with certainty is not a
     * measurement. -1 means the radio has not told us yet. */
    int16_t pa_x10 = cat_get_pa_voltage_x10();
    /* "PA=3.8 V" alone does not say what that voltage actually produces -
     * operator, 2026-09-16: "PA 3.8 V = 500 mW". Reverse-looked-up from
     * Calibrate Power's own table by the EXACT voltage in force; empty when
     * unknown (-1) or this voltage was never in the sweep (a value the
     * operator set by hand, or a band never calibrated). */
    char wbuf[20] = "";
    int8_t pa_dbm = -1;
    /* Hoisted out of the block below so the REFUSAL can name them. John W5JSS,
     * 2026-09-26, reading his own log: "It's not clear what the band is." He
     * had two bands in play and the message named neither, so he could not
     * tell which one to calibrate and lost an evening to it. */
    uint32_t dial_hz  = cat_get_frequency();
    const char *band  = adif_log_band_for_freq(dial_hz);
    if (!band || !band[0]) band = "?";
    if (pa_x10 > 0) {
        uint16_t w_x100;
        if (band && band[0] && power_cal_watts_for_voltage(band, (uint16_t)pa_x10, &w_x100)) {
            if (w_x100 < 100) snprintf(wbuf, sizeof(wbuf), " = %u mW", (unsigned)w_x100 * 10);
            else              snprintf(wbuf, sizeof(wbuf), " = %u.%u W", w_x100 / 100, (w_x100 / 10) % 10);
            pa_dbm = power_cal_dbm_for_watts(w_x100);
        }
    }

    /* ⛔ REFUSE A BURST THAT WOULD PUBLISH A FALSE POWER.
     *
     * Everything needed to know this is already in hand a line above: the
     * voltage the radio is actually at, and the wattage Calibrate Power
     * measured at that voltage on this band. Until now it was only CHECKED
     * AFTER the fact, from the PC; measurement taken ~11 s into the burst - by
     * which point the wrong figure is already going out.
     *
     * 2026-09-19, measured on the operator's own bench: a burst went out at
     * 12.0 V = 3.8 W while declaring 30 dBm (1 W). Two separate harms, and the
     * second is the one that makes this a refusal rather than a warning:
     *
     *   - the finals key for ~110 s at nearly four times the intended power,
     *     which is how this very radio lost its BS170s once already;
     *   - wsprnet publishes the DECLARED figure worldwide, so every propagation
     *     conclusion drawn from that spot is drawn from a number we knew was
     *     wrong. That is the "never fabricate a measurement" rule, and it does
     *     not bend just because the radio would have transmitted happily.
     *
     * ⚠ NOT the same class as the "FULL PWR" warning, which this project
     * deliberately leaves as a warning - that one only risks the operator's own
     * finals, and it is his radio. This one puts bad data in other people's
     * hands, which is not his to spend.
     *
     * ⛔⛔ "DO NOT KNOW" IS ALSO A REFUSAL NOW (operator, 2026-09-19).
     *
     * This used to let pa_dbm == -1 through, on the grounds that refusing on
     * ignorance "would ground every beacon that never ran Calibrate Power".
     * That reasoning protected the wrong party. The declared power is not a
     * note in a database - it is INSIDE THE TRANSMITTED MESSAGE, so a burst on
     * an uncalibrated band tells every receiver in the world a power figure
     * this firmware knows it cannot back. Measured on this bench the same day:
     * 40 m uncalibrated, radio at 12.0 V = about 3.8 W, message declaring
     * 30 dBm = 1 W.
     *
     * Operator, choosing between refusing and warning: "then we need to write
     * that you are trying to TX on a uncalibrated band - please calibrate
     * first". Same rule as never fabricating a signal report, and the wider
     * blast radius decides it - a wrong number in other people's propagation
     * data is not ours to spend.
     *
     * ⚠ pa_x10 < 0 is NOT this case. That is "the radio has not answered yet",
     * which is a timing gap and clears itself; grounding a beacon for it would
     * be the fault this paragraph replaced. Only a KNOWN voltage we cannot
     * price refuses. */
    if (pa_x10 > 0 && pa_dbm < 0) {
        ESP_LOGE(TAG, "WSPR TX REFUSED on %s (%lu.%06lu MHz): this band is not "
                      "calibrated, so the radio's %d.%d V cannot be turned into "
                      "watts - and the message would still declare %d dBm to the "
                      "world. Run Calibrate Power on %s first.",
                 band, (unsigned long)(dial_hz / 1000000UL),
                 (unsigned long)(dial_hz % 1000000UL),
                 pa_x10 / 10, pa_x10 % 10, req->power_dbm, band);
        /* ⭐ AND ON THE SCREEN. John W5JSS, 2026-09-25: his beacon went quiet,
         * the QMX showed no S, nothing was spotted, and he spent an evening on
         * the radio hardware before falling back to Virtual U3S. The firmware
         * had made a correct decision and written it only to a log file nobody
         * reads until they think to send it - the same gap the v1.16.4 brownout
         * toast closed. A refusal the operator can ACT on has to reach them.
         * 12 s: long enough to catch across the room, short enough not to sit
         * over the waterfall. */
        ui_toast_alert_ms("WSPR did not transmit: this band is not calibrated. "
                    "Run Calibrate Power on it.", 12000);
        s_state = WSPR_TX_IDLE;
        return;
    }
    if (pa_dbm >= 0 && pa_dbm > req->power_dbm) {
        ESP_LOGE(TAG, "WSPR TX REFUSED: the radio is set to put out %s (%d dBm) but "
                      "the declared power is %d dBm. wsprnet publishes the DECLARED "
                      "figure, so this burst would tell the world a number we know is "
                      "wrong - and key the finals for ~110 s at more than declared. "
                      "Set Declared power to match, or recalibrate this band.",
                 wbuf[0] ? wbuf + 3 : "?", pa_dbm, req->power_dbm);
        /* Same reasoning as the calibration refusal above. */
        ui_toast_alert_ms("WSPR did not transmit: the radio's power does not match "
                    "the declared power. Fix Declared power or recalibrate.", 12000);
        /* run_burst() returns void and owns the state machine, so the refusal
         * looks exactly like a burst that ended: back to IDLE, nothing keyed,
         * and the slot loop schedules the next cycle as usual. */
        s_state = WSPR_TX_IDLE;
        return;
    }
    /* The ABSOLUTE frequency the signal appears on, not just the audio tone -
     * dial + tone is what wsprnet reports back and what the operator compares
     * against, and doing that sum by hand from two log lines is exactly the
     * kind of attribution this file already refuses to rely on elsewhere. */
    /* ⛔ THE LATCH IS CHECKED BEFORE ANYTHING ANNOUNCES A BURST.
     *
     * wspr_tx_arm() refuses too, and that is where an operator finds out in
     * time; this is the one that cannot be routed around - an arming path that
     * predates the trip still has to be stopped here.
     *
     * ⚠ IT SAT BELOW THE "burst starting" LOG LINE UNTIL 2026-10-14 and the
     * bench caught it: the log read
     *     W WSPR TX burst starting: 'OZ1LAV' 'JO65' 23 dBm declared...
     *     E WSPR TX REFUSED: SWR protection latched at 2.3:1
     * which says a burst began when the radio was never keyed. A log line that
     * claims something that did not happen is the thing this file spends most
     * of its comments guarding against. Order matters; refuse first. */
    {
        float trip = 0.0f;
        if (ft8_tx_swr_tripped(&trip)) {
            ESP_LOGE(TAG, "WSPR TX REFUSED: SWR protection latched at %.1f:1 - "
                          "check the antenna, then clear it", (double)trip);
            ui_toast_alert_ms("WSPR not transmitted: SWR protection is latched. "
                        "Check the antenna and clear it to transmit again.", 12000);
            /* ⚠ NO cat_poll_release() HERE. This now runs BEFORE
             * cat_poll_hold() below, so there is no hold to give back - and
             * releasing one that was never taken would clear a hold some other
             * path legitimately owns. */
            s_state = WSPR_TX_IDLE;
            return;
        }
    }

    /* ⛔ NO RADIO, NO BURST. A LIVE build had no CAT check here; only the
     * dry-run arm path had one. Randy N4OPI, 2026-11-26: the QMX had left USB,
     * 325 s later the armed slot still ran - held the CAT poll for a burst and
     * logged a lost stop for a radio that was not there. Skip the slot before
     * the "burst starting" line, the poll hold and the key-down. The beacon
     * stays armed for the next cycle, like the other refusals above. */
    if (!s_burst_sim && WSPR_TX_SEND_LIVE && !cat_is_ready()) {
        ESP_LOGW(TAG, "WSPR TX slot skipped: no radio (CAT link down) - nothing keyed");
        ui_toast_ms("WSPR slot skipped: no radio connected.", 8000);
        s_state = WSPR_TX_IDLE;
        return;
    }

    uint32_t rf_hz = cat_get_frequency() + (uint32_t)req->audio_freq_hz;
    ESP_LOGW(TAG, "WSPR TX burst starting: '%s' '%s' %d dBm declared, base=%d Hz "
                  "(RF %lu.%06lu MHz), PA=%d.%d V%s%s",
             req->callsign, req->grid, req->power_dbm, req->audio_freq_hz,
             (unsigned long)(rf_hz / 1000000u), (unsigned long)(rf_hz % 1000000u),
             pa_x10 > 0 ? pa_x10 / 10 : 0, pa_x10 > 0 ? pa_x10 % 10 : 0, wbuf,
             s_burst_sim      ? "  [SIMULATION - radio not keyed]"
             : WSPR_TX_SEND_LIVE ? "" : "  [DRY RUN - logging only, radio not keyed]");
    if (pa_x10 <= 0) ESP_LOGW(TAG, "  ...PA voltage UNKNOWN - this burst cannot be attributed");

    // Exclusive use of the CDC-ACM link for the whole burst - see
    // ft8_tx.c's identical reasoning. Cooperative flag only, never
    // vTaskSuspend.
    if (!s_burst_sim) cat_poll_hold(CAT_HOLD_TX_BURST);

    /* ⛔ BAND GUARD, BEFORE KEY-DOWN (T48). rf_hz above is the emitted
     * carrier; the four FSK tones span 3 * 1.4648 Hz, so +5 Hz covers the
     * top one. Placed here, after the poll hold and before TX;, for the same
     * reason as ft8_tx.c's mode-drift pre-flight: refuse cleanly rather than
     * key and correct. */
    {
        char gerr[160];
        if (!tx_band_guard_allows(rf_hz, rf_hz + 5u, "WSPR", gerr, sizeof gerr)) {
            ui_toast_ms(gerr, 15000);
            if (!s_burst_sim) cat_poll_release(CAT_HOLD_TX_BURST);
            s_state = WSPR_TX_IDLE;
            return;
        }
    }

    int64_t t0 = esp_timer_get_time();
    sleep_until(t0, 0);

    /* ⛔ VERIFY THE KEY-DOWN, DON'T ASSUME IT. Steffen OZ1LAV, 2026-09-28: the
     * WSPR screen said "transmitted" for five bursts where the radio's
     * current draw stayed at RX level the whole time - his log showed
     * exactly why: TX; (key-down) is CAT like any other command, the CDC
     * link had gone flaky, and the old tx_cmd() helper logged a warning on
     * failure and carried on regardless, sending 162 tone commands to a
     * radio that was never keyed, then logging "burst complete" as if
     * nothing had gone wrong. FT8 checks its transmission against a live
     * power readback; WSPR checked nothing at all for the one command its
     * whole burst depends on.
     *
     * tx_cmd_keydown() retries like the stop does, but does NOT raise
     * force-RX (2026-11-26, see tx_cmd_critical()). When the device is gone
     * the bytes never left the Tab5 and nothing was keyed. When the device is
     * still there, a failed write may still have reached the radio, so a
     * normal stop follows - and that stop keeps its force-RX fallback. */
    bool link_gone = false;
    bool keyed = tx_cmd_keydown(t0, "TX;", &link_gone);
    if (!keyed) {
        if (!link_gone) tx_cmd_critical(t0, "RX;");
        ESP_LOGE(TAG, "WSPR TX FAILED: key-down (TX;) never reached the radio - "
                      "NOTHING WAS TRANSMITTED this cycle");
        ui_toast_ms("WSPR did not transmit: the key-down command never reached "
                    "the radio (CAT link trouble). Nothing was sent.", 12000);
        if (!s_burst_sim) cat_poll_release(CAT_HOLD_TX_BURST);
        s_state = WSPR_TX_IDLE;
        return;
    }

    bool aborted = false;
    int  tone_failures = 0;
    /* The operator's SWR limit, sampled ONCE per burst so a settings change
     * half way through cannot alter the rules mid-transmission - same rule
     * ft8_tx.c applies. 0 = protection off. */
    float swr_limit = 0.0f;
    {
        uint8_t lim_x10 = settings_get_swr_limit_x10();
        if (lim_x10 > 0) swr_limit = (float)lim_x10 / 10.0f;
    }
    /* The sampling cycle: first send at symbol 12 (the PA has settled by then
     * - 12 symbols is 8.2 s), read 4 symbols later, repeat. */
    int  ps_send_at     = 12;
    int  ps_read_at     = -1;
    bool ps_reported    = false;   /* the MEASURED line is once per burst */
    bool ps_miss_logged = false;
    for (int i = 0; i < WSPR_NSYM; i++) {
        if (s_abort_requested) {
            ESP_LOGW(TAG, "WSPR TX abort requested at symbol %d/%d - keying up now", i, WSPR_NSYM);
            aborted = true;
            break;
        }
        if (i == 0 || i % 20 == 0) {
            ESP_LOGI(TAG, "WSPR TX [%d/%d]", i + 1, WSPR_NSYM);
        }
        float freq = (float)req->audio_freq_hz + (float)req->tones[i] * WSPR_TONE_SPACING_HZ;
        sleep_until(t0, (int64_t)i * WSPR_SYMBOL_PERIOD_US);
        char buf[32];
        snprintf(buf, sizeof(buf), "TA%.2f;", (double)freq);
        if (!tx_cmd(t0, buf)) tone_failures++;

        /* MEASURE what actually goes out, mid-burst while the radio is keyed -
         * SW; reads nothing once back in Receive. The async pair is used, not
         * cat_query_power_swr(), whose ~600 ms blocking wait would overrun the
         * symbol clock; a WSPR symbol is 683 ms, so send and read are placed
         * several symbols apart with room to spare.
         *
         * This is the ground truth the declared-power dropdown can never be:
         * the Tab5 cannot know what the radio delivers, so it asks. */
        /* ⛔ SWR PROTECTION, AND IT SAMPLES REPEATEDLY RATHER THAN ONCE.
         *
         * This block used to read power and SWR at symbol 16 and do nothing
         * with the ratio but print it. settings_get_swr_limit_x10() was
         * referenced in ft8_tx.c and nowhere else, so the limit the operator
         * sets in the drawer cut an FT8 burst and left a WSPR burst running
         * into whatever the antenna had become.
         *
         * Bryan N0LUF, 2026-10-14: his MFJ-1775 goes to 5.1:1 on 20 m when it
         * rains, and a WSPR burst at that mismatch was neither cut nor latched.
         * The log recorded the ratio and carried on transmitting.
         *
         * One sample would be no better than the FT8 bug this project already
         * fixed once: a reading taken 11 s into a 111 s burst cannot see a
         * fault that arrives at 60 s, and 111 s is a long time to drive a
         * mismatched PA. So it cycles - send at symbol N, read at N+4 - every
         * WSPR_SWR_SAMPLE_EVERY symbols for the whole burst. A WSPR symbol is
         * 683 ms, so 4 symbols is 2.7 s for a round trip bounded at ~600 ms;
         * there is no timing risk here of the kind FT4's 48 ms symbols have. */
        if (!s_burst_sim && WSPR_TX_SEND_LIVE) {
            if (i == ps_send_at) {
                cat_pwr_swr_async_send();
                ps_read_at = i + 4;
                ps_send_at = i + WSPR_SWR_SAMPLE_EVERY;
            } else if (i == ps_read_at) {
                float pw = -1.0f, sw = -1.0f;
                if (cat_pwr_swr_async_read(&pw, &sw) == ESP_OK &&
                    pw >= 0.0f && sw >= 0.0f) {
                    s_last_power_w = pw;
                    s_last_swr     = sw;
                    /* Trip and cut. Only a reading with real power behind it
                     * counts: SW; can report a meaningless ratio when the PA is
                     * not actually loaded - the same guard ft8_tx.c applies. */
                    if (swr_limit > 0.0f && sw >= swr_limit && pw > 0.1f) {
                        ESP_LOGE(TAG, "SWR PROTECTION: %.2f:1 >= %.1f:1 limit at symbol "
                                      "%d/%d - aborting the WSPR burst and latching TX off",
                                 (double)sw, (double)swr_limit, i, WSPR_NSYM);
                        ft8_tx_trip_swr(sw);
                        ui_toast_ms("SWR protection tripped - WSPR burst cut short "
                                    "and transmit latched off. Check the antenna.", 12000);
                        aborted = true;
                        break;
                    }
                    /* The MEASURED line stays ONCE per burst. It is the
                     * ground truth behind the declared-power advice, not a
                     * protection reading, and eight copies of it per burst
                     * would bury everything else in the log. */
                    if (!ps_reported) {
                        ps_reported = true;
                        ESP_LOGW(TAG, "WSPR TX MEASURED: %.1f W, SWR %.2f  (PA=%d.%d V, "
                                      "declared %d dBm)",
                                 (double)pw, (double)sw,
                                 pa_x10 > 0 ? pa_x10 / 10 : 0, pa_x10 > 0 ? pa_x10 % 10 : 0,
                                 req->power_dbm);
                        /* Say so when the claim and the measurement disagree by
                         * more than one step. ADVISORY only - the declared figure
                         * is a statement about the operator's station and stays
                         * theirs to make; this just stops it being a guess nobody
                         * can check. */
                        int adv = wspr_tx_advised_dbm();
                        if (adv >= 0 && (adv - req->power_dbm > 2 || req->power_dbm - adv > 2)) {
                            ESP_LOGW(TAG, "WSPR declared power looks wrong: declaring %d dBm, "
                                          "measured %.1f W = %d dBm. wsprnet publishes the "
                                          "declared figure worldwide.",
                                     req->power_dbm, (double)pw, adv);
                        }
                    }
                } else {
                    /* Not fatal: a missed round trip is one lost sample, and
                     * the next cycle is WSPR_SWR_SAMPLE_EVERY symbols away.
                     * Logged once rather than every cycle. */
                    if (!ps_miss_logged) {
                        ps_miss_logged = true;
                        ESP_LOGW(TAG, "WSPR TX: no PC/SW reading (first miss) - "
                                      "SWR protection has no measurement yet");
                    }
                }
            }
        }
    }

    if (!aborted) {
        sleep_until(t0, (int64_t)WSPR_NSYM * WSPR_SYMBOL_PERIOD_US);
    }
    // Must ALWAYS run: the radio must never be left transmitting.
    {
        char keyup[24];
        snprintf(keyup, sizeof(keyup), "TA%.0f;", (double)WSPR_TX_KEYUP_TONE_HZ);
        tx_cmd_critical(t0, keyup);
    }
    vTaskDelay(pdMS_TO_TICKS(WSPR_TX_ENVELOPE_SETTLE_MS));
    tx_cmd_critical(t0, "RX;");

    if (!s_burst_sim) cat_poll_release(CAT_HOLD_TX_BURST);
    /* ⭐ "complete" must not mean "every symbol went out" when it didn't. A
     * tone command lost mid-burst does not un-key the radio - the QMX keeps
     * transmitting the LAST tone it received until the next one arrives, so
     * a handful of misses blur a few symbols rather than silencing the
     * burst, but enough of them and the decode at the far end fails even
     * though the radio was genuinely on the air the whole time. Surfaced as
     * a count rather than silently folded into "complete", which is what
     * hid this class of problem the first time. */
    if (tone_failures > 0 && !aborted) {
        ESP_LOGW(TAG, "WSPR TX burst complete but DEGRADED (%.1f s): %d/%d tone "
                      "command(s) never reached the radio - decode at the far end "
                      "may fail even though the radio was keyed",
                 (double)(esp_timer_get_time() - t0) / 1e6, tone_failures, WSPR_NSYM);
        if (tone_failures >= WSPR_NSYM / 10) {   // >10% lost: worth a toast, not just a log line
            ui_toast_ms("WSPR burst sent but the CAT link dropped several tone "
                        "commands - it may not decode.", 8000);
        }
    } else {
        ESP_LOGI(TAG, "WSPR TX burst %s (%.1f s)", aborted ? "ABORTED" : "complete",
                 (double)(esp_timer_get_time() - t0) / 1e6);
    }
}

static void wspr_tx_worker_task(void *arg)
{
    (void)arg;
    wspr_tx_request_t req;
    lock();
    req = s_armed;
    unlock();

    // Wait for the next even-minute boundary, checking for a disarm every
    // WSPR_TX_WAIT_POLL_MS so cancelling doesn't take up to 120 s to notice.
    for (;;) {
        if (s_disarm_requested) {
            ESP_LOGI(TAG, "WSPR TX disarmed before the slot boundary");
            lock();
            s_state = WSPR_TX_IDLE;
            s_disarm_requested = false;
            unlock();
            release_mode_after_burst();   // nothing transmitted - give it back
            psram_task_park();
            return;
        }
        int secs = wspr_tx_seconds_until_next_slot();
        if (secs <= 0) break;
        vTaskDelay(pdMS_TO_TICKS(secs * 1000 > WSPR_TX_WAIT_POLL_MS ? WSPR_TX_WAIT_POLL_MS
                                                                     : (uint32_t)secs * 1000));
    }

    // A WSPR transmission does not begin AT the even minute - it begins one
    // second into it. 110.6 s of signal sits inside a 120 s window and the
    // convention puts the slack mostly at the end.
    //
    // MEASURED rather than recalled, because getting it wrong is invisible from
    // this side - we would transmit perfectly and simply be early. The five real
    // stations in WSJT's own reference capture
    // (test/wav_reference/wspr/150426_0918.wav, recorded from the even minute)
    // start at 1.109, 1.515, 1.621, 1.813 and 2.133 s: a clear floor at ~1.1 s
    // with each station's own clock error above it. Firing at :00 would put us
    // ~1.6 s ahead of the population every receiver is searching around, which
    // spends decode margin for nothing.
    /* Delay only the REMAINDER of the offset. The old fixed delay was correct
     * only when the wait above ended exactly on the even minute; with the grace
     * window it can end up to WSPR_TX_LATE_GRACE_S late, and adding a further
     * full second on top would put the burst at +3 s - past the whole reference
     * population instead of inside it. Already past +1 s means fire now. */
    {
        struct timeval tv_now;
        gettimeofday(&tv_now, NULL);
        int64_t into_min_ms = (int64_t)(tv_now.tv_sec % 60) * 1000
                            + tv_now.tv_usec / 1000;
        int64_t remain = (int64_t)WSPR_TX_START_OFFSET_MS - into_min_ms;
        if (remain > 0) {
            vTaskDelay(pdMS_TO_TICKS((uint32_t)remain));
        } else if (into_min_ms > WSPR_TX_START_OFFSET_MS) {
            ESP_LOGW(TAG, "burst starting %lld ms into the minute (%lld ms later "
                          "than the +%d ms convention)%s",
                     (long long)into_min_ms,
                     (long long)(into_min_ms - WSPR_TX_START_OFFSET_MS),
                     WSPR_TX_START_OFFSET_MS,
                     into_min_ms > (int64_t)WSPR_TX_LATE_GRACE_S * 1000
                         ? "  - OUTSIDE THE GRACE, this should not happen" : "");
        }
    }

    lock();
    s_state = WSPR_TX_ACTIVE;
    unlock();

    run_burst(&req);

    lock();
    s_state = WSPR_TX_IDLE;
    unlock();
    release_mode_after_burst();
    psram_task_park();
}

bool wspr_tx_arm(const wspr_tx_request_t *req, char *out_err, size_t out_err_len)
{
    if (out_err && out_err_len) out_err[0] = '\0';
    if (!req) return false;

    lock();
    bool busy = (s_state != WSPR_TX_IDLE);
    unlock();
    if (busy) {
        if (out_err) snprintf(out_err, out_err_len, "A WSPR transmission is already armed/active");
        return false;
    }

    if (cat_user_pause_active()) {
        if (out_err) snprintf(out_err, out_err_len, "Radio released - take it back first");
        return false;
    }

    /* ⛔ THE SWR LATCH REFUSES AT ARM TIME, NOT ONLY AT KEY-DOWN.
     *
     * The key-down check in run_burst() stays - it is the one that cannot be
     * routed around, and an arming path that predates a trip must still be
     * stopped. But refusing ONLY there means the operator arms, the request
     * waits up to two minutes for an even UTC minute, and the refusal arrives
     * long after they have stopped looking. Measured on the bench 2026-10-14:
     * armed at 20:35:12, refused at 20:36:00 - 48 s of thinking it was going
     * to transmit. ft8_tx_arm() has always refused at arm for the same
     * reason. */
    {
        float trip = 0.0f;
        if (ft8_tx_swr_tripped(&trip)) {
            if (out_err) snprintf(out_err, out_err_len,
                                  "SWR protection tripped at %.1f:1 - check the antenna",
                                  (double)trip);
            return false;
        }
    }

    /* ⭐ WARN ABOUT THE FINALS AT ARM TIME, NOT ONLY IN A DRAWER.
     *
     * A ">1 W" label exists in the WSPR drawer (ui.c), shown only when the dBm
     * dropdown is already above 30 - so an operator who set the level once and
     * never reopened that section never sees it. John W5JSS, 2026-09-26, had
     * already blown BS170s, turned his PA voltage down, and was still running
     * 2 W: "so it should be pretty safe". The PA voltage is not what protects
     * them. A WSPR burst is 110.6 s of CONTINUOUS key-down - about nine times
     * an FT8 slot with no gap to cool - and lowering the voltage does not
     * shorten that. The operator's own radio read 0.310 A idle after running
     * 2.5 W where a healthy one draws 0.100 A, which is leaky finals. Stan has
     * said the QMX's own WSPR beacon runs at 1 W.
     *
     * This WARNS, it does not refuse: the declared power is the operator's
     * call, and a refusal here would break anyone legitimately running a
     * higher-power rig. It just has to be impossible to miss. */
    if (req->power_dbm > 30) {
        ESP_LOGW(TAG, "WSPR at %d dBm is above 1 W. A burst is 110.6 s of "
                      "continuous key-down - about nine times an FT8 slot with "
                      "no gap to cool - and a lower PA voltage does not shorten "
                      "that. This is how BS170s are lost. The QMX's own beacon "
                      "runs at 1 W.", req->power_dbm);
        ui_toast_ms("WSPR above 1 W - 110 s of key-down risks the finals", 12000);
    }

    // In a DRY-RUN build, a missing radio is not a reason to refuse. tx_cmd()
    // sends zero bytes when WSPR_TX_SEND_LIVE is 0, so the burst cannot key
    // anything, cannot mis-set a mode, and cannot reach the radio at all - the
    // Digi pre-flight below is guarding an action that will not happen. Left
    // strict, it made the engine untestable in exactly the situation where
    // bench time is cheapest: this Tab5 wedges its QMX on every reflash (#74),
    // so after any firmware change there is no radio until someone power-cycles
    // it by hand, and the timing work that needs neither radio nor antenna was
    // blocked behind that.
    //
    // A LIVE build keeps the check unconditionally. There the pre-flight is the
    // real thing - it is what stops a burst going out in the wrong mode.
    bool preflight_required = true;
    if (sim_active()) {
        ESP_LOGI(TAG, "arm: SIMULATION - skipping the Digi pre-flight, nothing will be sent");
        preflight_required = false;
    }
    /* ⛔ No radio, no arm (Mark N8MH, 2026-12-05). With the radio gone the arm
     * read the mode CACHED from the lost link ("USB"), sent a mode switch to
     * nothing and refused with "won't switch to Digi" - the wrong reason. */
    if (preflight_required && WSPR_TX_SEND_LIVE && !cat_is_ready()) {
        ESP_LOGW(TAG, "arm: no radio connected - not arming");
        if (out_err) snprintf(out_err, out_err_len, "No radio connected");
        return false;
    }
#if !WSPR_TX_SEND_LIVE
    if (!cat_is_ready()) {
        ESP_LOGW(TAG, "arm: no CAT link - allowing anyway, this is a DRY RUN "
                      "(nothing is sent to the radio; a live build would refuse)");
        preflight_required = false;
    }
#endif

    // Digi-mode pre-flight - see ft8_tx_arm()'s identical reasoning: check/
    // switch happens here, with up to ~110 s of lead time, never at burst
    // time where any delay would shift the start off the slot boundary.
    if (preflight_required) {
        const char *mode = cat_get_mode_str();
        if (strcmp(mode, "DiGi") != 0) {
            ESP_LOGI(TAG, "arm: QMX mode is '%s' - switching to Digi...", mode);
            /* Remember what we are taking it away from, so the burst can give
             * it back - see s_mode_before. Only recorded when we actually
             * switch: if the radio is already in DiGi the operator put it
             * there and it is not ours to change. cat_get_mode_str()'s output
             * ("CW", "CW-R", "LSB", "USB", ...) feeds straight back into
             * cat_request_mode(), which upper-cases and maps it. */
            if (mode && mode[0]) snprintf(s_mode_before, sizeof(s_mode_before), "%s", mode);
            cat_set_mode("FT8"); // hamlib_mode_to_digit() maps this to digit '6' = DiGi
            bool confirmed = false;
            for (int i = 0; i < WSPR_TX_MODE_POLL_TRIES; i++) {
                vTaskDelay(pdMS_TO_TICKS(WSPR_TX_MODE_POLL_MS));
                if (strcmp(cat_get_mode_str(), "DiGi") == 0) { confirmed = true; break; }
            }
            if (!confirmed) {
                ESP_LOGW(TAG, "arm: QMX would not confirm Digi mode (still '%s')", cat_get_mode_str());
                if (out_err) snprintf(out_err, out_err_len, "QMX won't switch to Digi mode - check the radio");
                release_mode_after_burst();   // put back whatever we disturbed
                return false;
            }
            ESP_LOGI(TAG, "arm: QMX confirmed Digi mode");
        }
    }

    lock();
    if (s_state != WSPR_TX_IDLE) {
        unlock();
        if (out_err) snprintf(out_err, out_err_len, "A WSPR transmission is already armed/active");
        release_mode_after_burst();   // this arm is not happening; undo its switch
        return false;
    }
    s_armed = *req;
    s_armed.armed_in_sim = sim_active();   /* checked in run_burst(), as ft8_tx.c */
    s_state = WSPR_TX_ARMED;
    s_disarm_requested = false;
    unlock();

    // Priority 5, NOT tskIDLE_PRIORITY + 1. This task is asleep 99.85% of the
    // time - it wants ~1 ms of CPU once every 682 ms to send one TA; - but the
    // instant it wants it, it must have it: a late wake is a tone transition
    // landing inside the previous symbol, and nothing downstream can undo that.
    //
    // Measured, first hardware dry run (2026-08-23, 162 symbols, with FT8
    // capturing and decoding concurrently, i.e. worst case): at
    // tskIDLE_PRIORITY + 1 the worker sat below fft_task (4), cat_poll and
    // cat_link (5) and audio_task (6), and 15 of 162 symbols went out late -
    // 7 of them by more than 30 ms, worst 66 ms, each one coinciding with an
    // ordinary FT8-capture or USB-transport slice. That is the same
    // lowest-priority starvation CLAUDE.md's #199 note describes.
    //
    // 5 puts it with the CAT tasks, which is where it belongs - it IS a CAT
    // burst, and cat_poll is paused for its whole duration anyway. It stays
    // strictly BELOW audio_task (6) so the USB isochronous pump keeps its
    // margin: see #51, where losing that margin cost 170-350 ms of audio a
    // slot, silently, at the wire.
    /* The previous transmission's worker parked; free its stack before we ask
     * for another (#279). Small - 4 KB - but it is once per transmission, and
     * WSPR transmits all day. */
    psram_task_reap();
    // 4096 -> 7168: a qmx_settings_t local in this file, generous not
    // incremental - see sd_archive.c's comment for why.
    TaskHandle_t h = psram_task_create_reapable(wspr_tx_worker_task, "wspr_tx", 9216, NULL,
                                        5, tskNO_AFFINITY);
    if (!h) {
        lock();
        s_state = WSPR_TX_IDLE;
        unlock();
        if (out_err) snprintf(out_err, out_err_len, "Failed to start WSPR TX worker task");
        release_mode_after_burst();   // no burst will run - give the mode back
        return false;
    }

    ESP_LOGI(TAG, "ARMED: '%s' '%s' %d dBm - fires at the next even UTC minute (%d s)",
             req->callsign, req->grid, req->power_dbm, wspr_tx_seconds_until_next_slot());
    return true;
}

bool wspr_tx_send_live_build(void)
{
    return WSPR_TX_SEND_LIVE ? true : false;
}

void wspr_tx_disarm(void)
{
    lock();
    if (s_state == WSPR_TX_ARMED) s_disarm_requested = true;
    unlock();
}

void wspr_tx_request_abort(void)
{
    s_abort_requested = true;
}

wspr_tx_state_t wspr_tx_get_status(char *text, size_t text_len, int *secs_until)
{
    lock();
    wspr_tx_state_t st = s_state;
    if (text && text_len) {
        if (st == WSPR_TX_IDLE) {
            text[0] = '\0';
        } else {
            snprintf(text, text_len, "%s %s dBm=%d", s_armed.callsign, s_armed.grid, s_armed.power_dbm);
        }
    }
    unlock();
    if (secs_until) *secs_until = (st == WSPR_TX_ARMED) ? wspr_tx_seconds_until_next_slot() : 0;
    return st;
}
