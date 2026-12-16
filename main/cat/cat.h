#pragma once

#include "esp_err.h"
#include <stdint.h>

/**
 * @brief Initialize CAT subsystem.
 *
 * Phase 2.3: USB Host + CDC-ACM to QMX, polls FA; every 200ms,
 *            updates ui_update_frequency() on change.
 *
 * Phase 3.1: also dumps audio class descriptors on first connection.
 */
esp_err_t cat_init(void);

/**
 * @brief Send a frequency-set command (FA; in Kenwood/Elecraft protocol) to the QMX.
 *
 * Rate-limited internally — calls within ~200 ms of the previous one are dropped.
 * The QMX will retune; the next CAT poll cycle picks up the new freq and updates UI.
 *
 * @param freq_hz target frequency in Hz (will be sent as 11-digit padded ASCII)
 * @return ESP_OK if queued, ESP_ERR_INVALID_STATE if QMX not connected,
 *         ESP_ERR_TIMEOUT if rate-limited
 */
esp_err_t cat_set_frequency(uint32_t freq_hz);
/* The frequency the radio will actually hold for any value you ask for -
 * every dial write is rounded to the QMX's 10 Hz encoder grid. Use it before
 * comparing a readback against a target you computed, or the two can never
 * agree (KX7R's v1.22.0 band walk; see the note in cat_set_frequency). */
uint32_t  cat_quantise_dial_hz(uint32_t freq_hz);

/**
 * @brief Same as cat_set_frequency() but bypasses the 200 ms rate-limiter.
 *
 * Use for deliberate user actions (e.g. preset taps) where the write must
 * go through even if another write just happened (e.g. sticky-settings restore).
 */
esp_err_t cat_set_frequency_forced(uint32_t freq_hz);

/**
 * @brief Get the most recently observed VFO frequency.
 *
 * Updated by the CAT poll loop on every FA response. Returns 0 before
 * the first poll completes or if the QMX is disconnected.
 *
 * @return frequency in Hz
 */
uint32_t cat_get_frequency(void);
/* Returns current mode string (e.g. "USB", "CW", "DiGi").
 * Returns "" if CAT not ready or no MD response yet. */
const char *cat_get_mode_str(void);

/**
 * @brief Send a mode-set command (MD; in Kenwood/Elecraft protocol) to the QMX.
 *
 * Translates Hamlib mode strings to Kenwood digits:
 *   LSB=1, USB=2, CW=3, FM=4, AM=5, FSK/DiGi/PKTUSB/RTTY/FT8=6,
 *   CW-R/CWR=7, FSK-R/DIGI-R/RTTYR=9.
 * Anything unrecognised returns ESP_ERR_INVALID_ARG.
 *
 * Shares the 200 ms TX rate-limit with cat_set_frequency().
 *
 * @param mode  Hamlib mode string (case-insensitive)
 * @return ESP_OK on send, ESP_ERR_INVALID_ARG on unknown mode,
 *         ESP_ERR_INVALID_STATE if QMX not connected,
 *         ESP_ERR_TIMEOUT if rate-limited.
 */
esp_err_t cat_set_mode(const char *mode);

/**
 * @brief Send a passband-width command (FW; in Kenwood/Elecraft protocol).
 *
 * Width is rounded to nearest Hz and clipped to 4 digits. Shares the
 * 200 ms TX rate-limit.
 *
 * @param hz  passband width in Hz (50 .. 9999)
 * @return ESP_OK on send, ESP_ERR_INVALID_ARG if out of range,
 *         ESP_ERR_INVALID_STATE if QMX not connected,
 *         ESP_ERR_TIMEOUT if rate-limited.
 */
esp_err_t cat_set_passband_hz(uint32_t hz);

#include <stdbool.h>

/**
 * @brief Returns true once the QMX has fully booted on the CAT link.
 *
 * Set when the first FW (passband width) response is parsed, which is
 * the last leg of the CDC-open -> Q9 1; -> FA -> MD -> FW handshake.
 * Empirically this is the earliest moment the QMX is producing clean,
 * mode-correct I/Q on the USB sound card.
 * Cleared on QMX USB disconnect.
 */
bool cat_is_ready(void);

/* True once cat_init() has opened the CDC host, i.e. once the Tab5 is actually
 * capable of seeing a QMX. Before this, cat_is_ready() being false says nothing
 * about the radio - it only means we have not started looking. The "turn on
 * your QMX" prompt is gated on it (Dennis WN4FLA, Gyula HA3HZ 2026-10-01). */
bool cat_host_is_up(void);
/**
 * @brief Get the CW offset (Hz) read from QMX at connect time.
 *
 * Read once via MMCW|CW offset; after Q9 1; on CDC open.
 * Returns 700 (QMX default) if not yet read or CAT not connected.
 */
int cat_get_cw_offset_hz(void);

/* Ask the RADIO whether it is in split, and read the answer back. The answer is
 * -1 (unknown), 0 (simplex) or 1 (split), and it arrives asynchronously a poll
 * or two after the request - so request early and judge later, never block.
 *
 * cat_cw_tx_offset_engaged() answers a DIFFERENT question: whether WE put it
 * there. A split the operator left on, or one a menu visit created, is invisible
 * to that and visible to this. Anything about to transmit unattended wants this
 * one. */
void cat_request_split_read(void);
int  cat_get_split_state(void);

// True while WE are holding the radio in split for the CW transmit offset.
// RIT is refused while this is true - the two are mutually exclusive, since the
// offset is implemented as split (the QMX has no XIT) and RIT would move the
// receiver as well. Clearing RIT to zero is always allowed.
/* The CW filter widths the QMX offers, and which of them it has ENABLED.
 *
 * The radio keeps its own list (CW > Choose filters) and an operator sets it
 * once; offering the other five in the Tab5's BW menu is just something to
 * mis-tap (Uwe DL8UG). Read once at CAT link-up.
 *
 * ⛔ A mask of 0 means SHOW ALL EIGHT - it covers "the radio says none", which
 * is a real state on a radio whose menu has never been opened, as well as older
 * firmware and a failed read. Never render an empty bandwidth list from it. */
#define CW_FILTER_COUNT 8
uint8_t  cat_cw_filter_mask(void);
uint16_t cat_cw_filter_width(int idx);

/* Apply a CW profile to the radio: a centre frequency and the set of filter
 * widths to offer with it (#359, Uwe DL8UG - "it would save all the tedious
 * fiddling on the QMX").
 *
 * Queued for the poll task, never sent from the caller's thread - the poll owns
 * the CDC pipe and a write from anywhere else interleaves with FA/MD/FW and is
 * answered with ?;. Returns false only if CAT is not up.
 *
 * ⛔ THIS IS NOT A CHEAP CALL AND MUST NOT GO ON A HOT PATH. An MM Set is
 * STORED, not applied, until the radio reloads its configuration - so this ends
 * with MU;, which reloads everything and DROPS IQ mode, and Q9 1; then has to be
 * re-asserted or the spectrum goes flat. It is nine MM writes, a reload and a
 * handshake: a deliberate, twice-a-session action. */
bool cat_apply_cw_profile(uint16_t centre_hz, uint8_t mask);

bool cat_cw_tx_offset_engaged(void);

/* When the radio last sent us ANY byte, in esp_timer_get_time() units.
 * The link is polled every 50 ms, so a healthy radio is never quiet for long -
 * which is what lets poll_task treat a multi-second silence as a dead link
 * rather than a slow one. See the RX watchdog in cat.c. */
int64_t cat_last_rx_us(void);

// How many CDC (virtual COM) interfaces this QMX exposes: 1, 2 or 3, or -1 if no
// radio is open. Read-only - it opens and immediately closes the extra ones and
// writes nothing to the radio.
//
// Matters because the QMX can be configured for three ports so a terminal
// session can run alongside CAT. If there is a second interface, a Tab5 terminal
// can own it and never disturb the CAT poll.
int cat_probe_extra_cdc_ports(void);

// Open the QMX's SECOND serial port (interface 5), send Enter, and hex-dump what
// comes back to the log. Returns the byte count, or -1 if the port would not
// open. CAT on port 1 is untouched throughout.
//
// Answers the one question left before a Tab5 terminal can be designed: is the
// stream ANSI/VT100 escape sequences or plain re-sent lines?
int cat_probe_terminal(void);
/**
 * @brief QMX firmware version string from the VN; query (e.g. "1_03_002QMX").
 * Returns an empty string until the radio has answered VN; after link-up.
 */
const char *cat_get_qmx_fw(void);
/* WHICH radio is attached: the STM32 unique id from UI;, 24 hex chars, or ""
 * when unknown (1_03 has no such command). Used to keep the power calibration
 * per-radio - see settings.h. */
const char *cat_get_qmx_uid(void);
/**
 * @brief Check whether the connected QMX's firmware is at least major.minor.patch.
 *
 * Parses cat_get_qmx_fw() (e.g. "1_04_002QMX"). Returns false if no firmware
 * string has been captured yet (not connected, or VN; hasn't answered) - the
 * safe default for gating a 1_04+-only feature. See
 * docs/qmx-1_04-cat-comparison.md.
 */
bool cat_qmx_fw_at_least(int major, int minor, int patch);
/**
 * @brief True once the QMX has confirmed IQ mode is ON (Q9; readback == 1)
 * for the current connection. False if not yet connected or if the
 * Q9 1; / Q9; handshake never confirmed after retrying at link-up -
 * in that state the spectrum will appear mirrored/shifted.
 */
bool cat_get_iq_mode_confirmed(void);

// True when the radio reports a permanently fitted GPS ("GPS source = QMX+
// Internal"), read once from its own menu at link-up. This is the radio's own
// answer, which is why it exists: the alternative - inferring GPS from the
// clock agreeing with ours - can be satisfied by a clock WE set. False on
// firmware that does not report the item, so it only ever ADDS certainty.
/* GPS DATE straight from the receiver. It also returns a time and a bracketed
 * second boundary, but that boundary measures ~1 s LATE (the receiver reports
 * the previous second) - so callers take the date and the GPS verdict from
 * here and leave the clock PHASE to cat_gps_tick_sync(). The measurement is in
 * apply_qmx_gp() in time_sync.c.
 * ESP_ERR_NOT_SUPPORTED on firmware older than 1.04_004. */
esp_err_t cat_gps_gp_sync(int *out_y, int *out_mo, int *out_d,
                          int *out_h, int *out_mi, int *out_s, int64_t *out_flip_us);

/* GP; characterisation burst - the instrument behind /api/cmd {"action":
 * "gp_probe"}. Reads only: no clock is set and nothing is written. Holds the
 * CAT poll for the whole `secs` (clamped to 1..10).
 *
 * It exists because two things about GP are measured, not assumed: whether its
 * time field advances at 1 Hz at all (one bench attempt saw 60 distinct
 * replies hold the same second for 1.3 s), and how late its second boundary
 * is against SNTP (one bench apply landed 399 ms behind). See
 * cat_gps_gp_probe() in cat.c. */
#define CAT_GP_PROBE_MAX    192
#define CAT_GP_PROBE_FLIPS  12
typedef struct {
    int     n;                              /* distinct GP readings captured  */
    int     polls;                          /* GP; sent                       */
    int     nflip;                          /* second changes seen            */
    int16_t t_ms[CAT_GP_PROBE_MAX];         /* arrival, ms from burst start   */
    uint8_t ss[CAT_GP_PROBE_MAX];           /* the second it reported         */
    int16_t flip_t_ms[CAT_GP_PROBE_FLIPS];  /* bracket midpoint, ms from start*/
    uint8_t flip_ss[CAT_GP_PROBE_FLIPS];    /* the second it flipped TO       */
    int16_t bracket_ms[CAT_GP_PROBE_FLIPS]; /* uncertainty of that midpoint   */
    int16_t step_ms[CAT_GP_PROBE_FLIPS];    /* gap since the previous flip    */
    int16_t delta_ms[CAT_GP_PROBE_FLIPS];   /* SNTP minus GP; + means GP late */
} cat_gp_probe_t;

/* secs 1..10; gap_ms 0..500 is the pause between polls - a knob because the
 * probe can PERTURB what it measures: at ~6 ms between polls the measured lag
 * moved (634-649 ms, then 788-869 ms over repeated bursts), which is what a
 * saturated CAT task in the radio would look like. use_tm asks TM; instead of
 * GP; through the identical code, so the two sources are compared on one
 * timebase rather than across two different measurements. */
esp_err_t cat_gps_gp_probe(int secs, int gap_ms, bool use_tm, cat_gp_probe_t *out);

/* ---------------------------------------------------------------------------
 * M2: how long does ONE TA; write actually take?
 * ---------------------------------------------------------------------------
 * docs/js8-feasibility.md calls this out as the measurement that decides
 * whether JS8 Fast (80 ms symbols) is reachable over CAT tone-stepping at all.
 * The FT8/JS8 transmitter has no audio path: it sends "TA<freq>;" once per
 * symbol and the QMX synthesises that tone itself. So the symbol period is a
 * budget, and the write is what spends it. Normal (160 ms) ships and works;
 * Fast halves the budget; Turbo (40 ms) was already ruled out on paper.
 *
 * ⭐ THIS PROBE NEVER KEYS THE RADIO. TA only sets the transmit-audio tone
 * register - RF needs TX;, which this code does not send, and VOX is disabled
 * at link-up (Q3 0;) with the USB-audio OUT endpoint never opened. The probe
 * is therefore a pure USB-CDC cost measurement and is safe with an antenna
 * connected. It ends by restoring TA0; (the same idle the burst epilogue and
 * cat_usb_shutdown() both leave behind).
 *
 * Two numbers come out of it, and they are NOT the same question:
 *   w_us    - how long the blocking CDC write took.
 *   slip_us - how late the write was ISSUED against its ideal symbol instant.
 *             This is the one that desyncs a decoder, and it accumulates
 *             whatever the write, the scheduler and the poll hold cost.
 *
 * `logged` picks what is being measured: false = the bare wire write, true =
 * the write exactly as a real burst pays for it, i.e. through
 * cat_send_raw_cmd(), which ESP_LOGI's every command. At 80 ms that log line
 * is a candidate cost in its own right, so it is a switch rather than an
 * assumption. */
#define CAT_TA_PROBE_MAX  500
typedef struct {
    int     n;                          /* samples actually taken             */
    int     interval_ms;                /* cadence used                       */
    int     fails;                      /* writes that did not return ESP_OK  */
    bool    logged;                     /* went through cat_send_raw_cmd()    */
    int32_t w_us[CAT_TA_PROBE_MAX];     /* write duration, us                 */
    int32_t slip_us[CAT_TA_PROBE_MAX];  /* issue time minus ideal instant, us */
} cat_ta_probe_t;

/* count 20..CAT_TA_PROBE_MAX, interval_ms 10..500. Refuses while a burst or
 * WSPR owns the link. Holds the CAT poll for the whole run, exactly as a burst
 * does, so the poll task cannot interleave and flatter the result. */
esp_err_t cat_ta_latency_probe(int count, int interval_ms, bool logged,
                               cat_ta_probe_t *out);

/* Exposed for the host harness: parses the trailing YYYYMMDDHHMMSS of a GP
 * reply and range-checks it. Deliberately ignores the coordinate fields. */
bool cat_gps_gp_parse(const char *resp, size_t len,
                      int *y, int *mo, int *d, int *h, int *mi, int *s);

/* Latitude and longitude from the last GP reply, in DECIMAL DEGREES (the
 * radio's own format - not the degrees-and-minutes NMEA uses). False when the
 * radio has never reported a position this session. */
bool cat_qmx_gps_position(double *lat, double *lon);

bool cat_qmx_gps_source_internal(void);
/* False until the radio has actually answered the GPS-source question. Callers
 * that would CHANGE the radio's state on the strength of "no GPS" must wait for
 * this, because "no" and "not yet" are otherwise indistinguishable. */
bool cat_qmx_gps_source_known(void);

/* The radio's "USB serial ports" (1 or 2) after the link-up step, which sets
 * a 1 to 2 for the radio menus. -1 = not reported. A 2 with no second port
 * means the radio has not been power-cycled since the write. */
int cat_qmx_usb_serial_ports(void);
/**
 * @brief True once VOX has been confirmed OFF (Q3; readback == 0) for the
 * current connection. The panadapter keys the QMX via CAT (TX;/TA;/RX;), never
 * by transmit audio, so VOX is unnecessary and is disabled at link-up (Q3 0;,
 * session-only, reverts on QMX power-cycle) to remove any accidental-keying
 * risk from the USB-sound-card SSB TX path. Best-effort: unlike IQ mode, a
 * failure here is non-critical (no on-screen warning) - VOX-on simply can't do
 * harm as long as we never feed TX audio, which we don't.
 */
bool cat_get_vox_disabled(void);
/**
 * @brief Send a raw formatted CAT/MM command string to the QMX.
 * Uses printf-style format. Fire-and-forget, no response parsed.
 */
esp_err_t cat_send_raw_cmd(const char *fmt, ...);

/**
 * @brief The ONE door for CAT text that did not come from our own code (T64).
 *
 * ⛔ EVERY path that accepts a CAT string from outside the firmware - the
 * web API's cat_raw today, a PC pass-through (T63) tomorrow - MUST come
 * through here, and `tools/check_tx_guard.py` refuses the build if anything
 * under main/net/ calls cat_send_raw_cmd() directly instead.
 *
 * WHY: the band guard's other six sites are found by grepping our source for
 * the literal "TX;". A command that arrives at runtime is invisible to that,
 * so from v1.0 to v1.20.3 `/api/cmd {"action":"cat_raw","cmd":"TX;"}` keyed the
 * radio on any frequency, with no guard and no authentication.
 *
 * It classifies the text (cat_keying_cmds.h), and when anything in it can
 * cause RF it consults tx_band_guard_allows() with the frequency that would
 * actually be EMITTED - the dial, plus a TA audio offset when one is given.
 *
 * ⛔ STRICTER THAN THE INTERNAL PATHS IN ONE WAY: those are documented to pass
 * unchecked when the dial reads 0, because refusing every transmission on a
 * flaky CAT link would be worse. Here an unknown dial REFUSES - a raw command
 * is never the only way to get a signal out, so the safe answer is free.
 *
 * @param cmd      the text, which may hold several commands ("FA7074000;TX;")
 * @param err      optional buffer for the reason on a refusal
 * @param err_len  its size
 * @return ESP_OK when sent, ESP_ERR_NOT_ALLOWED when the guard refused.
 */
/* sockfd: the socket the text arrived on, for the TX interlock (T206). The
 * door resolves the peer itself with getpeername() - a caller that could
 * pass an ADDRESS could pass a local-looking one, and a header is worth
 * even less. A negative fd refuses keying text while the interlock is on. */
esp_err_t cat_send_external_cmd(const char *cmd, int sockfd, char *err, size_t err_len);

/**
 * @brief Query the QMX's instantaneous power output and SWR (PC; and SW;).
 *
 * Both readings are only valid while the radio is keyed (transmitting) - SW;
 * returns no value in Receive mode. Blocks for the CAT round trip (up to
 * ~400ms total). On success, *power_w and *swr are set to -1.0f if that
 * particular reading was unavailable (e.g. SWR queried while not transmitting).
 *
 * @return ESP_OK if at least one reading was received, ESP_ERR_TIMEOUT if
 *         neither responded, ESP_ERR_INVALID_STATE if CAT is not connected.
 */
esp_err_t cat_query_power_swr(float *power_w, float *swr);

/**
 * @brief Non-blocking power/SWR query for live display during an FT8 TX burst.
 *
 * _send() fires "PC;SW;" without waiting (bounded ~50 ms CDC write); _read()
 * parses whatever response has since arrived (no wait). Used by ft8_tx.c to get
 * a current-burst reading mid-transmission without the ~600 ms blocking wait of
 * cat_query_power_swr(), which would overrun FT8 symbol timing. Call _send()
 * once after the PA settles, _read() several symbols later.
 */
esp_err_t cat_pwr_swr_async_send(void);
esp_err_t cat_pwr_swr_async_read(float *power_w, float *swr);

/**
 * @brief Enable/disable a live power/SWR poll step for QMX SWR Tune mode.
 *
 * When active, the background poll task adds a "PC;SW;" step to its FA/MD/FW
 * rotation so cat_pwr_swr_async_read() has a fresh reading while the radio is
 * transmitting a tune carrier (MD8;, 1_04+ firmware only). Disable as soon as
 * Tune mode is exited so the extra poll step stops.
 */
void cat_tune_poll_set_active(bool active);

/**
 * @brief Request a mode change (deferred to the poll task).
 *
 * Thread-safe to call from the LVGL/UI thread. The MD<digit>; command is
 * queued and sent by the poll task on its next cycle, avoiding a race with
 * the FA/MD/FW poll on the shared CDC pipe. Any subsequent call before the
 * poll drains it overwrites the previous request (last write wins).
 *
 * @param mode  Hamlib mode string (e.g. "USB", "LSB", "CW", "DiGi")
 */
void cat_request_mode(const char *mode);

/**
 * @brief Request the QMX SSB receive filter bandwidth (Hz: 2500/2700/2900/3200).
 *
 * Thread-safe to call from the LVGL/UI thread. The actual MMSSB|Bandwidth=
 * write is deferred to the poll task (which owns the CDC pipe), avoiding a
 * command-interleave race with the FA/MD/FW poll that made BW changes flaky.
 */
/* WSPR PA-voltage guard (#290) - QMX "Max. PA voltage" in the Protection menu,
 * in TENTHS of a volt (115 = 11.5 V, the factory default).
 *
 * WSPR keys the PA for ~110 s out of every 120. The radio's OWN Virtual U3S
 * WSPR halves the PA voltage (a quarter of the power) to protect the BS170s;
 * our WSPR TX is CAT-driven and bypasses that mode entirely, so it gets none
 * of that protection unless we apply it.
 *
 * WARNING: an MM Set is stored in the QMX's EEPROM. Call this once per TX
 * SESSION, never per burst - a burst-by-burst guard would be thousands of
 * EEPROM writes over a night of beaconing. */
void    cat_request_pa_voltage_x10(uint16_t v_x10);
/* T219: same write, but reads the radio's current value first and reports it
 * to wspr_pa_decl_note_prior() before writing. WSPR's declared power only. */
void    cat_request_pa_voltage_x10_noting_prior(uint16_t v_x10);
void    cat_query_pa_voltage(void);
int16_t cat_get_pa_voltage_x10(void);   /* -1 until the radio has answered */
bool    cat_pa_voltage_settled(void);   /* T219: no PA write or read-back in flight */

void cat_request_ssb_bandwidth(uint32_t hz);

/* QMX AF gain (volume), in the radio's own 0.25 dB steps. Kenwood "AG0nnn;".
 *
 * The QMX shows this on its OWN LCD in decibels - operation manual, "Volume
 * change" parameter: "the new volume is displayed momentarily on the bottom
 * left of the LCD. The volume is shown in decibels." So dB = value / 4, and
 * the drawer slider is in dB so the number on the Tab5 is the same number the
 * radio shows. Do not reintroduce a percentage here.
 *
 * Protocol range is 0-799 = 0-199.75 dB, matching the volume knob's own "0 to
 * 200dB gain" (operation manual, audio chain step 23).
 *
 * CAT_AF_GAIN_DB_MAX is the SLIDER's top, and it is deliberately below that
 * protocol maximum: a 0-199 dB slider put every setting an operator actually
 * wants inside the leftmost couple of centimetres.
 *
 * The number comes from Randy N4OPI, who has the only radio it has been measured
 * against, and it took two rounds to get right - keep both here, because the
 * first round is a lesson about acting on a range description:
 *   1. 2026-07-29, first report: "the usable portion is concentrated in the
 *      first 10% of the range - anything beyond that is way too loud". Read
 *      literally that is ~20 dB, so the cap went to 40.
 *   2. Same day, after using it: 40 dB "is not quite loud enough for weak
 *      signals down at the noise floor or in a noisy environment" on headphones
 *      or an added speaker. He suggested 70. So 70 it was, briefly.
 *   3. 2026-07-30: Randy retracted round 2 - he had been listening with the
 *      antenna switched OFF, so the "not loud enough" was the missing band
 *      noise, not a missing gain range. With the antenna on, "40 seems plenty
 *      loud now. Maybe 50?" - so 50, splitting his two with-antenna reports.
 * The lesson from round 1 stands: "too loud beyond X" described where the
 * COMFORTABLE listening range ended, not where the useful range did. Round 3
 * adds its own: ask what the antenna was doing before acting on a loudness
 * report. 50 dB gives ~10 px/dB on the drawer's 488 px slider. Do NOT turn
 * the scale back into a percentage (the whole point is that the number
 * matches the radio's own LCD).
 *
 * Deferred to the poll task like the filter writes - a direct cross-thread
 * write races the FA/MD/FW poll and the QMX returns ?;.
 * Requesting 0 is a valid mute, not a no-op. */
#define CAT_AF_GAIN_MAX     799
#define CAT_AF_GAIN_DB_MAX  50    /* slider top in dB; 50 dB -> AG 200 */
void cat_request_af_gain(uint16_t ag);

/* Ask the radio for its current AF gain; the answer lands asynchronously and is
 * readable via cat_get_af_gain(). Used when the settings drawer opens so the
 * slider shows what the RADIO is actually set to (including changes made on its
 * own volume knob) rather than the last value this UI sent. */
void cat_query_af_gain(void);

/* Last AF gain read back from the radio in 0.25 dB steps, or -1 if never read.
 * Divide by 4 for the dB figure the QMX displays. */
int cat_get_af_gain(void);

/* ---- CW sidetone (monitor) level: MMCW|Sidetone volume + Sidetone abs/rel --
 *
 * T139, Michael KZ4LY: "the Tab5 overwrites the CW monitor volume", so he
 * cannot set the receive audio down and his own keying monitor up. He wanted
 * QMX headphones plus Tab5 earbuds for a binaural setup.
 *
 * ⭐ NOTHING WAS OVERWRITING A STORED VALUE. It is the radio's own
 * "Sidetone abs/rel" parameter, which ships as **Relative**. QMX operation
 * manual 1_04_001, CW menu:
 *
 *   Relative: "the sidetone level is set by the Sidetone volume parameter,
 *   however it is also affected by the main volume control. As you increase
 *   the volume ... the received signals AND the sidetone volume both increase
 *   by the same amount."
 *
 *   Absolute: "the sidetone level is fixed by the Sidetone volume parameter,
 *   regardless of the setting of the main volume control."
 *
 * The drawer's "QMX volume" slider writes AG, which IS the main volume
 * control, so on a factory-default radio it drags the monitor with it. What he
 * asked for needs Absolute - and there is no AG-style two-letter command for
 * either parameter. The CAT manual's whole command list has no sidetone entry;
 * both live in the configuration menu and are reached with MM, which this file
 * already speaks for the CW filters, the CW centre and the PA voltage.
 *
 * ⛔ NOTHING HERE IS STORED ON THE TAB5, deliberately. An MM Set writes the
 * QMX's own EEPROM (CAT manual: "Menu Manager MM Set commands ARE stored in
 * the configuration memory"), so the radio is the only copy. A shadow in NVS
 * would be a second answer to "what is the monitor level", which is the exact
 * confusion the second half of T139 is about - he could not tell who owned the
 * value. Read it from the radio, write it to the radio, show what it says.
 *
 * ⛔ AN MM WRITE IS EXPENSIVE AND THE RANGE IS NOT GUESSED.
 *  - Expensive: it sprays a menu redraw back down the CAT port, needs MU; to
 *    take effect on "On demand", and MU; drops IQ mode so the panadapter
 *    flattens until the handshake re-asserts Q9. That is ~0.6 s of flat
 *    spectrum, so the drawer commits on slider RELEASE, like RF gain, and
 *    skips a write that would not change anything.
 *  - Not guessed: the operation manual gives the default (70) and NO range.
 *    cat_sidetone_vol_max() is read off the radio with MM discovery
 *    (MMCW|Sidetone volume?; -> MM<type>|<len>|Sidetone volume;) at first
 *    connect, exactly as the CW filter mask is. It returns 0 when the radio
 *    has not answered, and the drawer then shows no slider at all rather than
 *    a scale invented here and displayed as if it were the radio's. */
void cat_request_sidetone_vol(uint16_t v);

/* Relative (false) or Absolute (true), the radio's own two values. */
void cat_request_sidetone_absolute(bool absolute);

/* Ask the radio for both; the answers land asynchronously in the two getters.
 * Called when the drawer opens and when the web status page is loaded, for the
 * same reason as AF gain - a surface showing a stale value is worse than one
 * showing none. */
void cat_query_sidetone(void);

/* Last sidetone volume read back from the radio, or -1 if never read. */
int cat_get_sidetone_vol(void);

/* 1 = Absolute, 0 = Relative, -1 = never read. */
int cat_get_sidetone_absolute(void);

/* Top of the sidetone-volume range as the RADIO reports it, or 0 if discovery
 * has not answered. 0 means "do not offer the control", never "the range is
 * zero" - see the block above. */
uint16_t cat_sidetone_vol_max(void);

/* ---- CW-page sidetone auto-management (operator ask, 2026-11-09) --------
 *
 * New/average users leave the Tab5's own "QMX volume" slider low (they do
 * not need the radio's analogue RX audio - the Tab5 shows everything), and
 * do not know that drags the sidetone to near-silent with it. That IS
 * Relative mode as documented, not a bug - but it is confusing them.
 *
 * The CW page (ui.c, ui_set_base_mode) forces Absolute on entry ONLY when it
 * finds the radio in confirmed Relative, then mirrors "QMX volume" into
 * Sidetone volume itself while the page is up, and restores Relative on
 * leaving - so a standalone QMX is never left needing to be "repaired".
 * If the radio is ALREADY Absolute, this is someone's own deliberate choice
 * (Michael KZ4LY's binaural T139 setup) and is never touched. */
void cat_sidetone_set_automirror(bool on);
bool cat_sidetone_automirror_active(void);

/* Feed the current/just-requested AF gain (same 0.25 dB units as
 * cat_request_af_gain) through the mirror. No-op when automirror is off or
 * the sidetone range has not been discovered yet. */
void cat_sidetone_mirror_from_af_gain(uint16_t ag);

/* ---- T144: Semi QSK (break-in delay) ------------------------------------
 *
 * Michael KZ4LY / Gyula HA3HZ: receive comes back the instant a CW signal
 * ends, which chatters a relay behind a power amp - they want a configurable
 * hang time. The radio already has this (operation manual 1_04_001 S5.10):
 * "Semi QSK" picks Auto/Contest/a custom unit, and "Custom Semi QSK" is the
 * delay value when a custom mode is picked. MM path and list discovered
 * LIVE (not guessed) on bench1 2026-11-04 via the cat_raw dev endpoint -
 * see cat.c's own comment at CW_QSK_MODE_COUNT for the measurement. */
#define CW_QSK_MODE_COUNT 6

/* One of the strings cat_cw_qsk_modes() returns, exactly - "OFF", "Auto",
 * "Contest", "Custom dits", "Custom decidits" or "Custom ms". */
void cat_request_cw_qsk_mode(const char *mode);

/* 0..999 ms. Only meaningful when the mode is one of the three Custom
 * variants - the radio stores it regardless, this does not enforce that. */
void cat_request_cw_qsk_delay(int ms);

/* Ask the radio for both; same lazy-per-surface-open pattern as
 * cat_query_sidetone(). */
void cat_query_cw_qsk(void);

/* "" until the radio has answered at least once this session. */
const char *cat_get_cw_qsk_mode(void);

/* 0..999, or -1 if never read. */
int cat_get_cw_qsk_delay(void);

/* The fixed CW_QSK_MODE_COUNT-entry list, radio-measured, for building a
 * dropdown/selector. Never NULL. */
const char *const *cat_cw_qsk_modes(void);

/* ---- CW keyer speed (KS), in words per minute --------------------------
 *
 * Asked for by Ralph Hellmig on the group, 2026-10-10: there was no way to
 * set the keyer speed from anything but the radio's own encoder.
 *
 * ⭐ 0 IS A REAL VALUE, NOT "unset". The QMX operation manual, section 4.5:
 * "Setting speed to 0 enables Straight Key mode regardless of the keyer mode
 * setting". So 0 must pass through to the radio rather than being clamped
 * away as an empty field, and anything that caches this must not use 0 as
 * its sentinel - see the cache-sentinel rule that BP_CW already broke once.
 *
 * ⚠ THE RADIO IS THE AUTHORITY ON THE RANGE. The CAT manual documents KS as
 * "the specified number of words per minute" and states no limits, so this
 * sends what it is given and READS BACK what the radio settled on. Whatever
 * the QMX clamps to is what gets displayed, rather than a ceiling guessed
 * here and then shown as if it were the radio's. */
void cat_request_keyer_wpm(uint16_t wpm);

/* Ask the radio for its current keyer speed; the answer lands in
 * cat_get_keyer_wpm(). Same drawer-open/page-load read-back reasoning as AF
 * gain: a surface that shows a stale value is worse than one that shows
 * none. */
void cat_query_keyer_wpm(void);

/* Last keyer speed read back from the radio, in WPM. -1 until it has
 * answered - NOT 0, which is straight-key mode. */
int cat_get_keyer_wpm(void);

/* ---- RF gain (RG), Stan's suggestion via Samuel W7STF, 2026-08-07 ----------
 *
 * The QMX's per-band "RF gain (dB)" from its Band Configuration screen, exposed
 * over CAT as RG in BOTH 1_03 and 1_04 - no firmware gate needed. Range 0-99,
 * default 54 (operation manual: "RF gain (dB): 54 is the default. Valid values
 * for the parameter are 0 to 99"). Get answers "RG063" for 63 dB.
 *
 * Two things this is NOT:
 *  - not AF gain: AG is the volume in 0.25 dB steps, RG is plain dB. The
 *    commands look alike and are scaled differently.
 *  - not session-only: unlike Q9/Q3, the CAT manual does not mark RG as
 *    "current operating session only", and the same value is editable in the
 *    Band Configuration terminal app - so a write here changes the operator's
 *    stored per-band configuration. That is why the drawer commits on slider
 *    RELEASE rather than on every tick of a drag.
 *
 * It also moves the noise floor the panadapter is calibrated against, so a
 * change re-seeds flat mode's floor (see the drawer callback). */
#define CAT_RF_GAIN_DB_MAX  99
void cat_request_rf_gain(uint8_t db);

// ---- RIT (receiver incremental tuning) -------------------------------------
//
// Move the RECEIVE frequency without moving transmit - the thing you want when a
// caller is answering you slightly off your frequency (Roy KI0ER: "a Sasquatch
// tone below my centre frequency or a mosquito above me"). Positive = receive
// HIGHER. Real RIT, present in both 1_03 and 1_04, so unlike the CW transmit
// offset this needs no split trickery and no firmware gate.
//
// Writes are deferred to the poll task like every other CAT write, and the
// sequence is deliberately RC; then RU/RD - see cat.c, because RU/RD alone are
// absolute or relative depending on a QMX menu setting we cannot read.
//
// cat_get_rit_hz() returns what we last commanded, not a reading from the radio:
// the display needs it every frame (see ui_get_if_offset_hz), and it is our own
// value, so polling for it would be slower and would add a fifth competitor for
// this pipe.
#define CAT_RIT_MAX_HZ  500   /* plenty for pulling in an off-frequency caller */
void cat_request_rit_hz(int hz);
int  cat_get_rit_hz(void);

/* Ask the radio for the active band's RF gain; answer lands asynchronously in
 * cat_get_rf_gain(). Same drawer-open read-back reasoning as AF gain, with an
 * extra reason: RF gain is PER BAND, so the stored value goes stale the moment
 * the operator changes band. */
void cat_query_rf_gain(void);

/* Last RF gain read back from the radio in dB, or -1 if never read. */
int cat_get_rf_gain(void);

/* ---- Operator pause: release the radio -------------------------------------
 *
 * Stops all CAT traffic to the QMX so the operator can use the radio's own menu
 * or its Terminal Applications (Band Configuration), which speak over this same
 * CDC pipe - our 50 ms FA/MD/FW poll otherwise lands in the middle of whatever
 * they are doing. Also stands down the dead-stream and stuck-decode watchdogs,
 * which would otherwise read a deliberate menu visit as a fault and eventually
 * power-cycle the USB port under the operator's hands.
 *
 * Deliberately separate from cat_poll_hold()/cat_poll_release(): that flag belongs to the
 * FT8 TX burst and is cleared at the end of every burst, which would silently
 * cancel the operator's pause.
 *
 * Resuming re-runs the IQ-mode handshake, because leaving the QMX's menu can
 * drop IQ mode (Q9 is session state) and stop the audio stream. */
void cat_user_pause_set(bool paused);
bool cat_user_pause_active(void);

/* Queue a re-run of the Q9 IQ-mode enable+confirm handshake on the live link.
 * Cheap, invisible when IQ was already on, and the first thing worth trying
 * when the radio has stopped streaming audio while still answering CAT. */
void cat_request_iq_reassert(void);
/* Called when the CAT RX watchdog finds the radio silent. Returns true if the
 * host takes over the recovery (it closes and reopens its own serial port,
 * and that raises the normal disconnect). Weak, false on the Tab5. */
bool cat_link_silent_hook(void);

/*
 * Request a CW filter width (Hz). Deferred to the poll task as
 * "MMCW|CW passband=<hz>;" - the QMX rejects a Kenwood FW<nnnn>; set with ?;,
 * so the menu-manager item is the only thing that works. Thread-safe.
 */
void cat_request_cw_passband(uint32_t hz);

/* ---- CW keyer / decoder surface (CW page, v1.4) ---------------------------
 * Three commands, all present in QMX 1_03_002 AND 1_04 (verified against both
 * cached CAT manuals, docs/qmx-reference/):
 *   KY <text>;  radio keys the CW itself (timing, envelope, keyer settings);
 *               80-char TX buffer. The MANUAL says append-while-sending is OK
 *               and overflow answers ?; - ⚠ never measured on a QMX, which is
 *               why cw_txq.h waits for an empty buffer before the next chunk.
 *               Keying itself is proven on air (2026-09-30). NOTE the "Kenwood
 *               TS480 compatibility" System-Config setting changes the wire
 *               format (fixed 24-char padded); this speaks the compat-OFF form.
 *   KS / KSnnn; keyer speed get/set in WPM.
 *   TB;         returns + empties the QMX's own CW-decode buffer ("TBtnns;",
 *               t = KY chars remaining 0-9, 0 = receiving); polled ~1 Hz while
 *               the CW page is visible (cat_cw_poll_set_active). Decoded text
 *               is pushed to cw_screen_feed_decoded() (ui/cw_screen_view.h).
 * All writes deferred to the poll task per the cross-thread CAT rule. */
/* APPENDS expanded text to the CW transmit queue (cw_txq.h) - type-ahead.
 * Every chunk passes the band guard before it keys. Returns false when the
 * queue is full (the whole text is refused, never half of it). */
bool cat_request_cw_send(const char *text);
/* Drop text not yet handed to the radio; returns chars dropped. What the radio
 * already holds runs to the end - KY has no abort. Also runs on leaving the CW
 * page (cat_cw_poll_set_active(false)). */
int  cat_cw_send_cancel(void);
int  cat_cw_send_queued(void);                 /* chars waiting, not yet keyed */
/* ⚠ cat_request_keyer_wpm/cat_query_keyer_wpm/cat_get_keyer_wpm are declared
 * above with main's own signatures (uint16_t, no clamp) - this block used to
 * re-declare them as uint8_t and the merge of 2026-10-19 made that a
 * conflicting-types error. Main's keyer surface is the one that ships; only
 * the two CW-page-specific calls below are declared here. */
int  cat_get_cw_tx_remaining(void);           /* TB t-field: 0 = receiving, -1 = unknown */
/* T129: true while the radio transmits, WHOEVER keyed it (paddle included),
 * plus a short hang. From the CW-mode KD;SW; poll and any PC;SW; read. ⚠ Not
 * yet measured against a hand key - see tx_sense_note() in cat.c. Any task. */
bool cat_radio_transmitting(void);
void cat_cw_poll_set_active(bool active);     /* TB; poll while CW page visible */

/**
 * @brief Cooperatively pause/resume the background FA;/MD;/FW; poll loop.
 *
 * v0.12.0 (FT8 TX): while a TX burst owns the CDC-ACM link (sending
 * TX;/TA<freq>;/.../RX; at a precise 160 ms cadence), an interleaved poll
 * could desync the burst timing or garble the stream. The poll task checks
 * this flag cooperatively at the top of its loop (a plain vTaskDelay+continue
 * — never vTaskSuspend, which risks deadlocking on the driver's internal
 * mutex if the task is paused mid-transfer). Idempotent; safe to call from
 * any task.
 *
 * @param paused  true to pause polling, false to resume
 */
/* ⛔ IT IS A COUNT OF OWNERS, NOT A FLAG, AND THAT IS WHY.
 *
 * It WAS a plain bool, and five independent callers set it: the FT8 burst, the
 * WSPR burst, the QMX RTC read and the GPS tick. Last writer won, so one owner
 * released another's hold.
 *
 * Measured on bench dev 2026-10-02, inside a live 110.6 s WSPR transmission:
 *
 *   295201 background poll PAUSED        <- the burst takes the link
 *   325934 background poll PAUSED        <- cat_query_qmx_time() takes it again
 *   325955 background poll resumed       <- ...and releases it. The burst's
 *   325955 QMX RTC time: 19:06:32           hold is gone, 80 s before the end
 *   405804 background poll resumed       <- the burst releases what is already free
 *
 * For those 80 seconds the poll task sent FA;/MD;/FW; every 50 ms to a radio
 * that was keyed - the exact interleaving this mechanism exists to prevent.
 * The RTC read runs every 300 s, so it lands inside roughly 4% of FT8 bursts
 * too, and those are only 12.6 s long.
 *
 * Holding is counted now, so releasing one owner's hold cannot release
 * another's, and the log names who. A caller that must not merely queue behind
 * a burst but must NOT RUN AT ALL during one - anything that writes to the
 * radio - still has to ask cat_poll_held_by_other() first. */
typedef enum {
    CAT_HOLD_TX_BURST  = 1u << 0,   /* an FT8 or WSPR burst owns the link */
    CAT_HOLD_TIME_SYNC = 1u << 1,   /* the GPS tick or the QMX RTC read */
    /* A terminal session on the radio's second port. Measured on bench1
     * 2026-12-16: with FA;/MD;/FW; running, "O:One" on the SSB Calibration
     * screen did nothing in two tries; with the poll paused it started. The
     * same keys work from PuTTY, where nothing polls CAT. Unbounded, unlike the
     * other two: a retune is refused, not deferred. */
    CAT_HOLD_TERMINAL  = 1u << 2,
} cat_hold_t;

void cat_poll_hold(cat_hold_t who);
void cat_poll_release(cat_hold_t who);

/* True when anyone OTHER than `me` is holding the link. The question a caller
 * asks before writing to the radio. */
bool cat_poll_held_by_other(cat_hold_t me);

/* ⛔ A "FORCED" FREQUENCY WRITE CAN STILL BE DEFERRED, AND IT RETURNS ESP_OK.
 * cat_set_frequency_forced() is forced against the 200 ms RATE LIMITER only.
 * If a burst owns the pipe the write is parked in s_pending_freq_hz and sent
 * seconds later, and the caller is told nothing.
 *
 * That cost a real fault on 2026-09-19: the spur map's 25 Hz nudge was
 * deferred, its own restore went out FIRST, and the nudge then landed seven
 * seconds later - leaving the radio 25 Hz high, which is precisely what that
 * code's "always restore, forced" comment claimed to prevent.
 *
 * So anything that writes a frequency it intends to take back needs both of
 * these: ask BEFORE writing, and withdraw the parked write if it never
 * arrived. The withdrawal is value-matched so it can only ever cancel the
 * caller's OWN write, never an operator band change parked in the same slot
 * (it is one slot, last-one-wins). */
bool cat_poll_is_paused(void);
bool cat_cancel_pending_freq_if(uint32_t freq_hz);

// Close the CAT link deliberately, on our way out - see util/usb_shutdown.h.
// Sends TA0;RX; first so the radio is never left keyed, then tears the CDC
// handle down using the same poll-task-aware sequence the disconnect path uses.
// Safe to call with nothing open.
void cat_usb_shutdown(void);

#define CAT_MAX_BANDS 16

typedef struct {
    char     name[8];      // e.g. "40"
    uint32_t center_hz;    // Frequency center from band config
} cat_band_entry_t;

/**
 * @brief Get the band list read from QMX at connect time.
 * @param out_count  number of valid entries populated
 * @return pointer to static array of cat_band_entry_t
 */
const cat_band_entry_t *cat_get_band_list(int *out_count);

/* True when the radio reports this band by name, OR when CAT has not reported
 * its band list yet (then everything is allowed - see the note in cat.c).
 * Every list of bands offered to a USER must pass through this; the Tab5
 * screens have always filtered, the web server did not. */
bool cat_radio_has_band(const char *name);

/* === BAND-LIST TEST STUB (Brian WA6JFK, 2026-10-04). KEPT DELIBERATELY -
 * not a temp instrument, do not delete it at a cleanup; see the note in cat.c.
 * Pretend the radio reports only these bands, e.g. "160,80,60,40,30,20".
 * RAM only, cleared by a reboot. NULL or "" restores the real list.
 * Returns the number of bands now stubbed, or -1 when cleared. */
int cat_band_stub_set(const char *csv);

/**
 * @brief Set the QMX's onboard real-time clock (time-of-day only, no date).
 *
 * Sends TM<hh><mm><ss>; (Kenwood/QMX-specific CAT command). Used to keep
 * the QMX RTC in sync with UTC whenever this device has a good time
 * source (SNTP), so the QMX RTC can later serve as a fallback time
 * source for FT8 when there's no WiFi (e.g. POTA).
 *
 * @return ESP_OK on send, ESP_ERR_INVALID_ARG if hour/min/sec out of range,
 *         ESP_ERR_INVALID_STATE if QMX not connected.
 */
esp_err_t cat_set_qmx_time(int hour, int min, int sec);

/**
 * @brief Query the QMX's onboard real-time clock (time-of-day only, no date).
 *
 * Sends "TM;" and blocks briefly (pausing the background poll loop) for
 * the "TMhhmmss;" response. Used as a fallback UTC time-of-day source for
 * FT8 slot alignment when SNTP/WiFi is unavailable.
 *
 * @return ESP_OK and out_hour/out_min/out_sec populated on success,
 *         ESP_ERR_INVALID_STATE if QMX not connected/ready, ESP_FAIL on
 *         a bad/missing response.
 */
esp_err_t cat_query_qmx_time(int *out_hour, int *out_min, int *out_sec);

/**
 * GPS second-tick sync (for a GPS-disciplined QMX+). Rapidly polls TM; and
 * catches the instant the seconds field ticks over - the true GPS second
 * boundary - so the caller can phase-lock the clock to the GPS beat (~+/-one TM
 * round-trip, drift-free) instead of the +/-1 s naive whole-second apply.
 *
 * @param out_flip_us esp_timer_get_time() at the moment the flipping TM
 *        response landed; out_hour/min/sec are the NEW second at that flip.
 * @return ESP_OK on a caught flip; ESP_ERR_INVALID_STATE if not ready or the
 *         CDC pipe is busy (e.g. FT8 TX); ESP_ERR_TIMEOUT if no flip in ~1.3 s.
 */
esp_err_t cat_gps_tick_sync(int *out_hour, int *out_min, int *out_sec, int64_t *out_flip_us);

// #146: tell CAT that a TX stop command (TA0; / RX;) was lost, so the radio may
// still be keyed. The poll task re-asserts RX; on every cycle that succeeds
// until it gets through - a burst-local retry cannot cover a link that stays
// down longer than the burst is willing to wait, which is what left Roy KI0ER's
// QMX transmitting until he power-cycled it.
void cat_request_force_rx(void);
bool cat_force_rx_pending(void);

/* ⛔ DELIBERATE TEST ENTRY POINT for the band-scan restore (John W5JSS).
 *
 * The bench QMX's "Band config." menus do not move the dial, so the restore
 * branch is unreachable on this hardware however many CAT link-ups are watched.
 * This runs the REAL restore with a "where the scan found it" the caller
 * supplies: a known-wrong value makes the radio move, which is the only way the
 * FA;/MD; writes have ever gone out.
 *
 * Reached from POST /api/cmd {"action":"band_scan_restore_test", ...}. Nothing
 * calls it in normal operation; it sends no TX. */
void cat_band_scan_restore_test(uint32_t pre_freq, char pre_mode_digit);
