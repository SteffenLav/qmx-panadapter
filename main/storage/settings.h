#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>   // size_t (settings_get_activation_ref)
#include <strings.h>  // strcasecmp, for port_a_mode_parse below

#ifdef __cplusplus
extern "C" {
#endif

// FT8 CQ-run reply filters: up to two "include" and two "exclude" terms,
// each independently enabled, matched against the *whole* decoded message
// text (so POTA/SOTA tags, country prefixes, grids etc. are all fair game,
// not just the callsign). Plus two standalone toggles.
#define FT8_FILTER_TEXT_LEN 16

// How the robot ranks eligible CQ callers when several pass the filters in the
// same slot. (Stored as uint8_t robot_priority.)
typedef enum {
    FT8_ROBOT_PRI_STRONGEST = 0,  // highest SNR first (best chance of completing)
    FT8_ROBOT_PRI_WEAKEST   = 1,  // lowest SNR first (help the weak ones / ragchew DX hunt)
    FT8_ROBOT_PRI_DISTANT   = 2,  // greatest great-circle distance from our grid (DX)
} ft8_robot_priority_t;

// PORT.A (HY2.0-4P) ownership. ONE field, because the connector has one cable
// and two would be free to disagree: the remote power-cycle relay drives
// GPIO53/54 from boot, the Unit GPS v1.1 talks UART on exactly those pins, and
// nothing physical can tell us which is plugged in (no cable detect). Absent
// NVS key means relay, so an upgrade never moves a
// pin. 2 is reserved for a future Grove accessory so this enum never has to be
// renumbered underneath a persisted value.
typedef enum {
    PORT_A_MODE_RELAY    = 0,  // relay harness owns the pins (default)
    PORT_A_MODE_UNIT_GPS = 1,  // Unit GPS v1.1 UART owns the pins
} port_a_mode_t;

/* The mode's string form and its sanity rule, as static inline rather than as
 * functions in settings.c: config_io needs the strings, settings.c needs the
 * rule, and test/port_a_mode_harness.c needs BOTH without linking NVS (which
 * is the only thing settings.c cannot do on a host). A round-trip that has to
 * boot a device to be checked is a round-trip nobody checks. */
static inline const char *port_a_mode_str(uint8_t mode)
{
    return mode == PORT_A_MODE_UNIT_GPS ? "unit_gps" : "relay";
}

/* Anything that is not a mode this build implements resolves to relay: 2 is a
 * reserved Grove slot, the rest is NVS noise. The default of an ABSENT key is
 * the same value (0), so "no key", "corrupt key" and "operator chose relay"
 * are one answer - the pins stay driven the way they were before this setting
 * existed. */
static inline uint8_t port_a_mode_normalize(uint8_t raw)
{
    return raw == PORT_A_MODE_UNIT_GPS ? PORT_A_MODE_UNIT_GPS : PORT_A_MODE_RELAY;
}

/* Decode half of the config-file round trip. Anything that is not exactly
 * "unit_gps" (case-insensitive) means relay, so a hand-edited backup can only
 * ever select between the two cables, never a third state. */
static inline uint8_t port_a_mode_parse(const char *val)
{
    return (val && strcasecmp(val, "unit_gps") == 0) ? PORT_A_MODE_UNIT_GPS
                                                     : PORT_A_MODE_RELAY;
}

/* ============================ RX INPUT SOURCE ==============================
 *
 * Where the receive samples come from. ONE field, and the sources are
 * mutually exclusive in HARDWARE, not by policy:
 *
 *   The ES7210 capture side needs the I2S RX channel. Bringing it up claims a
 *   second GDMA channel and more DMA-capable RAM, and that starves the USB
 *   host's endpoint allocation so CDC-ACM/CAT cannot claim its endpoints
 *   (see audio/rx_audio.c's preopen, which creates a TX-ONLY channel for
 *   exactly this reason). So a jack source and a USB radio cannot both run.
 *   Asked 2026-10-10, he ruled that no practical application needs both.
 *
 * ⛔ THE SOURCE IS LATCHED AT BOOT and a change needs a restart. USB host
 * start and the I2S channel layout both happen once in app_main() before any
 * of this is reachable, and tearing the USB host down live is the operation
 * that wedges the QMX (#74). The setter therefore only records the choice.
 *
 * ⚠ TWO OF THE FOUR ARE DECLARED BUT NOT IMPLEMENTED. They are in the enum so
 * the numbering never has to move underneath a persisted value, and they are
 * shown disabled in the UI rather than hidden, so the surface does not lie
 * about what the hardware can do. rx_source_implemented() is the gate.
 */
typedef enum {
    RX_SOURCE_QMX_USB    = 0,  // QMX / QMX+ over USB UAC: 24-bit stereo IQ (default)
    RX_SOURCE_GENERIC_IQ = 1,  // reserved: some other IQ source. NOT IMPLEMENTED
    RX_SOURCE_LINE_IN    = 2,  // 3.5 mm jack, mic ring -> ES7210 ch3. REAL audio, one channel
    RX_SOURCE_MIC_INT    = 3,  // internal microphones (ES7210 ch0/ch2). NOT IMPLEMENTED
} rx_source_t;

/* Does THIS build actually have a working path for the source? Everything
 * else must fall back rather than leave the operator with a dead receiver. */
static inline bool rx_source_implemented(uint8_t src)
{
    return src == RX_SOURCE_QMX_USB || src == RX_SOURCE_LINE_IN;
}

/* Is the source a REAL (single-channel) signal rather than complex IQ?
 *
 * This is the one bit the DSP has to branch on. A real source has no
 * quadrature channel, so the spectrum would be mirrored about the tuned
 * centre if it were fed to the IQ chain unchanged. line_in.c synthesises the
 * quadrature with a Hilbert transform before the ring, and the FT8/JS8/WSPR
 * capture branch skips its fs/4 mixer, because a real source's audio is
 * already at baseband and there is no +12 kHz IF to move. */
static inline bool rx_source_is_real(uint8_t src)
{
    return src == RX_SOURCE_LINE_IN || src == RX_SOURCE_MIC_INT;
}

/* Anything this build does not implement resolves to the QMX, which is the
 * value an ABSENT key also reads as (0). So "no key", "NVS noise" and "a
 * source a NEWER firmware offered before the operator downgraded" are one
 * answer: the radio that was working before this setting existed. */
static inline uint8_t rx_source_normalize(uint8_t raw)
{
    return rx_source_implemented(raw) ? raw : RX_SOURCE_QMX_USB;
}

static inline const char *rx_source_str(uint8_t src)
{
    switch (src) {
    case RX_SOURCE_GENERIC_IQ: return "generic_iq";
    case RX_SOURCE_LINE_IN:    return "line_in";
    case RX_SOURCE_MIC_INT:    return "mic_int";
    default:                   return "qmx_usb";
    }
}

/* Decode half of the config-file round trip. An unknown string, or one naming
 * a source this build cannot run, means the QMX - a hand-edited backup can
 * never select a source that does not work. */
static inline uint8_t rx_source_parse(const char *val)
{
    if (!val) return RX_SOURCE_QMX_USB;
    if (strcasecmp(val, "line_in")    == 0) return RX_SOURCE_LINE_IN;
    if (strcasecmp(val, "generic_iq") == 0) return rx_source_normalize(RX_SOURCE_GENERIC_IQ);
    if (strcasecmp(val, "mic_int")    == 0) return rx_source_normalize(RX_SOURCE_MIC_INT);
    return RX_SOURCE_QMX_USB;
}

/* Line-in analogue gain, in dB, as the ES7210 actually quantises it.
 *
 * ⛔ 0 dB IS THE DEFAULT AND IT IS DELIBERATE. The mic test build that Tony
 * ran used the driver's own init value of 30 dB on all four channels
 * (es7210.c's _es7210_set_channel_gain(codec, 0xF, 30.0)), and he reported
 * "very sensitive, a lot of pickup on channel 3 even without anything
 * connected" - which is what 30 dB on an unterminated input looks like, not a
 * hardware fault. He fed it a headphone output through a 6:1 (-15.6 dB) lead
 * and still hit nearly full scale. A line-level source therefore wants no
 * analogue gain at all; an electret capsule is what the 30 dB was for.
 *
 * ⚠ The default is reasoned from Tony's one report, not measured here. The
 * level meter beside the control is how the operator actually sets it.
 *
 * The part takes 3 dB steps from 0 to 30 (es7210.c's get_db()), so the
 * control steps in 3 dB and anything else would be a number that silently
 * rounds. The steps above 30 (34.5/36/37.5) are not offered: they exist for
 * microphone capsules and would only invite clipping on a line input. */
#define LINE_IN_GAIN_DB_MAX  30
#define LINE_IN_GAIN_DB_STEP 3

static inline uint8_t line_in_gain_db_normalize(uint8_t raw)
{
    if (raw > LINE_IN_GAIN_DB_MAX) return LINE_IN_GAIN_DB_MAX;
    return (uint8_t)((raw / LINE_IN_GAIN_DB_STEP) * LINE_IN_GAIN_DB_STEP);
}

/* RTTY receive settings (R019). One blob; valid = 0 means "never set" and
 * rtty_rx.c keeps its own defaults (45.45 Bd, 170 Hz, AFC + squelch on), so
 * those live in one place. The decoder's on/off is not here - the page
 * decides that. */
typedef struct {
    int16_t  offset_hz;     /* tone centre, RF offset from the dial */
    uint16_t shift_hz;
    uint16_t baud_x100;     /* 4545 = 45.45 Bd */
    uint8_t  reverse, afc, squelch;
    uint8_t  valid;
    uint8_t  auto_mode;     /* R028. ⚠ 10 -> 12 bytes: a blob saved before
                             * R028 fails the size check once and the RTTY
                             * settings come back as defaults (never released) */
} settings_rtty_t;

/* RTTY contest mode (R030). Its own blob, NOT the CW page's contest name or
 * serial: a CW contest left set must not stamp RTTY QSOs, and the CW counter
 * advances on SEND while this one advances on LOG (a repeated Exch must send
 * the same number). exch = the sent exchange: "" sends the serial (%03u),
 * anything else is sent as it is (a zone, a state). */
typedef struct {
    uint8_t  on;
    uint8_t  pad;
    uint16_t serial_next;   /* 1-based; 0 = never set, read as 1 */
    char     name[24];      /* CONTEST_ID, e.g. "WAE-DX-RTTY" */
    char     exch[12];
} settings_rtty_contest_t;

typedef struct {
    bool incl_en[2];
    char incl_text[2][FT8_FILTER_TEXT_LEN];
    bool excl_en[2];
    char excl_text[2][FT8_FILTER_TEXT_LEN];
    bool excl_worked_before; // skip callers already in the ADIF log (enforced since the robot landed)
    bool excl_plain_cq;      // hide bare "CQ ..." rows, show only replies to us
    bool incl_cq_only;       // show ONLY "CQ ..." rows (display filter; does not affect auto-reply)
    // --- Robot (auto-answer) — appended; old NVS blobs read back 0 (=off, STRONGEST) ---
    bool    robot_en;        // auto-answer CQ callers with no tap (default off)
    uint8_t robot_priority;  // ft8_robot_priority_t: which caller to pick first
    // --- Skip TX1 — appended; old NVS blobs read back 0 (=off) ---
    bool    skip_tx1;        // pounce: first TX is a signal report (skip grid exchange),
                              // straight into the roger/RR73 wait - see ft8_qso_start()
    // --- Auto-work pileup — appended; old NVS blobs read back 0 (=off) ---
    bool    auto_pileup;     // on QSO completion, auto-pounce the strongest waiting
                              // pileup caller instead of resuming CQ (unattended TX)
    // --- Manual pick while running CQ — appended; old NVS blobs read back 0 (=off) ---
    // Eric K3FNB: "When I am activating a park, I sometimes like to be a bit more
    // engaged ... could you have an option where I have to tap on a caller/hunter
    // in order to initiate the exchange? I don't mind the firmware automating the
    // rest." So this gates ONLY the decision of WHO to work. Once a caller is
    // tapped the exchange runs itself exactly as before.
    bool    cq_manual_pick;  // running CQ: never auto-answer a caller, wait for a tap
    // --- Max age in the decode list — appended; old NVS blobs read back 0 ---
    // How long a station stays in the LIVE decode list with no fresh decode,
    // in seconds - was the fixed FT8_ROW_STALE_SEC (90) in ft8_screen.c, now
    // operator-tunable (30/45/60/75/90) from the Filter modal. Deliberately
    // NOT applied to the pileup list, which has no expiry of its own by
    // design (ft8_pileup.h) - this only ever shortens/lengthens how long a
    // row survives in the live table. 0 means "never written" (an NVS blob
    // from before this field existed), read as "use the 90 s default", NOT
    // as "expire instantly" - see ft8_screen.c's row_stale_sec().
    uint8_t max_age_sec;
    /* --- Keep other CQs visible during my own CQ run - appended; old NVS
     * blobs read back 0 (=off), which is the behaviour everyone had before.
     *
     * Randy N4OPI, 2026-10-02: "When calling CQ in FT8 with the WebUI, the
     * decode list never shows other CQ callers... It would be nice to know if a
     * station of particular interest is calling CQ during my listening time
     * slot so I could take a break from calling CQ and make a quick contact."
     *
     * ⛔ It was not a setting at all before this: ft8_qso_cq_filter_active()
     * hid every plain CQ row for the whole of a CQ run, unconditionally, so
     * there was nothing he could have turned off - which is why he went looking
     * through the filters and found none that explained it. The hide exists so
     * replies addressed to us are not buried; this makes it the operator's
     * choice rather than ours. */
    bool    cq_show_others;  /* running CQ: keep other stations' CQ rows visible */
    /* --- Hide worked-before stations from the decode lists - appended, so
     * old NVS blobs read back 0 (=off) and nothing changes for anyone who
     * does not ask for it.
     *
     * Randy N4OPI, 2026-10-16: "I would expect that with this checked, worked
     * before stations wouldn't show up at all". The checkbox he meant is
     * excl_worked_before above, which gates who the MACHINE calls and hides
     * nothing - 5deb388d relabelled it "Never auto-call worked-before" so it
     * stops promising a list change.
     *
     * ⛔ A SEPARATE SWITCH, NOT A SECOND MEANING FOR THAT ONE. Operator's
     * decision 2026-10-20. The two are genuinely different questions: an
     * operator hunting new stations wants them gone from the list, and an
     * operator who works duplicates on purpose still wants the machine to
     * leave them alone. Folding both onto excl_worked_before would force one
     * answer on whoever wanted the other.
     *
     * Display only, and the row grey (ft8_screen_view.c) stays unconditional:
     * with this off, a worked-before station is still dimmed, which is what
     * everyone has today. */
    bool    hide_worked_before;
    /* --- Decline a CQ aimed at a group we are not in - appended, so old NVS
     * blobs read back 0 (=off) and nothing changes for anyone who does not ask.
     *
     * Randy N4OPI, 2026-10-21: "someone calling 'CQ DX <theirUScall>' or
     * 'CQ <some state I don't live in> <theircall>' is looking for a specific
     * group of stations that I do not belong to."
     *
     * ⛔ A DIFFERENT FEATURE from the Skip button, and the sent reply says so:
     * this is the robot deciding not to answer at all, where Skip ends an
     * exchange already running.
     *
     * The judgement lives in ft8_directed_cq.c and is deliberately
     * under-confident - only "CQ DX" from our own entity and US state calls
     * when we are not in the USA are declined. Continent calls are not judged
     * at all. Declining wrongly costs a contact; answering a CQ that was not
     * for us costs one slot. */
    bool    robot_skip_directed_cq;
    /* --- A tap on a decode row starts the automatic QSO at once, as a long
     * press does, instead of opening the Confirm window. Appended, so an old
     * NVS blob reads back 0 (=off) and nothing changes for anyone who does
     * not ask. Operator, 2026-11-24: "it can be a race to actually get to work
     * a station asap after discovering it" - the Confirm window costs a
     * second tap and can lose the slot. The closing 73 still opens the
     * window: there is no exchange left to automate. */
    bool    tap_auto_work;
    /* --- Keep calling a station that is busy with someone else (issue #30,
     * Dan AD8LV, 2026-12-01), for the operator's OWN pounces. Off = today's
     * busy-abandon + 5-minute recall. On = keep calling every cycle as WSJT-X
     * does while Enable TX is lit, until the ordinary timeout; in a pile that
     * is the only thing that gets a weak station through, because the DX
     * picks from whoever is calling when they finish. The robot and
     * Auto-work-pileup keep moving on: they chose the target off a list.
     * Appended - an old NVS blob reads back 0 (off). */
    bool    keep_calling_busy;
    /* --- DXCC roster (issue 25, Dan AD8LV) - appended; an old NVS blob reads
     * back 0: show everyone, wanted = new entity, count Mixed. The COUNTRY
     * cell's colour is unconditional (award.c); these only filter the list. */
    bool    roster_only_wanted;  // display only: hide rows whose entity is not wanted
    uint8_t roster_wanted;       // 0 = new entity (or new band in band mode), 1 = not confirmed
    uint8_t roster_band_mode;    // 0 = Mixed (any band), 1 = the band the row was heard on
    /* Slice 2 - appended, an old blob reads back 0 (off). */
    bool    roster_lotw_only;    // hide calls with no LoTW upload in 183 days. Never hides
                                 // a new entity / new band (the DXpedition exemption,
                                 // award_roster_shown) or while the list is not loaded.
    bool    roster_new_calls;    // a call never worked on any band is also wanted
    bool    roster_rr73_cq;      // CQ only: a station signing off (RR73/RRR/73) counts as calling
    /* Slice 3 - appended, an old blob reads back 0 (off). */
    bool    roster_wavelog;      // pull confirmations from Wavelog (the Cloudlog URL/key/
                                 // station) at start and every 6 h - wavelog_pull.h
    /* States (issue 25 item 1) - appended, an old blob reads back 0 (none). */
    uint8_t roster_sub_groups;   // bit g = also want a State/province of subdiv group g
                                 // (subdiv.h: 0 US, 1 CA, 2 AU, 3 JA, 4 RU, 5 CN, 6 MX, 7 DE)
} ft8_filters_t;

// Power calibration ("Calibrate Power" WSPR-drawer button, main/ui/
// power_cal_modal.c): a per-band table of measured RF output at a sweep of
// Max. PA voltage settings, built against a dummy load by keying a real
// DiGi TA<freq>; tone - the same primitives a WSPR/FT8 burst is built from.
//
// This is a property of the RADIO'S HARDWARE, not an operator preference -
// deliberately NOT part of config export/import (a restored config on a
// different physical QMX would carry the wrong radio's numbers).
//
// 1.0-12.0 V, average 0.25 V steps: the QMX operation manual (op_104.txt,
// "Max. PA voltage") states a setting below ~1 V has no further effect -
// leakage from the 74ACT08 driver chip through to the LPF sets the real
// floor - so there is nothing to gain by sweeping lower. WSPR is commonly
// run at 10-27 dBm (10-500 mW), well below the ~1 W a plain 5-point sweep
// bottomed out at, hence the resolution: this range is where it actually
// matters.
//
// ⚠ "0.25 V steps" is an AVERAGE, not a literal step size - the CAT `MM`
// Set for this field is `%u.%u`, one decimal digit, so the radio itself
// only accepts 0.1 V granularity (1.25 V cannot be asked for; 1.2 or 1.3
// can). The table alternates +0.3/+0.2 V (see s_test_voltage_x10 in
// power_cal_modal.c) so every individual point is something the radio can
// actually be set to, while the sequence averages the finer resolution.
// Widened 0.5 -> ~0.25 V, 2026-09-15, for the 23 dBm (200 mW) - 27 dBm
// (500 mW) gap the operator found unexpectedly coarse (2.5 V vs 4.0 V, no
// calibrated point between them) - operator: "there seems to be a huge PA
// diff between 23 and 27 dBm ... maybe we need more steps in-between".
//
// ⛔ THIS DOES NOT HELP BELOW ~20 dBm (100 mW). The QMX's own `PC;` power
// readback only resolves to about 100 mW - the radio cannot itself tell
// 0 mW from 50 mW apart - so 0/3/7/10/13/17 dBm will always read `--`
// regardless of sweep density. That is an instrument floor of the
// measurement technique, not something more calibration points can fix;
// verifying anything below it needs a different measurement path (an
// external power meter or attenuator), which this feature does not have.
#define PWRCAL_STEPS     45   // 1.0 V to 12.0 V, 44 steps averaging 0.25 V (see s_test_voltage_x10)
#define PWRCAL_MAX_BANDS 16   // one row per legal_band_edges() band is plenty

typedef struct {
    char     band[8];                   // adif_log_band_for_freq() string, e.g. "20m"; "" = unused slot
    uint8_t  voltage_x10[PWRCAL_STEPS]; // test points actually reached, tenths of a volt; 0 = unset
    uint16_t watts_x100[PWRCAL_STEPS];  // measured PC; output at that point, hundredths of a watt; 0 = not measured
    uint32_t cal_unix_time;             // time(NULL) when this row was last (re)measured, 0 = never
} pwr_cal_band_t;

typedef struct {
    pwr_cal_band_t bands[PWRCAL_MAX_BANDS];
} pwr_cal_table_t;

// The operator's own target output power per band - a PREFERENCE, unlike
// pwr_cal_table_t above (a fact about the radio's hardware). Deliberately
// separate: an operator's "I want 1 W on 20m" survives a recalibration or a
// different radio in a way the measured voltage that satisfies it never
// could. Independent of, and unrelated to, WSPR's own declared-power dBm
// (wspr_tx_dbm) - operator, 2026-09-15: "1 W for WSPR, whatever I want for
// FT8/CW/SSB" - two different numbers on the same band, on purpose.
//
// 0 = never set on this band (band[0] == '\0' for an unused slot, same
// convention as pwr_cal_table_t).
typedef struct {
    char     band[8];
    uint16_t target_w_x100;   // hundredths of a watt
} pwr_target_band_t;

typedef struct {
    pwr_target_band_t bands[PWRCAL_MAX_BANDS];
} pwr_target_table_t;

// User-defined physical-keyboard shortcuts (#233).
//
// A binding is a modifier plus a key plus an ACTION ID. The id is what is
// stored, never a function pointer or a menu position - so reordering the
// action list in a later firmware cannot silently repoint somebody's Ctrl+M at
// something else. Adding new actions is safe; RENUMBERING existing ones is not.
//
// Ctrl (0x01) and Alt (0x04) are the only modifiers this keyboard exposes -
// measured, see the shortcut block in ui.c. Sym and Aa are consumed by the
// keyboard's own MCU.
#define KBD_BINDINGS_MAX 24
typedef struct {
    uint8_t mods;      // 0x01 Ctrl, 0x04 Alt
    char    key;       // lower-case ASCII
    uint8_t action;    // ui_kbd_action_* id; 0 = unbound/empty slot
} kbd_binding_t;

typedef struct {
    uint8_t       n;                        // how many slots are in use
    kbd_binding_t b[KBD_BINDINGS_MAX];
} kbd_bindings_t;

// All persisted settings. Floats are stored as raw 32-bit bit-patterns
// in NVS (NVS doesn't have a native float type).
typedef struct {
    float db_min;       // spectrum/waterfall floor (dBm)
    float db_max;       // spectrum/waterfall ceiling (dBm)
    float ema_alpha;    // spectrum EMA smoothing (0..1)
    bool  iq_enabled;   // I/Q balance correction on/off
    bool  flat_mode;    // Phase 5.12: flat-spectrum view (per-bin floor)
    char  wifi_ssid[33];   // WiFi SSID (32 chars + NUL, IEEE max)
    char  wifi_pass[65];   // WiFi password (64 chars + NUL, WPA2 max)
    // Static IP (Randy N4OPI). An EMPTY wifi_ip means DHCP, which is the
    // default and the only state an existing unit can be in after an upgrade -
    // so this cannot change anyone's network by appearing. All four are edited
    // as one set and share one dirty bit, the same way the LoTW station fields
    // do. Stored as dotted text so the config export stays readable and a
    // half-typed address is visibly wrong rather than silently a number.
    char  wifi_ip[16];     // e.g. "192.168.1.50"; empty = use DHCP
    char  wifi_mask[16];   // e.g. "255.255.255.0"; empty defaults to /24
    char  wifi_gw[16];     // e.g. "192.168.1.1"
    char  wifi_dns[16];    // e.g. "192.168.1.1"; empty falls back to the gateway
    uint32_t last_vfo_hz; // last QMX VFO frequency in Hz (0 = unknown)
    uint32_t ft8_freq_hz; // last FT8 preset frequency in Hz (persisted so FT8 mode doesn't inherit the panadapter's VFO; default 14074000)
    /* T89: FT4 and JS8 keep their OWN last frequency. One shared slot meant
     * leaving JS8 on 14.078 and coming back to FT8 landed on 14.078 - the
     * three sub-modes have different calling frequencies on every band, so one
     * slot cannot describe where you were. Read and written through
     * settings_get_ftx_freq_hz()/_set_, never field by field. */
    uint32_t ft4_freq_hz; // last FT4 preset frequency in Hz, default 14080000
    uint32_t js8_freq_hz; // last JS8 preset frequency in Hz, default 14078000
    uint16_t cw_pitch_hz;  // CW sidetone offset in Hz (default 700)
    uint8_t  colormap_idx; // waterfall colour map: 0=Thermal 1=Viridis 2=Turbo 3=Grayscale
    uint16_t spectrum_h;   // T216: spectrum height in px (100..400); the waterfall takes the rest
    char     my_callsign[16];  // operator callsign for FT8 (15 chars + NUL)
    char     my_grid[8];       // Maidenhead grid (6 chars + NUL, e.g. "JO45ab")
    /* US state/province, two letters, upper case, EMPTY when not set.
     * Only the directed-CQ filter uses it: the grid gives a position but not
     * a reliable state line, so a "CQ TX" cannot be declined from the grid
     * alone. Randy N4OPI asked for exactly this field. */
    char     my_state[4];
    int16_t  cw_cal_hz;        // CW LO trim (Hz), default -60, range +/-100
    /* T90: the far station's own low-cut, in Hz, subtracted from the SSB
     * edge estimate to reach their suppressed carrier. A trim and not a
     * constant because the filter belongs to THEIR rig - 300 is common, some
     * run 200, some 100 - and one on-air station is not a calibration. */
    uint16_t sb_lowcut_hz;     // SSB auto-tune low-cut trim (Hz), default 300, range 0..600
    float    zoom_factor;      // spectrum/waterfall zoom, 1.0=full, max 24.0
    uint8_t  brightness_pct;   // LCD backlight brightness, 0..100, default 100
    /* Last UI mode: 0=Panadapter, 1=FT8, 3=WSPR (default 0). All three are
     * restored at boot as of the 2026-08-28 WSPR launch - where the Tab5 was
     * left is where it wakes up, including after a flash, since a flash writes
     * only the app and leaves NVS alone.
     *
     * WSPR restore is still gated on wspr_feature_enabled(), so disabling the
     * feature cannot leave a unit booting into a page it no longer offers. Until
     * the launch, WSPR fell through to Panadapter on purpose - a mode that
     * shipped dark should not have been sticky across a reboot. */
    uint8_t  last_ui_mode;
    uint32_t last_unix_time;   // last UTC unix time seen from SNTP (0 = never synced)
    /* WHO last set the DATE - a date_src_t from time_sync.h, 0 = nobody we
     * trust. Stored beside last_unix_time because the pair is what makes the
     * supercap RTC believable at boot: a time alone cannot say where it came
     * from, and another firmware writing the RTC leaves our record untouched.
     * See rtc_date_is_trustworthy() in time_sync.c (royord, #18). */
    uint8_t  date_src;
    char     cq_msg[3][28];    // 3 user-editable CQ message presets (FT8 TX)
    uint8_t  cq_sel;           // which CQ preset is active, 0..2 (default 0)
    uint8_t  cq_max_calls;     // auto-stop CQ after N unanswered calls, 0=never (default 0)
    char     cw_msg[6][44];    // 6 CW macros, SET A "General" ({MYCALL}/{PARK} macros; see cw_screen_view.c)
    char     cw_msg_b[6][44];  // 6 CW macros, SET B "Contest" - same slots, same ladder indices
    uint8_t  cw_msg_set;       // which set is active/edited: 0 = General, 1 = Contest (default 0)
    char     cw_park[16];      // POTA park reference for the {PARK} macro (e.g. "US-1211")
    bool     cw_rst_cut_nines; // {RST} macro expands "5NN" (both 9s cut) instead of "599" when true (default false)
    uint16_t cw_serial_next;  // {SERIAL} macro - next contest serial to send, 1-based (default 1)
    char     cw_contest_name[24]; // contest name/ID, empty when not running one - see accessor below
    bool     cw_sim_en;        // CW phantom practice - SEPARATE from sim_mode_en (default false)
    /* MASTER SWITCH FOR THE CW PAGE. It keys the radio over CAT KY and still
     * has NO WAY TO ABORT a message once sent (tested on the bench: neither
     * RX; nor a mode bounce stops one) - that has not changed.
     *
     * DEFAULT ON from v1.24.0 (operator, same release). It shipped labelled
     * beta for the abort gap until the operator dropped the label
     * (2026-11-15); the docs still state the gap plainly.
     *
     * ⚠ Off still does not mean "costs nothing" - the page's .bss is linked
     * in either way, exactly as wspr_en's note says.
     *
     * Still no drawer control to switch it back off - turn it off with
     * /api/cmd {"action":"cw_enable","on":false}, or cw_page_enabled = no in
     * an imported config file. */
    bool     cw_page_en;
    settings_rtty_t rtty;   /* R019 - see the type */
    settings_rtty_contest_t rtty_contest;   /* R030 - see the type */
    // FT8 Fox/Hound (DXpedition) mode - the HOUND side only. Fox is impossible on
    // this radio: it needs up to five simultaneous signals and we emit one CAT
    // "TA" tone per symbol. 0 = off, 1 = guided, 2 = automatic. See ft8_hound.h.
    uint8_t  hound_mode;
    // Roy KI0ER: while calling CQ you are deaf to your own time window, so the
    // occupancy picture for the window you transmit in goes stale. After every
    // N calls, spend one slot listening instead. 0 = never (default) - this
    // changes on-air cadence, so it is opt-in.
    uint8_t  cq_listen_every;
    bool     onboarded;        // first-boot WiFi/identity prompts shown (default false)
    bool     wifi_enabled;     // initiate WiFi at boot (default true)
    bool     qmx_gps;         // QMX/QMX+ has GPS discipline — skip Tab5→QMX time push
    bool     qmx_time_pushed; // we have set THIS radio's clock, so its agreement with
                              // ours proves nothing about GPS (see time_sync.c)
    bool     freq_kp_calc;    // freq keypad digit layout: false=phone, true=10-key/calc
    int16_t  freq_kp_dx;      // freq keypad popup position: offset from screen center, px (default 0,0)
    int16_t  freq_kp_dy;
    bool     freq_kp_small;   // freq keypad popup size: false=normal, true=small (pinch-to-resize, default false)
    char     qrz_api_key[40]; // QRZ Logbook API key (GUID-format, set via web UI)
    uint32_t qrz_uploaded_n;  // count of ADIF records already uploaded to QRZ
    char     eqsl_user[16];   // eQSL.cc username (callsign), set via web UI
    char     eqsl_pswd[32];   // eQSL.cc password
    // QRZ.com Callbook (XML) lookup credentials, for net/qrz_coords.c's
    // real-station-position lookup (net/spots.c's self-spot skimmers, on the
    // spot map). Deliberately separate from qrz_api_key above: that one is
    // the unrelated Logbook/QSO-sync API key, this is username+password for
    // the XML Callsign Lookup service.
    char     qrz_lookup_user[40];
    char     qrz_lookup_pass[40];
    // HamQTH.com XML lookup (free account), for net/state_lookup.c: the
    // State/province of a station the roster cannot place from call or grid.
    // Typed by the operator on the web page; sent nowhere but HamQTH.
    char     hamqth_user[40];
    char     hamqth_pass[40];
    uint32_t eqsl_uploaded_n; // count of ADIF records already uploaded to eQSL
    // Cloudlog / Wavelog (#171). Self-hosted, so the ADDRESS is the operator's -
    // the only upload target here whose host is not hardcoded. May be plain http
    // when it resolves onto our own subnet; see util/net_guard.h for the rule.
    char     cloudlog_url[96];   // base URL, e.g. http://cloudlog.lan or https://log.example.com
    char     cloudlog_key[64];   // Cloudlog API key
    char     cloudlog_station[8];// station_profile_id, as text - it is an opaque id, not arithmetic
    uint32_t cloudlog_uploaded_n;// count of ADIF records already uploaded to Cloudlog
    bool     rx_audio_en;     // demodulated RX audio on Tab5 speaker/headphone, any supported mode (default false)
    /* The web-radio player needs the codec, and the codec can only be
     * opened at boot - so this decides at START-UP whether the player
     * will have an output later. Default TRUE; see settings.c. */
    bool     webradio_en;
    /* Panoramic CW split on/off. ⭐ PERSISTED since 2026-11-02, and it was
     * RAM-only before that for no reason anyone chose: the three pan sliders
     * that SHAPE the split were already stored, so the one switch that turns
     * it on was the only part of the feature that died on a power cycle. The
     * operator's call - "it should not be a constraint for the user". Default
     * false, so an upgrade changes nobody's audio. */
    bool     binaural_en;
    uint8_t  rx_audio_vol;    // RX audio output volume 0..100 (default 60)
    float    wf_black_db;     // waterfall black level: dB above floor -> black (default 9)
    float    wf_contrast_db;  // waterfall contrast: dB span filling the colour ramp (default 45)
    uint8_t  wf_floor_blend;  // waterfall per-bin floor blend 0..100% (0=global, default 100)
    uint8_t  wf_window;       // FFT window: 0=Blackman-Harris 1=Hann 2=Nuttall (default 0)
    /* Waterfall scroll rate in ROWS PER SECOND, 1..40, default 10.
     * Was wf_speed_mult, a 1..4x multiplier over a fixed 10 rows/s. The
     * operator asked to go the OTHER way - slower, to cut the waterfall's
     * share of the frame draw - and a multiplier cannot express that, so the
     * unit became rows/s and the one axis now covers both ends. A second
     * control for the same axis would have been the wrong answer; see the
     * drawer comment that already made that call once.
     * NVS migrates the old key automatically (settings.c, KEY_WF_SPEED). */
    uint8_t  wf_rows_per_s;
    /* Spectrum peak hold, in SECONDS of window; 0 = off (default).
     * A sliding window, not a latch: what is drawn is the highest this column
     * reached in the last N seconds, so a peak falls on its own once the
     * signal that made it is older than that. The operator asked for it that
     * way - "maybe it should not be an absolute peak-hold, but kind of skip
     * peaks older than xx seconds" (2026-10-23). Sam W7STF's A4. */
    uint8_t  spec_peak_s;
    /* CW audio peak filter width in Hz at -3 dB; 0 = off (default).
     * A narrow peak ON the CW pitch in the Tab5's own audio, after the mode
     * filter and before the AGC. NOT a second IF filter - see rx_audio.h.
     * Sam W7STF's A4, third of three. */
    uint16_t cw_peak_hz;
    bool     display_flip;    // landscape flipped 180 deg for upside-down mounting (default false)
    // QMX AF gain in DECIBELS - the same number the radio shows on its own LCD
    // (see cat.h's CAT_AF_GAIN_MAX comment). Stored only as a fallback slider
    // position for when the radio hasn't answered AG; yet; the live value comes
    // from cat_get_af_gain(). Deliberately NOT pushed to the radio at boot, so a
    // saved value can never change the volume behind the operator's back.
    uint8_t  qmx_vol_db;
    // CW transmit offset (Roy KI0ER, 2026-08-07): while in CW, transmit this
    // many Hz away from the station you are listening to, so a QRP call does
    // not land in the mud-pit of everyone else zero-beating the DX. 0 = off.
    // The radio does this with split (RX on VFO A, TX on VFO B); we keep VFO B
    // at A+offset for as long as the feature is on and the mode is CW.
    // Yaesu calls the equivalent "CLAR TX"; the QMX has no XIT of its own.
    int16_t  cw_tx_offset_hz;
    // F36: WPM for keyboard and memory sends, 5..40; 0 = same as the paddle.
    uint8_t  cw_send_wpm;
    // F36: paddle speed + 1 while the radio is at the send speed, else 0. Not
    // exported: it is the state of one radio, not a preference.
    uint8_t  cw_ks_restore;
    // SWR protection during transmit, in units of 0.1 (25 = 2.5:1). 0 = off.
    // The QMX reports SWR over CAT (SW;) while keyed, so a burst can be cut
    // short and latched off rather than driving a mismatched load for the
    // whole 12.7 s. The QMX's finals are the thing being protected here.
    uint8_t  swr_limit_x10;
    /* JS8 submode, as JS8Call's own NSUBMODE: 0 Normal, 1 Fast, 2 Turbo,
     * 4 Slow. ⛔ NOT an index - the numbering is JS8Call's and it is not
     * dense (3 and 5..7 do not exist; 8 is Ultra, which this firmware does
     * not implement). Appended, so an old NVS blob reads back 0 = Normal,
     * which is what every existing installation is running.
     *
     * Each submode is a different physical layer - NSPS, slot period, tone
     * spacing and sync arrays all change - so this is not a quality knob and
     * two stations must agree on it before they can hear each other at all. */
    uint8_t  js8_submode;
    /* T132: an ALTERNATE JS8 submode decoded as well as the primary, on a
     * duty cycle, out of the audio the primary slot already captured.
     * Same NSUBMODE numbering, plus 255 = off, which is the default.
     * ⛔ It is RECEIVE ONLY - see js8_alt.h. Appended, so an old NVS blob
     * reads back 0; settings_set_js8_alt_submode() clamps 0 to off. */
    uint8_t  js8_alt_submode;
    /* RX audio, persisted so a level set by ear is not lost at the next boot -
     * these were live RAM-only values tuned over /api/cmd during development,
     * which is not something a user can reach. Scaled integers, same idiom as
     * swr_limit_x10 above. */
    uint8_t  rxaud_gain_d10;      /* AGC gain ceiling / 10  (20 = 200) */
    uint8_t  rxaud_pan_width_x10; /* mid/side width x10     (18 = 1.8) */
    uint8_t  rxaud_pan_blend_x100;/* cross-feed x100        (15 = 0.15) */
    uint8_t  rxaud_pan_ovlp_x100; /* filter overlap x100    (30 = 0.30) */
    uint8_t  rxaud_agc_attack_ms;  /* AGC attack time, ms  (default 3)   */
    uint16_t rxaud_agc_release_ms; /* AGC release time, ms (default 150) */
    /* AGC bypass (Samuel W7STF, 2026-09-25: "FAST, MED, SLOW, OFF presets").
     * The other three presets are just attack/release pairs, but OFF is not
     * expressible in them: the gain law is always target/(envelope+1), so a
     * very slow AGC still rides the signal, it just rides it slowly. With this
     * set, the envelope is still computed (the squelch needs it) but the gain
     * is pinned at rxaud_gain_d10 - i.e. the AGC Ceiling slider becomes a
     * manual gain control, which is what "AGC off plus a gain knob" means on
     * any other receiver. */
    bool     rxaud_agc_off;
    /* AM demodulator half-bandwidth, in units of 100 Hz (30 = 3000 Hz, a 6 kHz
     * wide signal). The Tab5 demodulates AM from the raw I/Q, so this is the
     * filter the operator actually listens through - the radio's own AM
     * bandwidth is fixed at 3.2 kHz and is not in that path. See
     * RX_AUDIO_AM_HALF_BW_HZ in audio/rx_audio.h for the ceiling and why the
     * default is not it. */
    uint8_t  rxaud_am_half_bw_h100;
    /* Mute the internal speaker when headphones are detected (v1.16.4).
     * Default TRUE - it is what everyone expects. Switchable because the
     * detection is a single I2C read that DOES fail in the field, and two
     * operators lost audio to it; a feature that cannot be verified remotely
     * must not be the only thing between a user and their audio. */
    bool     hp_mute_en;
    // Propagation feedback: query PSK Reporter for who has heard US. Separate
    // from pskreporter_en (which is about SENDING reports) - they are opposite
    // directions and an operator may reasonably want one without the other.
    // Off by default: it is outbound traffic on a fragile link for a question
    // not everyone is asking.
    bool     psk_rx_en;
    // BLE mouse (bt_hid_mouse.c). Off by default - it starts a second radio
    // subsystem sharing the SDIO link with WiFi, which is this board's most
    // fragile component. Opt-in until a soak says otherwise.
    bool     bt_mouse_en;
    // DX cluster spot feed. Opt-in: it is a SECOND long-lived TCP connection
    // alongside RBN on this board's most fragile link. It is also the only
    // source of PHONE spots - RBN is skimmers, and no SSB skimmer exists.
    bool     cluster_en;
    // Show only spots you can work in the mode you are currently in. ON by
    // default: tapping a spot sets the MODE as well as the frequency, so an
    // unfiltered lane will happily drop a CW operator into FT8 (Michael KZ4LY,
    // 2026-08-10). Turn it off to see the whole band, and the labels then carry
    // a two-letter mode tag so the lane is not ambiguous.
    bool     spots_mode_filter;
    uint8_t  bandplan_region; // band-plan strip region: 0=auto(from grid) 1=R1 2=R2 3=R3
    // Decoded CW from the radio's own decoder, shown along the bottom of the
    // panadapter in CW/CW-R. Default ON - it is the point of the feature - but
    // it is an overlay on someone else's waterfall, so it has an off switch.
    bool     cw_decode_en;
    /* How many rows of that overlay to draw, 2 or 4. Bryan N0LUF, 2026-10-16.
       Four is what it has been since 2026-10-15 and stays the default; two
       gives about 66 px of waterfall back. It is the WRAP modulus inside
       cw_decode.c, not a draw count - see cw_decode_set_rows(). */
    uint8_t  cw_decode_rows;
    /* The ADIF log window's Today/All choice, remembered (T113, Bruce N9JCV:
       "it should be sticky until changed"). It reopened on Today every time,
       which is right for an activation and wrong for everyone looking at the
       whole log. false = Today, the default, because the 10-QSO activation
       count is what the window was built for.
       ⛔ Only a TAP on the toggle stores this. The window's own fallback -
       Today came out empty, so show All - must not rewrite the operator's
       choice; see adif_view_modal.c. */
    bool     log_view_all;
    bool     distance_in_miles; // FT8 decode list: show distance in miles instead of km (default false)
    uint8_t  freq_sep_style;    // #302: 0 = 14.074.000 (default), 1 = 14,074,000 (Don N2VGU)
    bool     rit_pill_show;     // show the RIT pill in the panadapter top bar (default TRUE)
    /* #298 STILL DISPLAY. true (the default) = the spectrum and waterfall hold
     * still and the VFO marker moves across them; false = the old behaviour,
     * the view re-centres on the dial on every tune. A real preference, not a
     * dev switch: it changes how the main screen is read. */
    bool     still_view;        // spectrum holds, VFO moves (default TRUE)
    uint8_t  spur_mode;         // 0=off 1=subtract 2=interpolate (see spur_map.h); default 0, opt-in
    bool     ft8_early_decode; // FT8 monitoring: cut capture ~1.8 s early so decodes surface BEFORE the
                               // slot boundary (WSJT-X-style), letting a cold pounce fire in the reply
                               // slot at a decodable DT. Trades some weak/late-station yield (default true)
    bool     ft8_sync_lines;  // Panadapter: FT8-sync-vs-SNTP waterfall slot-boundary lines + 2x waterfall speed (default false)
    bool     greylist_en;     // FT8: grey-list stations after repeated failed pounces - auto pickers skip
    /* ⛔ REFUSE TO TRANSMIT OUTSIDE THE EFFECTIVE REGION'S ALLOCATION (T48).
     *
     * Stored INVERTED - tx_band_guard_off - so a zero from an old NVS blob
     * means the guard is ON. Every other appended setting here defaults to
     * off because off is the old behaviour; this one must not, because the old
     * behaviour is "transmit whatever is stored", and that is what let a WSPR
     * 60 m dial 63 kHz below the band go out unattended.
     *
     * ⚠ THE OFF SWITCH IS NOT A COURTESY. bandplan.h says its own numbers are
     * "an operator hint, not a legal authority", and on 2026-10-21 one was
     * wrong by 500 Hz at exactly the edge WSPR uses. Operators with special or
     * experimental licences have access this table does not model, and our
     * Region 2 60 m is a continuous segment where the US has five channels.
     * A guard that cannot be switched off would eventually stop a legal
     * transmission with no way round it. */
    bool     tx_band_guard_off;
    /* TX INTERLOCK (T206): refuse keying for a web request that did not arrive
     * from this subnet. See tx_subnet.h for the whole argument - including
     * that it is NOT authentication and must never be worded as any.
     *
     * STORED POSITIVE, the OPPOSITE convention to tx_band_guard_off above,
     * and the inversion is the point. tx_band_guard_off is negative so a zero
     * from an old NVS blob leaves the band guard ON, which is what that guard
     * needs. Here a zero blob must mean OFF, because enforcing on upgrade
     * would silently take TX away from anyone already driving this API across
     * subnets - Jim KC9KKO's QMX-PanadapterShared fork exists to do exactly
     * that. A negative name (tx_subnet_interlock_off) would have made the
     * old-blob default ON. So: true = enforce, default false, and the name
     * says what it does rather than what it does not. */
    bool     tx_subnet_interlock;
                              // them, rows recolour, tap offers clear (default false; RAM-only list)
    bool     spots_en;        // draw live POTA (later RBN) spots on the spectrum (default true)
    bool     rbn_en;          // add RBN (CW skimmer) spots as a second source, via spothole.app
                              // polling (default FALSE - a global firehose, see net/spots.h)
    // The spot map (ui/spot_map_view.c) and the three self-spot feeds behind
    // it: PSK Reporter over MQTT, wsprnet polling, and hamqsl band conditions,
    // plus the QRZ callbook lookups that place an RBN skimmer on the map.
    // ⛔ THIS COMMENT WAS STALE AND IT MISLED A DIAGNOSIS (2026-10-15).
    // It said spotmap_en is "driven ENTIRELY by ui/spot_map_view.c's own
    // show()/hide(): true for as long as the SELFSPOTTER overlay is open".
    // That has not been true since the operator reversed it: spot_map_view.c
    // sets it TRUE ONCE AT INIT and its own comment there says "show()/hide()
    // no longer touch this", because PSK Reporter and RBN are live pushes with
    // no history - a session opened when the map opens can only show what
    // arrives afterwards, so it has to collect from boot.
    //
    // Never written to NVS. The writers are: spot_map_view.c's init (true),
    // ui/resource_mgmt_modal.c's Spot map checkbox, and a config import.
    //
    // ⚠ RX AUDIO HOLDS IT OFF, which is what an operator actually sees.
    // resource_mgmt_modal.c's refresh_gating() greys and disables the Spot
    // map and PSK-RX rows while rx_audio_holds_off_feeds(), and
    // pskr_self.c:331 tears the MQTT session down on the same test. Gyula
    // HA3HZ reported it as "checking the Audio Setting causes these settings
    // to be cleared" - nothing is cleared, they are held off, and the modal
    // says so in a warning line he did not connect to it.
    //
    // Reasons this gating exists at all, unchanged from when it was a
    // checkbox:
    //   - it holds a STANDING MQTT session to mqtt.pskreporter.info subscribed
    //     on the operator's own callsign, for the life of the session. An
    //     outward-facing connection is something to ask for, not to inherit.
    //   - measured against v1.12.4 with all four running: internal free
    //     -6.6 KB and the MALLOC_CAP_DMA pool -2.6 KB, which is roughly half
    //     the headroom that pool has left. That pool is what fails SD mounts,
    //     USB endpoint allocation and TLS when it runs dry (#65/#284) - which
    //     is exactly why RX audio takes it back - see refresh_gating().
    // Applies live, no reboot: each feed re-reads this every pass, the same
    // way psk_rx_en and rbn_en are read (see net/pskr_self.c).
    bool     spotmap_en;
    // SOTA summit activations, fetched from spothole.app. Opt-in (default
    // FALSE) for a reason that is about somebody else's server rather than
    // ours: spothole is Ian Renton M0TRT's hobby box, shared with his blog, and
    // he granted use with an explicit reliability caveat. Defaulting this ON
    // would put every unit in the field on it forever from the moment they
    // update. Flip the default only once it has proven itself. See net/spots.c.
    bool     sota_en;
    // #239: fetch a newer release in the BACKGROUND, so the operator is only
    // ever asked the one question that matters ("restart into it?") instead of
    // starting a download and then waiting on it. Default ON, but it must stay
    // switchable: a POTA operator on a phone hotspot did not ask us to pull
    // 3.3 MB, and the download saturates this link (~12.7 KB/s) for over a
    // minute. Downloading is safe to automate; APPLYING is not, and is not -
    // see the standing rule at the top of net/ota_update.h.
    bool     ota_autodl;
    // Which half of the settings drawer is shown. Persisted because the
    // operator who wants Expert wants it every time: Samuel W7STF,
    // 2026-08-26 - "I just find myself leveraging the Expert version of
    // the menu at this time and selecting it seems to nuisance upon each
    // boot-up."
    bool     drawer_expert;
    bool     pskreporter_en;  // FT8/FT4/WSPR: report real decodes to pskreporter.info (UDP, batched ~5 min;
                              // needs callsign+grid; never in simulation mode; default TRUE - same
                              // as WSJT-X ships; drawer checkbox turns it off)
    uint16_t tx_tone_hz;      // FT8/FT4 TX audio tone preference in Hz (default 1500). What the pane's
                              // "TX <n> Hz" button shows while idle; with tx_tone_hold it IS the tone used
    bool     tx_tone_hold;    // FT8/FT4: keep tx_tone_hz for every CQ/reply instead of auto-picking a
                              // clear slot - WSJT-X's "Hold Tx Freq" (default false)
    ft8_filters_t ft8_filters;        // CQ-run reply include/exclude filters
    kbd_bindings_t kbd_bindings;      // physical-keyboard shortcuts (#233)
    bool     field_day_en;    // ARRL Field Day exchange mode: TX/RX class+section instead of grid/report (default false)
    // Activation session: what WE are activating right now, if anything. Every
    // QSO logged while this is set carries MY_SIG/MY_SIG_INFO, which is what
    // POTA and SOTA read to credit an activation. Persisted deliberately - an
    // activation outlives a battery change in the field, and re-typing the
    // reference after a reboot is exactly when it gets typed wrong.
    // 0 = none, 1 = POTA, 2 = SOTA. act_ref is the park/summit reference.
    //
    // Deliberately NOT in config_io_export() (and so not in s_config_export_bits):
    // a config backup is restored weeks later on a different day, and restoring
    // "activating DL-0123" would silently stamp every QSO with a park the
    // operator is nowhere near. It persists in NVS so it survives a battery
    // change DURING an activation, which is the case that matters.
    uint8_t  act_type;
    char     act_ref[16];     // "DL-0123" (POTA) or "OZ/SJ-001" (SOTA)
    char     act_sig[10];     // programme name when act_type is SETTINGS_ACT_OTHER
    char     fd_class[4];     // Field Day class, e.g. "16A" (1-2 digit transmitter count + category letter)
    char     fd_section[4];   // Field Day ARRL/RAC section abbreviation, e.g. "EMA"
    bool     sim_mode_en;     // FT8 simulation mode: phantom stations, real radio never keyed (default false)

    /* ---- WSPR ---------------------------------------------------------
     * wspr_dial_hz is one of the standard per-band WSPR dial frequencies -
     * NOT free entry. A station outside the 200 Hz sub-band is heard by
     * nobody, so an arbitrary number is only a way to be silently wrong
     * (docs/wspr-ui-design.md).
     * wspr_tx_dbm is a DECLARED power, published worldwide with every spot.
     * It was a hardcoded 23 before this existed, so every spot claimed
     * 0.2 W whatever the operator was actually running. */
    uint32_t wspr_dial_hz;    // standard WSPR dial for the chosen band (default 20 m)
    bool     wspr_tx_en;      // WSPR transmit enabled at all (default OFF)
    /* ⛔ THE SCHEDULE IS SPELLED OUT, NOT NAMED. Two counts describing one
     * repeating group: transmit this many cycles back to back, then receive
     * this many, for ever.
     *
     *     wspr_tx_cycles = 2, wspr_rx_cycles = 8
     *     -> Tx Tx Rx Rx Rx Rx Rx Rx Tx Tx Rx Rx ...   period 10 cycles = 20 min
     *
     * It replaced a "1 in N" dropdown plus a separate "bursts per
     * transmission", and the reason is that the pair had no agreed meaning.
     * "1 in 5" plainly means one cycle in five - and with a single burst that
     * is exactly what the code did. Ask for TWO bursts and the phrase stops
     * saying anything: does the group grow into the listening time (period
     * stays 5) or is the listening time preserved (period becomes 6)? The code
     * did the second, and I told John W5JSS on 2026-09-18 that it did the
     * first. Neither of us was misreading the other; the label could not settle
     * it. Operator: "why dont we just skip the '1 in X' change it all to:
     * number of TX's + number of RX's in a forever repeating group".
     *
     * The period is now simply wspr_tx_cycles + wspr_rx_cycles, which is the
     * whole point: nothing has to be inferred.
     *
     * ⚠ MIGRATION IS EXACT, not approximate. The old period was
     * duty + bursts - 1, so rx = duty - 1 and tx = bursts reproduce it
     * cycle-for-cycle - no unit changes behaviour on upgrade. Guarded by
     * KEY_WSPR_SCHED_V so a stored 5 is never reinterpreted as 5 receive
     * cycles; this field's meaning has already changed once (percentage ->
     * period, 2026-09-12) and that migration is the precedent.
     *
     * wspr_tx_cycles == 0 means RECEIVE ONLY - it is how transmitting is turned
     * off from this control, replacing the old dropdown's "Receive only" row.
     * wspr_rx_cycles is never 0: that would key the radio continuously and the
     * page would never receive, which was measured on the bench and is recorded
     * in CLAUDE.md under the bursts-per-transmission note. */
    uint8_t  wspr_rx_cycles;  // receive cycles after each group, 1-20
    uint8_t  wspr_tx_cycles;  // consecutive transmit cycles per group, 0-4 (0 = RX only)
    int8_t   wspr_tx_dbm;     // declared TX power, dBm (default 23 = 200 mW)
    /* Pinned WSPR transmit tone in Hz, or 0 for a fresh random one per burst
     * (the default, and the standalone-beacon convention - see
     * WSPR_TX_RANDOM_SPAN_HZ). Set by tapping the WSPR waterfall. */
    uint16_t wspr_tx_tone_hz;
    pwr_cal_table_t pwr_cal;  // measured PA-voltage -> watts, per band (see the type's own comment)
    pwr_target_table_t pwr_target;  // operator's own target output power, per band (see the type's own comment)
    /* ⛔ THE OPERATOR'S OWN PA-VOLTAGE CEILING, and the reason it is OURS and
     * not the radio's "Max. PA voltage" register.
     *
     * That register carries two different meanings at once: a permanent
     * statement about the radio ("these finals must never see more than
     * 10 V") and today's output power, which Declared power, the Output power
     * slider and WSPR all write constantly. They cannot be told apart, so
     * v1.16.0 resolved the collision by distrusting the register entirely and
     * always sweeping the full range - which fixed one operator's 600 mW
     * ceiling (Rick W5NR, a WSPR leftover of 6.0 V) and in the same move threw
     * away the only protection a fragile radio had.
     *
     * ⚠ THE PLATEAU DETECTOR DOES NOT COVER THIS. It stops the sweep when
     * measured power stops RISING, so it protects a radio that CANNOT reach a
     * voltage. A radio that can reach 12 V but must not - worn finals, a known
     * fault, a modified PA - keeps rising all the way and nothing stops it.
     * This project has already paid that bill once: a QMX had its finals worn
     * down by WSPR at full power and went away to be re-finalled.
     *
     * So the ceiling lives here, where nothing but the operator writes it, and
     * the radio's register goes on being whatever the power controls last set.
     * 0 = no ceiling, sweep the full table (the default and the v1.16.0
     * behaviour). Otherwise in units of 0.1 V, as the sweep table is. */
    uint16_t pa_ceiling_x10;
    /* Captured windows still to be written to the SD card as WAV.
     *
     * ⛔ PERSISTED, and that is the whole point. The SD card cannot be written
     * while WiFi is up on this board - it unmounts within ~100 s as the
     * MALLOC_CAP_DMA pool collapses, and sd_archive.c's own comment records
     * that a remount then cannot succeed and that "a reboot with WiFi off
     * gives the verified continuous-mirroring behaviour". So the request has
     * to survive the reboot that makes it possible: arm it from the web while
     * WiFi is still up, switch WiFi off, reboot, and the dumps land.
     *
     * Decremented as each file is written, so an interrupted run resumes
     * rather than starting over, and a finished run cannot re-arm itself on
     * the next boot and quietly fill the card. */
    /* ---- BAND HOPPING ------------------------------------------------
     * A BITMASK over the standard WSPR band table (ui/wspr_screen_view.c's
     * kBands), one bit per band the operator ticked. A mask rather than a list
     * because the order is the table's, and because "which bands" is exactly a
     * set - the operator ticks them off and the loop visits whichever are on.
     *
     * ⚠ The mask can name a band the RADIO does not have. That is deliberate:
     * the tick list only ever OFFERS bands the QMX reports (cat_get_band_list),
     * but a stored mask outlives a change of radio, and silently dropping bits
     * would lose the operator's choice the moment CAT was slow to answer. The
     * hop skips what the radio cannot reach; it does not forget it.
     *
     * 0 bands ticked, or hopping off, means stay on wspr_dial_hz. */
    uint16_t wspr_hop_mask;
    bool     wspr_hop_en;
    /* WSPR stay per band in 2-minute cycles, 1..30 (2..60 min). 1 = one
     * cycle per band, the behaviour before 2026-11-26. */
    uint8_t  wspr_hop_stay_cycles;
    /* FT8/FT4 receive band hopping (Mark N8MH, 2026-11-25). Bit i = band i of
     * ft8_hop.c's kHopBands (the same order as WSPR's: 160 80 60 40 30 20 17
     * 15 12 10 6). More than one bit = hopping on; there is no separate
     * switch, the same rule as wspr_hop_mask. A band the radio lacks is
     * skipped, not forgotten. 0 = off. */
    uint16_t ft8_hop_mask;     /* ignored while FT8_HOP_ENABLED is 0 - see below */
    /* Minutes on each band before the next hop (operator, 2026-11-26). Only
     * 1 2 4 6 10 15 30 are used: each divides a UTC day and is a whole number
     * of FT8 and FT4 slots, so the hop lands on a slot boundary. Any other
     * value reads as 2 (ft8_hop.c). */
    uint8_t  ft8_hop_dwell_min;
    /* TXCQ period: -1 any, 0 EVEN only, 1 ODD only. Was session-only until
     * 2026-11-26; saved now, like WSJT-X's "Tx even/1st". */
    int8_t   ft8_cq_parity;
    /* CQ period while FT8/FT4 hopping (operator, 2026-11-26): false = ANY,
     * the TXCQ setting for the whole stay; true = EVEN in the 1st half of
     * each stay, ODD in the 2nd, so both periods of every band are called. */
    bool     ft8_hop_cq_split;

    /* ⭐ THE MASTER SWITCH FOR THE WHOLE WSPR PAGE, DEFAULT OFF.
     *
     * WSPR ships on the main track before it is finished, so that the update
     * path carries it and can be exercised, while nobody meets it by accident:
     * off, the page is not in the swipe cycle, /api/wspr says so rather than
     * answering, and the RX loop cannot be started.
     *
     * ⚠ WHAT THIS DOES NOT BUY. Being off does NOT make the feature free -
     * .bss is allocated whether code runs or not, and WSPR's share of internal
     * RAM had to be dealt with separately (see the EXT_RAM_BSS_ATTR note in
     * wspr_rx.c). Never reason from "the flag is off" to "it costs nothing".
     *
     * Deliberately has no drawer control: a half-finished mode should be
     * reachable by someone who went looking for it, not offered in a list of
     * settings. Turned on with /api/cmd {"action":"wspr_enable","on":true},
     * or wspr_enabled = yes in an imported config file. */
    bool     wspr_en;

    /* ⛔ PUBLISHES TO A PUBLIC DATABASE UNDER THE OPERATOR'S CALLSIGN.
     * wsprnet is a scientific dataset other people draw propagation
     * conclusions from - an upload is not a private action, and it cannot be
     * taken back once indexed.
     *
     * ⭐ DEFAULT ON since 2026-11-19 (was off). The operator's call:
     * reporting is what a WSPR receiver is for. A stored 0 from someone who
     * switched it off still wins - see the note at the default in settings.c
     * for why a default change cannot override that. */
    bool     wspr_net_en;

    /* WSPR PA-voltage guard (#290). WSPR keys the PA for ~110 s out of every
     * 120 - a duty cycle nothing else this radio does approaches - and the QMX
     * finals overheat at full power on it. The radio's OWN Virtual U3S WSPR
     * halves the PA voltage for exactly this reason; our WSPR TX is CAT-driven
     * and never enters that mode, so it inherits none of that protection.
     *
     * wspr_pa_reduce ON (the default) means: when WSPR transmit is enabled,
     * read the radio's Max. PA voltage, remember it here, and set it to half.
     * Restore it when transmit is turned off.
     *
     * wspr_pa_saved_x10 is the value to restore, in tenths of a volt, 0 when
     * nothing is outstanding. It is PERSISTED deliberately: if the Tab5 dies
     * mid-session the radio is left turned down, and only this tells the next
     * boot what to put back. Restoring a guess would be worse than not
     * restoring - an operator who runs a reduced PA must not be turned UP. */
    bool     wspr_pa_reduce;
    uint16_t wspr_pa_saved_x10;

    uint8_t  wspr_dump_cycles;
    uint8_t  ft8_op_mode;     // FT8/FT4 sub-mode (ft8_op_mode_t: 0=FT8 1=FT4), default 0 - see ft8_test.h
    uint32_t passband_width_hz; // last CAT-reported filter width (Hz), 0=unknown/use mode default. Persisted so the
                                 // band-plan strip's passband indicator shows the real width immediately at boot
                                 // instead of a generic default for the few seconds before the first real FW poll lands.
    // Power-cycle relay (util/gpio_relay.c). Which pin the relay is wired to
    // and its polarity are properties of the OPERATOR'S HARDWARE, not of the
    // browser that happens to be open, so they live here rather than in web
    // localStorage - Randy N4OPI, 2026-09-06: the web form reset to
    // GP53/HIGH/1000 ms on every page load, and pulsing the wrong pin or the
    // wrong polarity into a real relay is not a cosmetic mistake.
    /* CW PROFILES (#359, Uwe DL8UG). A profile is the pair an operator actually
     * thinks in: a sidetone/centre they like, and the filter widths worth
     * offering with it. "Setting this on the QMX is always a bit of a chore,
     * and half the time you do not have the right values in your head anyway."
     *
     * Stored here rather than on the radio because the radio holds exactly ONE
     * of them - that is the whole complaint. Four is enough for the three he
     * gave as examples plus one spare, and keeps this struct's growth honest:
     * it is copied onto task stacks (see settings_load_all's warnings).
     *
     * centre_hz 0 means "an empty slot", so an unused profile costs nothing and
     * cannot be applied by accident. */
    struct {
        char     name[12];      // what the operator calls it, "" for unnamed
        uint16_t centre_hz;     // CW centre, 0 = slot unused
        uint8_t  mask;          // enabled filter widths, bit i = CW_FILTER_WIDTHS[i]
    } cw_profile[4];

    /* TUNE SNAP (#347, Samuel W7STF - asked twice). The grid a tap-to-tune
     * lands on, in Hz, for SSB and the digital modes. 0 = OFF, tune exactly
     * where the finger went.
     *
     * ⚠ This is NOT the old "snap to signal" setting he remembers - that was
     * snap-to-peak, removed in 2026-08, and it has had nothing to control
     * since. What he is actually hitting is the mode grid, which was 250 Hz in
     * SSB until v1.9.3 when it was DOUBLED to 500 for Dave KX3DX (who asked for
     * 1 kHz). So this is two operators wanting opposite things, and the setting
     * exists so neither has to lose.
     *
     * CW is deliberately NOT covered: it snaps to 10 Hz, which is fine enough
     * that nobody has complained, and tap-to-RIT overrides the grid entirely
     * because a few-hundred-Hz offset onto one caller needs resolution, not
     * tidiness. */
    uint16_t tune_snap_hz;      // 0=off, else 250/500/1000; default 500

    uint8_t  gpio_relay_pin;    // 53 or 54 only (gpio_relay.c whitelists these), default 53
    bool     gpio_relay_level;  // pulse level: true = active HIGH (default), false = active LOW
    uint16_t gpio_relay_ms;     // pulse duration, 50..5000 ms (default 1000)
    /* ⛔ DRIVE ONLY THE SELECTED PIN, leaving the other one hi-Z. Default
     * FALSE, which is the behaviour every unit has had: BOTH pads driven to
     * the resting level whichever one is configured to pulse.
     *
     * WHY BOTH ARE DRIVEN BY DEFAULT, and why this is an option rather than a
     * change: the polarity an operator declares is a fact about their wiring,
     * so leaving the unselected pin undriven can leave a harness resting on
     * its ASSERTED side after a pin change - on a line wired to a QMX's
     * PWR_ON. That was Randy N4OPI's own finding on 2026-10-04 and the reason
     * gpio_relay_init() sets both.
     *
     * WHY THE OPTION EXISTS, from the same operator on 2026-10-20: he now
     * SHARES PORT.A - GPIO54 to a Unit GPS, GPIO53 to an opto-isolator on the
     * QMX's PWR_ON - and switches modes to use each. Entering relay mode then
     * drives GPIO54 into the still-connected module's TX output, continuously,
     * with no pulse involved. He had assumed selecting pin 53 left 54 alone;
     * it never did.
     *
     * ⚠ HI-Z IS NOT "INACTIVE" ON ITS OWN. An undriven pad floats, and what
     * the harness on it then sees is decided by ITS pull, not by us. Turn this
     * on only when the unselected pin is either unconnected or biased by the
     * circuit on it - which is exactly the shared-port case and not the
     * two-relay case. */
    bool     gpio_relay_solo;
    // Who owns PORT.A. Kept next to the relay triplet because it is the switch
    // that turns those three off: mode != relay means the pin/level/ms are
    // still stored (a future switch back must restore them) but drive nothing.
    uint8_t  port_a_mode;       // port_a_mode_t: 0=relay (default), 1=unit_gps
    /* Module GPS v2.1 on the M-Bus, RX on GPIO2. Independent of port_a_mode:
     * that one arbitrates PORT.A between the relay and a Unit GPS, and this
     * receiver is on neither of those pins. Default 0 so an upgrade changes
     * nothing. */
    uint8_t  gnss_mbus_en;
    /* Where the receive samples come from - see rx_source_t. Latched at boot:
     * changing it marks NVS dirty and nothing else, because USB host start and
     * the I2S channel layout are both one-shot in app_main(). Default 0 =
     * the QMX over USB, so an upgrade changes nothing. */
    uint8_t  rx_source;
    uint8_t  line_in_gain_db;   // ES7210 analogue gain for the jack, 0..30 in 3 dB steps (default 0)
    bool     charge_limit_en;   // battery care: stop charging at charge_limit_pct (default false)
    uint8_t  charge_limit_pct;  // stop-charging threshold, 50..100 (default 80)
    uint8_t  display_sleep_min; // idle minutes before the backlight sleeps, 0 = never (default 0)
    bool     resmon_en;         // resource-monitor floating overlay shown (default false)
    int16_t  resmon_dx;         // its position: offset from screen top-left, px (default 0,0)
    int16_t  resmon_dy;
    // LoTW station-location fields (the cert + private key themselves live on
    // SPIFFS via lotw_upload.c, not in NVS - they're multi-KB blobs).
    char     lotw_dxcc[8];      // DXCC entity NUMBER as digits, e.g. "221" (required for upload)
    char     lotw_cqz[4];       // CQ zone, e.g. "14" (optional, part of the QSO signature when set)
    char     lotw_ituz[4];      // ITU zone, e.g. "18" (optional, ditto)
    // US station subdivision. Without these a US operator's uploads carry no
    // state/county, so their QSOs earn no WAS or county award credit - for them
    // OR for the stations they work. Both are part of the QSO signature when
    // set. lotw_county is the county NAME ALONE ("Arlington"), never the ADIF
    // "ST,County" form, which LoTW rejects outright.
    char     lotw_state[4];     // 2-letter US state, e.g. "VA"
    char     lotw_county[40];   // county name only, e.g. "Arlington"
    uint32_t lotw_uploaded_n;   // count of ADIF records already uploaded to LoTW
} qmx_settings_t;

// Initialise the settings module. Opens an NVS handle. Safe to call
// even if NVS init failed in main; in that case all setters are no-ops
// and load_all returns defaults.
void settings_init(void);

// Populate *out with stored values, or defaults for fields not yet
// written. Always succeeds (falls back to defaults silently).
void settings_load_all(qmx_settings_t *out);

/* T228: qmx_settings_t is 4376 bytes (measured 2026-12-13). Never put one on a
 * task stack. SETTINGS_ON_HEAP(s) gives a zeroed PSRAM buffer that is freed
 * when s goes out of scope; fill it with settings_load_all(s). Never NULL:
 * without memory it returns one shared spare, so a reader still works.
 * check_settings_stack.py refuses a build that declares one on the stack. */
qmx_settings_t *settings_buf_alloc(void);
void settings_buf_free(qmx_settings_t **p);
#define SETTINGS_ON_HEAP(name) \
    qmx_settings_t *name __attribute__((cleanup(settings_buf_free))) = settings_buf_alloc()

// Per-field setters. Each schedules a debounced flush to NVS — fast
// repeated calls (e.g. a slider drag) only result in one flash write
// after the user pauses.
void settings_set_db_min(float v);
void settings_set_db_max(float v);
void settings_set_ema_alpha(float v);
void settings_set_iq_enabled(bool v);
void settings_set_flat_mode(bool v);
// WiFi credential setters. Pass NULL or empty string to clear.
void settings_set_wifi_ssid(const char *ssid);
void settings_set_wifi_pass(const char *pass);

// Save last-known VFO frequency (debounced flush; same wear profile as the sliders).
void settings_set_last_vfo(uint32_t hz);
// Save last FT8/FT4 preset frequency (debounced flush).
void settings_set_ft8_freq_hz(uint32_t hz);
/* T89: the per-sub-mode preset frequency. `op_mode` is an ft8_op_mode_t
 * (0=FT8 1=FT4 2=JS8) passed as uint8_t so settings.h stays free of ft8_test.h.
 * An unknown value falls back to the FT8 slot rather than inventing one. */
uint32_t settings_get_ftx_freq_hz(uint8_t op_mode);
void     settings_set_ftx_freq_hz(uint8_t op_mode, uint32_t hz);
// Save CW sidetone pitch in Hz (debounced flush).
void settings_set_cw_pitch_hz(uint16_t hz);
// Save waterfall colour-map index (debounced flush).
void settings_set_colormap_idx(uint8_t idx);
/* T216 spectrum/waterfall split. Clamped by the UI, not here - settings.c
 * stores what it is given so an out-of-range value from an imported config is
 * visible rather than silently rewritten. */
void settings_set_spectrum_h(uint16_t px);

// Operator identity. Pass NULL or empty to clear. Used by the FT8
// transmitter (v0.11+) and shown in the FT8 view info pane.
void settings_set_my_callsign(const char *call);
void settings_set_my_grid(const char *grid);
void settings_set_my_state(const char *st);

// The grid the GPS last wrote into my_grid. Provenance, not configuration:
// gps_autogrid.c uses it to leave a hand-corrected grid alone (see the ⭐
// guard 3 in main/util/gps_autogrid.h), and that has to survive a reboot.
// Written through to NVS immediately - it changes at most once per square.
// Only status.c should touch these.
void settings_get_gps_grid_auto(char *out, size_t cap);
void settings_set_gps_grid_auto(const char *grid);

// FT8 CQ message presets. idx 0..2. Pass NULL/empty to clear a slot.
// settings_set_cq_sel selects the active preset (0..2). Debounced flush.
void settings_set_cq_msg(uint8_t idx, const char *text);
void settings_set_cq_sel(uint8_t idx);

// Auto-stop a CQ run after this many unanswered calls (0 = keep calling).
// Don WB0LQW: "I usually send CQ 2-4 times and then pause". Set from the CQ
// preset modal's top-right cycle button; consumed by ft8_qso.c's CQ loop.
void settings_set_cq_max_calls(uint8_t n);
uint8_t settings_get_cq_max_calls(void);    // narrow: rearm_current() runs on whatever task re-armed (#409)
void settings_set_hound_mode(uint8_t m);    // 0 off, 1 guided, 2 automatic
/* Spend one slot listening after every N CQ calls. 0 = never. */
void settings_set_cq_listen_every(uint8_t n);
uint8_t settings_get_cq_listen_every(void); // narrow, same reason (#409)

// CW keyer memories (idx 0..5) and the POTA park reference for the {PARK}
// macro. Defaults are pre-filled (CQ / CQ POTA / exchange / TU 73 / AGN / QRZ)
// so the CW page is usable before anything is edited. Debounced flush.
void settings_set_cw_msg(uint8_t idx, const char *text);          // set A ("General") only - config_io.c imports into this one
void settings_set_cw_msg_for_set(uint8_t set, uint8_t idx, const char *text);  // explicit set, used by the CW editor
void settings_set_cw_msg_set(uint8_t set);                        // 0 = General, 1 = Contest
void settings_set_cw_park(const char *park);
void settings_set_cw_rst_cut_nines(bool v);
bool settings_get_cw_rst_cut_nines(void);     // narrow: {RST} macro expansion, read on taskLVGL

// {SERIAL} macro - a plain send-time counter (N1MM/keyer convention: it
// advances when a message carrying {SERIAL} actually keys the radio, not
// when a QSO is logged). All three are narrow: read/written from
// send_cw_text() and expand_macros() on taskLVGL.
void     settings_set_cw_serial_next(uint16_t v);   // manual correction (e.g. after a repeat)
uint16_t settings_get_cw_serial_next(void);         // current value, does NOT advance
uint16_t settings_cw_serial_advance(void);           // returns the value just sent, THEN increments

// Contest name/ID (e.g. "ARRL SS CW", "CQ WW CW"), operator-set, empty when
// not running a contest. Gyula HA3HZ ran a full contest on the CW page with
// no way to record what it WAS - his log had to be typed into CQRlog by hand
// afterwards because nothing on the device carried the contest's name. Set
// before the contest, left alone after: cw_qso.c writes it (as ADIF
// CONTEST_ID) onto every CW QSO logged while it is non-empty, alongside the
// serial exchange (STX_STRING/SRX_STRING) cw_qso.c captures on its own - see
// adif_qso_t. Narrow: read on taskLVGL and the web settings path.
void settings_set_cw_contest_name(const char *name);
void settings_get_cw_contest_name(char *out, size_t out_sz);

// The park reference alone, narrow - the CW page resolves {PARK} from its
// 500 ms tick and cannot afford a qmx_settings_t local there. Writes "" when
// none is set. NOT the whole answer to "which reference do we key": a running
// activation outranks this one - see park_resolve() in cw_screen_view.c.
void settings_get_cw_park(char *out, size_t out_sz);

// Master switch for the CW page - default OFF. The getter is a NARROW read
// (mutex + one bool), never settings_load_all(): it is called from the drawer
// build, from boot restore and from the web API, and a 3.9 kB struct on any of
// those stacks is the overflow this project has already paid for twice.
void settings_set_cw_page_en(bool v);
bool settings_get_cw_page_en(void);
/* R019. Narrow, for the same stack reason as cw_page_en: rtty_rx calls these
 * from the LVGL task and the httpd worker. */
void settings_set_rtty(const settings_rtty_t *r);
void settings_get_rtty(settings_rtty_t *out);
/* R030. Narrow, same reason. */
void settings_set_rtty_contest(const settings_rtty_contest_t *c);
void settings_get_rtty_contest(settings_rtty_contest_t *out);

// CW phantom-practice toggle. Deliberately its OWN flag, not sim_mode_en:
// enabling CW practice must not arm the FT8 phantoms when swiping to that
// page, and vice versa (operator, 2026-08-02).
void settings_set_cw_sim_en(bool v);
bool settings_get_cw_sim_en(void);      // narrow: usb_stale_detect_task has a 4096 B
                                       // stack and qmx_settings_t is 3888 B (see settings.c)


// First-boot onboarding done: once true, the WiFi/identity prompts are never
// shown again (debounced flush).
void settings_set_onboarded(bool v);

// FT8 CQ-run reply include/exclude filters (debounced flush).
void settings_set_ft8_filters(const ft8_filters_t *f);
/* Narrow accessor for the row-tap path (taskLVGL) - see settings_get_ft8_skip_tx1(). */
bool settings_get_ft8_tap_auto_work(void);
bool settings_get_ft8_keep_calling_busy(void);   // narrow, issue #30
bool settings_get_ft8_skip_tx1(void);     // narrow: ft8_filters.skip_tx1, read on taskLVGL
/* FT8/FT4 BAND HOPPING (T220) kill switch. It was 0 for v2.1.2 (operator,
 * 2026-11-26: release everything "except the band hopping"). Back to 1 on
 * 2026-11-27 after a dummy-load test on bench1: 20/40 m hops under a CQ run,
 * 7 key-downs, no refusal or skip, picker checked on glass. NOT exercised: a
 * late hop AT the boundary (the 1 s FA-confirm wait in ft8_tx.c never had to
 * wait), and a real station answering while hopping. With 0:
 * settings_get_ft8_hop_mask() returns 0, which is the never-ticked state every
 * hop path already treats as "no hopping" (ft8_hop.c reads the mask only
 * through it); the drawer section and the web rows are hidden. A stored mask
 * is kept in NVS and returns when this goes back to 1. */
#define FT8_HOP_ENABLED 1
uint16_t settings_get_ft8_hop_mask(void); // narrow: for ft8_hop.c on httpd / taskLVGL stacks
uint8_t  settings_get_ft8_hop_dwell_min(void);  // narrow, same reason
int      settings_get_ft8_cq_parity(void);      // narrow: -1 any, 0 even, 1 odd
bool     settings_get_ft8_hop_cq_split(void);   // narrow
bool     settings_get_ft8_auto_pileup(void);    // narrow: ft8_filters.auto_pileup
uint8_t  settings_get_wspr_hop_stay_cycles(void); // narrow, 1..30
uint16_t settings_get_wspr_hop_mask(void);        // narrow, same reason as ft8_hop_mask
bool settings_get_ft8_robot_en(void);     // narrow: ft8_filters.robot_en, same reason
bool settings_get_roster_lotw_only(void); // narrow: the LoTW list is fetched only while on
bool settings_get_roster_wavelog(void);   // narrow: the Wavelog pull runs only while on
void settings_set_kbd_bindings(const kbd_bindings_t *b);

// RX audio output: enable demodulated audio on the Tab5 speaker/headphone
// (CW/CW-R/USB/LSB - see rx_audio.c), and its volume 0..100 (debounced flush).
void settings_set_rx_audio_en(bool v);
void settings_set_binaural_en(bool v);
bool settings_get_binaural_en(void);
void settings_set_webradio_en(bool v);
bool settings_get_webradio_en(void);
void settings_set_rx_audio_vol(uint8_t v);

// Waterfall colorisation (debounced flush). Black level and contrast are in
// dB; floor blend is 0..100 (% per-bin vs global floor); window is the FFT
// analysis window index (0=Blackman-Harris 1=Hann 2=Nuttall).
void settings_set_wf_black_db(float db);
void settings_set_wf_contrast_db(float db);
void settings_set_wf_floor_blend(uint8_t pct);
void settings_set_wf_window(uint8_t idx);
void settings_set_wf_rows_per_s(uint8_t rows);
/* Spectrum peak-hold window in seconds, 0..60; 0 = off. */
void settings_set_spec_peak_s(uint8_t secs);
/* CW audio peak filter width in Hz, 0 = off, else 40..1000. */
void settings_set_cw_peak_hz(uint16_t hz);

// Display 180-degree flip for upside-down mounting (debounced flush).
void settings_set_display_flip(bool v);
void settings_set_qmx_vol_db(uint8_t db);
/* CW transmit offset in Hz, -1000..+1000, 0 = off. Applied only in CW mode.
 * Every caller clamps to +/-300 before writing (Roy KI0ER's real-world figure
 * was 200-250 Hz) - shared here so a second UI entry point cannot drift from
 * ui.c's drawer control by restating its own copy of the number. */
#define CW_TX_OFFSET_MAX_HZ 300
void settings_set_cw_tx_offset_hz(int16_t hz);
void    settings_set_cw_send_wpm(uint8_t wpm);      /* 0 = same as the paddle */
uint8_t settings_get_cw_send_wpm(void);
void    settings_set_cw_ks_restore(uint8_t wpm_p1); /* cat.c only */
uint8_t settings_get_cw_ks_restore(void);
/* Scalar read of the same value. Exists so cat.c's poll task can check it every
 * 50 ms WITHOUT putting a ~500-byte qmx_settings_t on its 4 KB stack - the same
 * reason settings_wifi_known_count() exists (see CLAUDE.md, "Task stacks on
 * this board are TINY"). */
int16_t settings_get_cw_tx_offset_hz(void);

/* Narrow reads for the WSPR transmit schedule - see the note in settings.c.
 * Never load the whole struct on taskLVGL or httpd just to get these two. */
bool    settings_get_wspr_tx_en(void);
uint8_t settings_get_wspr_rx_cycles(void);
/* Waterfall rows/s. Narrow because ui_sync_wf_rate_controls() is called from
 * the httpd task on /api/settings, and a qmx_settings_t on that stack is the
 * fault this header warns about four times over. */
uint8_t settings_get_wf_rows_per_s(void);
/* Narrow read, same reason as the rows/s one above it. */
uint8_t settings_get_spec_peak_s(void);
uint16_t settings_get_spectrum_h(void);   // T216, narrow: ui.c reads it at build and after an import
/* The spectrum EMA coefficient, 0..1. Narrow for the same reason again:
 * ui_sync_smoothing_controls() runs on httpd. ⚠ This is the COEFFICIENT, not
 * the smoothing percentage the drawer and the web form show - those invert it
 * (100 - alpha*100) on the surface only. */
float settings_get_ema_alpha(void);
uint16_t settings_get_cw_peak_hz(void);
uint8_t settings_get_wspr_tx_cycles(void);
uint16_t settings_get_wspr_pa_saved_x10(void); // outstanding PA-guard restore, 0 = none
/* Static-IP fields ONLY, 64 bytes of caller-supplied buffers. Any argument may
 * be NULL. Empty ip means DHCP.
 *
 * ⛔ Use this, NEVER settings_load_all(), from a WiFi/IP event handler: those
 * run on `sys_evt`, whose stack is 2808 bytes, and a qmx_settings_t there is a
 * Stack protection fault. See the note on the implementation - it has already
 * boot-looped this device once. */
void settings_get_wifi_static(char ip[16], char mask[16], char gw[16], char dns[16]);

/* ---- targeted getters, for code on a small stack ------------------------
 *
 * qmx_settings_t is ~1 KB and grows with every setting added, so
 * settings_load_all() on a 3-4 KB task stack is a stack overflow waiting for
 * the next field. It has already happened FOUR times in this codebase - twice
 * with wifi_known_t on `sys_evt` (2026-08-05), once in the static-IP path on
 * `sys_evt` (2026-08-31, a boot loop), and once in `settings_flush` and
 * `render` on the CW branch (2026-09-01, a reboot on every page swipe).
 *
 * The rule, from the comment above settings_get_wifi_static(): code on a task
 * stack of 4 KB or less asks for the fields it needs, never the whole struct.
 */
uint32_t settings_get_last_unix_time(void);
/* Narrow accessors for the date-provenance byte - see date_src in the struct.
 * Narrow on purpose: time_sync runs on small stacks and must not take the
 * ~1 KB qmx_settings_t copy. */
uint8_t  settings_get_date_src(void);
void     settings_get_wifi_creds(char ssid[33], char pass[65], bool *enabled_out);
/* Band-plan region + grid without copying the whole struct. Same reason as
 * settings_get_wifi_static() above: the callers are the band-plan strip and the
 * CW-segment helpers, which run on the render task (4096 B) and the LVGL touch
 * path - and cw_bandplan_clamp_hz() calls cw_segment_center_hz(), so the old
 * settings_load_all() form put TWO 1192-byte structs on one stack. That
 * overflowed "render" and rebooted the device on a page swipe (2026-09-01). */
void settings_get_bandplan(uint8_t *region_out, char grid_out[8]);
void settings_get_my_grid(char *out, size_t out_sz);  // narrow, feed tasks
bool settings_get_psk_rx_en(void);                   // narrow, feed tasks
void    settings_set_psk_rx_en(bool v);          // propagation feedback (who is hearing me)
void    settings_set_bt_mouse_en(bool v);        // BLE mouse (scan/pair)
void    settings_set_cluster_en(bool v);         // DX cluster spot feed (phone spots)
bool    settings_get_cluster_en(void);           // narrow: spots_any_source_enabled() runs on render (4096 B stack)
void    settings_set_spots_mode_filter(bool v);  // show only spots for the current mode
void    settings_set_swr_limit_x10(uint8_t v);   // 0 = off, else limit x10 (25 = 2.5:1)
uint8_t settings_get_swr_limit_x10(void);

/* JS8 submode as JS8Call's NSUBMODE: 0 Normal, 1 Fast, 2 Turbo, 4 Slow.
 * Anything else is clamped to 0 - an unknown submode must not reach the
 * physical layer, where it would pick the wrong sync arrays and transmit
 * something nobody can decode. */
void    settings_set_js8_submode(uint8_t v);
uint8_t settings_get_js8_submode(void);
void    settings_set_js8_alt_submode(uint8_t v);
uint8_t settings_get_js8_alt_submode(void);

/* RX audio level and panoramic-split shape. Stored scaled; the Resource
 * Management sliders are the only writers. Ranges are clamped to what
 * rx_audio.h documents, so a bad stored value cannot put the DSP somewhere
 * it does not expect. */
void    settings_set_rxaud_gain_d10(uint8_t v);      // AGC ceiling / 10, 5..150 (default 20 = 200)
uint8_t settings_get_rxaud_gain_d10(void);
void    settings_set_rxaud_pan_width_x10(uint8_t v); // 0..30  (default 18 = 1.8)
uint8_t settings_get_rxaud_pan_width_x10(void);
void    settings_set_rxaud_pan_blend_x100(uint8_t v);// 0..50  (default 15 = 0.15)
uint8_t settings_get_rxaud_pan_blend_x100(void);
void    settings_set_rxaud_pan_ovlp_x100(uint8_t v); // 0..100 (default 30 = 0.30)
uint8_t settings_get_rxaud_pan_ovlp_x100(void);
void    settings_set_rxaud_agc_attack_ms(uint8_t v);   // 1..50   (default 3)
uint8_t settings_get_rxaud_agc_attack_ms(void);
void    settings_set_rxaud_agc_release_ms(uint16_t v); // 10..500 (default 150)
uint16_t settings_get_rxaud_agc_release_ms(void);
// AGC bypass - gain pinned at the ceiling instead of tracking. Default false.
void    settings_set_rxaud_agc_off(bool v);
bool    settings_get_rxaud_agc_off(void);
void    settings_set_rxaud_am_half_bw_h100(uint8_t v);  // 10..100 (default 30 = 3000 Hz; 100 = the D=2 ceiling)
uint8_t settings_get_rxaud_am_half_bw_h100(void);
// Speaker auto-mute on headphone insert. Default true.
void    settings_set_hp_mute_en(bool v);
bool    settings_get_hp_mute_en(void);

// FT8 distance display unit (debounced flush). When false show distance in km,
// when true show distance in miles.
// ⛔ NARROW accessor on purpose. settings_load_all() copies a multi-kilobyte
// struct, and this is read from a 4 Hz LVGL timer callback - taskLVGL has about
// 8 KB of stack. See CLAUDE.md "Task stacks on this board are TINY": the same
// mistake boot-looped the device via sys_evt in #307, and it has now been made
// four times. Reads the staged copy, so it reflects a change immediately.
bool settings_get_cw_decode_en(void);
/* The ADIF log window's remembered Today/All choice. false = Today. */
bool settings_get_log_view_all(void);
void settings_set_log_view_all(bool v);
void settings_set_cw_decode_en(bool v);
/* Rows of decoded CW to draw, 2 or 4. The setter also applies it to
   cw_decode.c, which WIPES the line - see cw_decode_set_rows(). */
uint8_t settings_get_cw_decode_rows(void);
void settings_set_cw_decode_rows(uint8_t rows);
void settings_set_distance_in_miles(bool v);
/* Narrow read - the WSPR decode list formats up to 18 rows per repaint on
 * taskLVGL, where settings_load_all()'s multi-kilobyte copy has crashed this
 * project four times. See the stack notes in CLAUDE.md. */
bool settings_get_distance_in_miles(void);
/* #302: how a frequency is punctuated. 0 = dots (what the Tab5 has always
   shown), 1 = comma thousands with a decimal point, which is the USA/HP
   calculator reading Don N2VGU asked for. Both keep a DECIMAL POINT between
   kHz and Hz - 14,074,000 and 14.074.000 are the same number written two
   ways, and 14,074,000 would be Hz. See util/format_freq.h. */
void settings_set_freq_sep_style(uint8_t v);
void settings_set_rit_pill_show(bool v);
void settings_set_still_view(bool v);
void settings_set_spur_mode(uint8_t v);

// FT8 early-decode / fast-pounce timing (debounced flush). When true, plain
// monitoring cuts capture ~1.8 s early so decodes land before the slot
// boundary and a hand-tapped reply can fire in its own slot at a decodable DT.
void settings_set_ft8_early_decode(bool v);
void settings_set_greylist_en(bool v);
bool settings_get_greylist_en(void);    // narrow: row_activate_ex() runs on taskLVGL's small stack
void settings_set_tx_band_guard_off(bool v);
bool settings_get_tx_band_guard_off(void);
void settings_set_tx_subnet_interlock(bool v);   /* T206 - see tx_subnet.h */
bool settings_get_tx_subnet_interlock(void);
void settings_set_pskreporter_en(bool v);
void settings_set_spots_en(bool v);
bool settings_get_spots_en(void);       // narrow: spots_any_source_enabled() runs on render (4096 B stack)
void settings_set_rbn_en(bool v);
bool settings_get_rbn_en(void);         // narrow, same reason
void settings_set_spotmap_en(bool v);   // spot map + its self-spot feeds (see spotmap_en above)
bool settings_get_spotmap_en(void);     // narrow: callers are on small stacks
void settings_set_sota_en(bool v);   // SOTA activations via spothole.app (opt-in)
bool settings_get_sota_en(void);        // narrow, same reason as settings_get_spots_en
void settings_set_ota_autodl(bool v); // #239: download a new release quietly (never applies it)
bool settings_get_sim_mode_en(void);    // narrow: ft8_tx_arm()'s Digi pre-flight runs on WHATEVER
                                         // task armed it - the httpd worker among them (#409)
void settings_set_drawer_expert(bool v); // remember Basic vs Expert across a reboot

// ---- Known WiFi networks --------------------------------------------------
//
// A small most-recently-used list of networks that have actually worked, so the
// radio can find its way onto whichever one is present without being told again
// (Roy KI0ER's request: "remember a few SSID setups ... auto connect if that
// SSID is present"). The list is built implicitly - every successful connection
// promotes its network to the front - so there is nothing to manage by hand.
//
// Deliberately NOT part of qmx_settings_t: settings_load_all() copies that whole
// struct, and it is called from hot paths (the 1 Hz spots repaint, the RBN recv
// loop). Adding ~600 bytes to every one of those copies to hold data only the
// WiFi layer reads would be a poor trade, so these get their own accessors.
#define WIFI_KNOWN_MAX 6

typedef struct {
    char ssid[33];
    char pass[65];
} wifi_known_t;

// How many networks are remembered. Exists so callers that only need the count
// do not have to provide a WIFI_KNOWN_MAX buffer - the WiFi event handlers run on
// the system event task, whose stack is under 3 KB.
int  settings_wifi_known_count(void);

// Copy up to max entries, most-recently-used first. Returns the count written.
int  settings_wifi_known_get(wifi_known_t *out, int max);

// Record a network that just worked, moving it to the front. Updates the stored
// password if it changed. Drops the least-recently-used entry when full.
void settings_wifi_known_remember(const char *ssid, const char *pass);

// Replace the whole list, in the given order (index 0 = most recent). This is
// what a config restore wants: remember() promotes to the front, so replaying an
// exported list through it would come back reversed.
void settings_wifi_known_set_all(const wifi_known_t *list, int n);

// Forget one network (config import uses this to honour a deleted line), or all.
void settings_wifi_known_forget(const char *ssid);
void settings_wifi_known_clear(void);

// Designated-preferred network among the remembered list (Randy N4OPI,
// 2026-09-23): when set and reachable, wifi.c's roam-on-failure path picks it
// outright instead of whichever remembered network is loudest. Empty = no
// preference (default, today's exact behaviour). Not required to already be
// in the known list - it is just an SSID string compared against scan
// results, same as everything else in the roam path.
void settings_get_wifi_preferred_ssid(char out[33]);
void settings_set_wifi_preferred_ssid(const char *ssid);

// Which SSID the stored static IP was made for (Randy N4OPI, 2026-09-26).
// A static address had NO network context: move the Tab5 to another WLAN and
// the old address was still installed, so it associated and then had no usable
// route - the status just reads "Off" with no clue why, and a remote user can
// lock themselves out. Empty = not yet bound; wifi.c binds it to the SSID the
// static config first works on, so an existing user keeps today's behaviour on
// their own network and is protected on every other one.
void settings_get_wifi_static_ssid(char out[33]);
void settings_set_wifi_static_ssid(const char *ssid);

// FT8/FT4 TX tone preference and hold (debounced flush) - see ft8_tx.h for what
// "hold" means to the TX paths. Both are written by the TX tone picker's Apply.
void settings_set_tx_tone_hz(uint16_t v);
void settings_set_tx_tone_hold(bool v);

// Band-plan strip region (debounced flush): 0=auto (derive from grid), 1=R1,
// 2=R2, 3=R3.
void settings_set_bandplan_region(uint8_t v);

// ARRL Field Day exchange mode (debounced flush). When enabled, FT8 QSOs
// exchange class+section (fd_class/fd_section) instead of grid/signal report.
void settings_set_field_day_en(bool v);
/* Narrow read of the Field Day flag. Exists so a 1 Hz UI poll does not have to
   put a whole qmx_settings_t on taskLVGL's stack - see ft8_screen_view.c's CQ
   button label refresh. */
bool settings_get_field_day_en(void);
bool settings_get_fd_mode_active(void);   // narrow: field_day_en && fd_class[0] && fd_section[0]
// Activation session. type: 0 none, then one of the programmes in k_act[]
// (settings.c) - 1 POTA, 2 SOTA, 3 WWFF, 4 IOTA, 5 GMA, 6 WCA, 7 WWBOTA.
// ⛔ Those ids are persisted in NVS: append to the table, never renumber.
// Setting a type with an empty reference is treated as "none" - an activation
// with no reference credits nothing and would only put a meaningless MY_SIG
// in the log.
void settings_set_activation(uint8_t type, const char *ref);
uint8_t settings_get_activation_type(void);
/* Changes whenever the CQ button's text may have changed (presets, selection,
 * callsign, 4-char grid). Polled by ft8_screen_view.c on taskLVGL. */
uint32_t settings_get_cq_label_gen(void);
// Copies the reference into out (always NUL-terminated). Returns false when no
// activation is running, in which case out is set empty.
bool settings_get_activation_ref(char *out, size_t out_sz);
// "POTA" / "SOTA" / NULL. The exact strings ADIF's MY_SIG expects.
const char *settings_activation_sig_name(void);
// How many programmes the table holds, including index 0 ("not activating").
#define SETTINGS_ACT_OTHER 8            // k_act[] id, persisted
// Programme name used by SETTINGS_ACT_OTHER ("LLOTA", "COTA", ...).
void settings_set_activation_sig(const char *sig);
uint8_t settings_activation_type_count(void);
// Text of the Other button: the programme picked for it, or "Other" when none
// was picked or the saved one now has a button of its own.
const char *settings_activation_other_label(void);
// "POTA"/"SOTA"/"WWFF"/"IOTA"/"GMA"/"WCA"/"WWBOTA" for a type id, else NULL.
const char *settings_activation_sig_name_for(uint8_t type);
// An example reference for that programme, for the entry field's placeholder.
const char *settings_activation_ref_hint(uint8_t type);
// One line saying what the programme is, for the Activation window. The
// operator picking WCA for the first time should not have to leave the
// radio to find out what it covers.
const char *settings_activation_desc(uint8_t type);
// The dedicated ADIF field for the RUNNING programme ("MY_POTA_REF",
// "MY_SOTA_REF", "MY_WWFF_REF", "MY_IOTA"), or NULL where the programme has
// none and travels as MY_SIG/MY_SIG_INFO alone.
const char *settings_activation_adif_field(void);
// Contacts needed for a valid activation of the RUNNING programme: POTA 10,
// SOTA 4, WWFF 44. 0 where the programme publishes no single number.
uint8_t settings_activation_target(void);

void settings_set_fd_class(const char *cls);
void settings_set_fd_section(const char *section);

// FT8 simulation mode (debounced flush): phantom-station practice mode -
// see ft8_sim.h. The real QMX is never keyed while this is on.
void settings_set_sim_mode_en(bool v);
/* Called synchronously, on the caller's task, when sim_mode_en changes from
 * true to false - see ft8_sim_turned_off(). One hook; settings.c cannot
 * depend on the FT8 modules. */
void settings_on_sim_off(void (*cb)(void));
void settings_set_wspr_dial_hz(uint32_t v);
void settings_set_wspr_tx_en(bool v);
void settings_set_wspr_rx_cycles(uint8_t v);   // clamped 1-20
void settings_set_wspr_tx_cycles(uint8_t v);   // clamped 0-4, 0 = receive only
void settings_set_wspr_tx_dbm(int8_t v);
int8_t settings_get_wspr_tx_dbm(void);  // narrow: applied at wspr_rx_start()
/* WSPR's OWN dial, which is what its declared power is calibrated against - not
 * wherever the radio happens to be when WSPR is entered. See the long note at
 * wspr_pa_apply_declared_dbm(). */
uint32_t settings_get_wspr_dial_hz(void);
/* 0 = pick a new random tone every burst; otherwise the pinned tone in Hz. */
uint16_t settings_get_wspr_tx_tone_hz(void);
void     settings_set_wspr_tx_tone_hz(uint16_t hz);
// Power calibration table, one band's row at a time (main/ui/power_cal_modal.c).
// Never the whole blob: both copy exactly one pwr_cal_band_t (28 bytes), so a
// caller has no reason to reach for settings_load_all() just for this.
// _set replaces the row for `band` (adding it if the table has a free slot, else
// overwriting whichever row is oldest by cal_unix_time). _get returns false and
// leaves the buffers untouched if `band` has never been calibrated.
/* ---- PER-RADIO power calibration ------------------------------------
 *
 * The calibration is a measurement of ONE radio's PA: a 9 V build, a 12 V
 * build and one with the 4:4 PA mod all answer `PC;` differently at the same
 * Max. PA voltage. Keyed by band alone, swapping in a second QMX would apply
 * the first one's curve - and the declared power we publish to wsprnet would
 * be a figure never measured on the radio actually transmitting.
 *
 * `UI;` (1_04_003 and later) returns the STM32's 96-bit unique ID as 24 hex
 * characters, which is a per-radio identity. settings_radio_identity_changed()
 * is called with it once CAT knows it:
 *
 *   - same radio as last time -> nothing happens;
 *   - different radio -> the table in NVS is PARKED to /spiffs/pcal_<uid>.bin
 *     and that radio's own parked table is loaded in its place, or the table
 *     is cleared if this radio has never been calibrated here.
 *
 * So NVS always holds the ATTACHED radio's table and every existing reader and
 * writer is untouched; only the swap moves anything. Parked tables live in
 * SPIFFS rather than NVS because user_nvs is 24 KB total and one table is
 * ~2.4 KB - three radios would have eaten a third of it.
 *
 * ⚠ A 1_03 radio has no `UI;`, so a swap between two of those cannot be seen.
 * Passing NULL/"" leaves everything alone rather than guessing.
 */
void settings_radio_identity_changed(const char *uid);
bool settings_get_radio_uid(char *out, size_t n);

void settings_set_pwr_cal_band(const char *band, const uint8_t voltage_x10[PWRCAL_STEPS],
                                const uint16_t watts_x100[PWRCAL_STEPS]);
bool settings_get_pwr_cal_band(const char *band, uint8_t voltage_x10[PWRCAL_STEPS],
                                uint16_t watts_x100[PWRCAL_STEPS]);
// The operator's own general "Output power" target, one band at a time -
// independent of WSPR's declared-power dBm (settings_set/get_wspr_tx_dbm),
// which is its own separate number even on the same band. _get returns
// false (watts_x100 untouched) if `band` has no target set yet.
void settings_set_pwr_target_watts(const char *band, uint16_t watts_x100);
bool settings_get_pwr_target_watts(const char *band, uint16_t *watts_x100);

/* The operator's own PA-voltage ceiling - see pa_ceiling_x10 in the struct for
 * why this is not the radio's Max. PA voltage register. 0 = none set, which is
 * the default: the sweep then runs the whole table as it has since v1.16.0.
 * Units of 0.1 V. */
void     settings_set_pa_ceiling_x10(uint16_t v_x10);
uint16_t settings_get_pa_ceiling_x10(void);
// Narrow read of just the callsign - out is NUL'd first, always safe to print
// even if settings aren't ready yet. See pskr_self.c's mqtt_event_handler(),
// which runs on esp-mqtt's OWN internal task (not ours to resize) and used
// to pull a full qmx_settings_t onto that stack for this one field.
void settings_get_my_callsign(char *out, size_t out_sz);
bool settings_get_wspr_pa_reduce(void);         // narrow getter - small-stack callers
void settings_set_wspr_pa_reduce(bool v);       // #290 halve PA voltage while WSPR TX is on
void settings_set_wspr_pa_saved_x10(uint16_t v);// value to restore, tenths of a volt, 0 = none
/* T219: PA voltage before WSPR's declared-power write, and WSPR's own last
 * write, tenths of a volt. Returns true when a restore is owed. 0 = clear. */
bool settings_get_wspr_decl_restore(uint16_t *before_x10, uint16_t *ours_x10);
void settings_set_wspr_decl_restore(uint16_t before_x10, uint16_t ours_x10);

/* Wait until every urgent NVS write staged so far (wspr_pa_saved_x10,
 * wspr_dclrst) is committed by the settings_flush task. The setters never
 * write NVS on the caller's stack, because some callers run on the 4 KB
 * cat_poll stack. False on timeout. Does no NVS work itself. */
bool settings_urgent_sync(uint32_t timeout_ms);
void settings_set_wspr_hop_mask(uint16_t v);
void settings_set_wspr_hop_en(bool v);
void settings_set_ft8_hop_mask(uint16_t v);
void settings_set_ft8_hop_dwell_min(uint8_t v);
void settings_set_ft8_cq_parity(int v);   // anything but 0/1 stores -1 (any)
void settings_set_ft8_hop_cq_split(bool v);
void settings_set_wspr_hop_stay_cycles(uint8_t v);   // clamped 1..30
void settings_set_wspr_en(bool v);   // master switch for the WSPR page - default OFF
void settings_set_wspr_net_en(bool v);   // publish spots to wsprnet - default ON since 2026-11-19
void settings_set_wspr_dump_cycles(uint8_t v);
void settings_set_ft8_op_mode(uint8_t v);

// Last CAT-reported filter width in Hz (debounced flush). Restored at boot
// so the band-plan strip's passband indicator is correct immediately
// instead of showing a generic per-mode default for the first few seconds
// after QMX link-up, until the real FW poll response arrives.
void settings_set_passband_width_hz(uint32_t hz);

// WiFi boot-initiation toggle (debounced flush). When false the radio stays
// idle at boot even if credentials are stored; the user can re-enable from
// the settings drawer.
void settings_set_wifi_enabled(bool v);

// QMX/QMX+ GPS discipline flag (debounced flush). When true the Tab5 will
// NOT push its clock to the QMX after a sync, because the GPS is more
// accurate than anything the Tab5 has (SNTP, FT8, manual).
void settings_set_qmx_gps(bool v);

// Sticky record that we have push-set the connected radio's real-time clock.
// Persisted because the state it describes lives in the RADIO, which outlives a
// Tab5 reboot: a clock we set agrees with ours, so it must never be accepted as
// evidence of GPS discipline. Cleared when the radio's clock is plainly its own
// again (a power cycle drops a QMX's software RTC back to 00:00).
void settings_set_qmx_time_pushed(bool v);

// Freq keypad digit layout: false=phone (1 2 3 top), true=10-key/calculator
// (7 8 9 top). Persisted (debounced flush) so it survives a reboot.
void settings_set_freq_kp_calc(bool v);

// Freq keypad popup position: offset (dx, dy) in pixels from screen center,
// where it last sat after being dragged. Debounced flush (a drag-release
// writes once, not per-pixel during the drag). Deliberately NOT part of
// DIRTY_CONFIG_EXPORT_MASK — purely cosmetic placement, not worth a SD-card
// mirror write.
void settings_set_freq_kp_pos(int16_t dx, int16_t dy);

// Freq keypad popup size (debounced flush): false=normal, true=small
// (toggled by pinch). Persists across power cycles like the position above,
// also deliberately NOT part of DIRTY_CONFIG_EXPORT_MASK for the same reason.
void settings_set_freq_kp_small(bool v);

// QRZ Logbook API key, set via the web UI (debounced flush). Pass NULL or
// empty to clear.
void settings_set_qrz_api_key(const char *key);

// Count of ADIF records already uploaded to QRZ (offset into the log file
// for the next upload batch). Debounced flush.
void settings_set_qrz_uploaded_n(uint32_t n);

// eQSL.cc credentials, set via the web UI (debounced flush). Pass NULL or
// empty to clear. eQSL has no API-key scheme - username+password is the only
// auth eQSL's real-time interface supports.
void settings_set_eqsl_user(const char *user);
void settings_set_eqsl_pswd(const char *pswd);

// QRZ.com Callbook (XML) lookup credentials, set via the web UI (debounced
// flush, one field per call like the eQSL setters above). Pass NULL or empty
// to clear. See the struct field comment in this header for why this is
// separate from qrz_api_key.
void settings_set_qrz_lookup_user(const char *user);
void settings_set_qrz_lookup_pass(const char *pass);

// Narrow getter for net/qrz_coords.c's background task - see the "targeted
// getters, for code on a small stack" note above settings_get_wifi_static().
void settings_get_qrz_lookup_creds(char user[40], char pass[40]);

// HamQTH lookup credentials (net/state_lookup.c). NULL or "" clears.
void settings_set_hamqth_user(const char *user);
void settings_set_hamqth_pass(const char *pass);
void settings_get_hamqth_creds(char user[40], char pass[40]);
// Narrow: the roster's chased State/province groups (ft8_filters_t).
uint8_t settings_get_roster_sub_groups(void);

// Count of ADIF records already uploaded to eQSL (offset into the log file
// for the next upload batch). Debounced flush.
void settings_set_eqsl_uploaded_n(uint32_t n);

// Cloudlog / Wavelog (#171). The URL is the operator's own server.
void settings_set_cloudlog_url(const char *url);
void settings_set_cloudlog_key(const char *key);
void settings_set_cloudlog_station(const char *station_id);
void settings_set_cloudlog_uploaded_n(uint32_t n);

// LoTW station-location fields, set via the web UI's cert-import dialog
// (debounced flush). DXCC is the entity number as a digit string; zones are
// optional and become part of every QSO's signature when set - changing them
// only affects QSOs signed after the change.
void settings_set_lotw_dxcc(const char *dxcc);
void settings_set_lotw_cqz(const char *cqz);
void settings_set_lotw_ituz(const char *ituz);
// US subdivision. NOTE: these share DIRTY_LOTW_DXCC's dirty bit - the 64-bit
// dirty bitmap in settings.c is FULL (bits 0-63 all allocated), and all three
// LoTW location fields are only ever written together (the /api/lotw_cert
// handler and config import), so one bit covers them coherently.
void settings_set_lotw_state(const char *state);
void settings_set_lotw_county(const char *county);

// Static IP. Pass NULL or "" for ip to go back to DHCP. Takes effect on the
// next connect - see wifi.c for why it is applied at STA_CONNECTED and not
// at boot.
void settings_set_wifi_static(const char *ip, const char *mask,
                              const char *gw, const char *dns);

// Count of ADIF records already uploaded to LoTW (offset into the log file
// for the next upload batch). Debounced flush.
void settings_set_lotw_uploaded_n(uint32_t n);

// Read the three upload cursors WITHOUT loading the whole settings struct.
//
// ⛔ Exists because `settings_load_all()` puts a multi-kilobyte
// `qmx_settings_t` on the caller's stack, and the callers that need these
// three numbers are delete/rewrite paths running on small worker tasks. That
// is not hypothetical: doing it the obvious way crashed `adif_delt` with a
// Stack protection fault at 48 s on a 4 KB stack (2026-09-06) - the same bug
// class as the three `wifi.c` instances in CLAUDE.md. Any argument is
// optional (pass NULL).
void settings_get_upload_cursors(uint32_t *qrz, uint32_t *eqsl, uint32_t *lotw,
                                 uint32_t *cloudlog);

// QSO log rotation (adif_log.c). The archived-record count the upload cursors
// were last shifted to, and the shift itself: every cursor drops by
// (to_base - base), clamped at 0, written synchronously before the new base.
uint32_t settings_get_rot_base(void);
void settings_shift_upload_cursors(uint32_t to_base);
// Set the base WITHOUT shifting: a log that adopts the card's archive (restore)
// sets its cursors itself.
void settings_set_rot_base(uint32_t base);

// The size of a card archive the operator declined to adopt, so the offer is
// not raised again for that same file. 0 = none declined.
uint32_t settings_get_archive_declined(void);
void settings_set_archive_declined(uint32_t bytes);

// Set once a QSO log has existed on this unit. A missing log on a unit that
// had one was lost (SPIFFS power-cut damage), not never created - the
// trigger for restoring it from the card.
bool settings_qso_log_seen(void);
void settings_mark_qso_log_seen(void);

// The three fields the spot lane needs, without the whole struct. Same reason:
// it runs on the `render` task, which the settings_load_all() stack guard
// caught with under 2 KB to spare. grid_out must be at least 8 bytes.
void settings_get_spots_lane(uint8_t *region, bool *mode_filter,
                             char *grid_out, size_t grid_sz);

// QMX IF offset calibration trim (Hz). Per-unit oscillator variance shifts
// the +12 kHz IF injection; this trim corrects what users see on the spectrum/
// waterfall. Clamped to +/-200 Hz, persisted to NVS (debounced flush).
void settings_set_cw_cal_hz(int16_t hz);
uint16_t settings_get_sb_lowcut_hz(void);
void     settings_set_sb_lowcut_hz(uint16_t hz);
void settings_set_zoom_factor(float v);

// LCD backlight brightness, 0..100 (debounced flush).
void settings_set_brightness_pct(uint8_t pct);

// Last UI mode: 0=Panadapter, 1=FT8 (debounced flush).
void settings_set_last_ui_mode(uint8_t mode);

// Save last-known UTC unix time from SNTP (debounced flush). Used as a
// "last known date" anchor so the QMX RTC time-of-day (no date) can be
// turned into a full timestamp when SNTP is unavailable (e.g. POTA).
void settings_set_last_unix_time(uint32_t unix_sec);
void settings_set_date_src(uint8_t src);

// Battery care (debounced flush): when enabled, charging is cut once the
// battery reaches charge_limit_pct and resumed with a hysteresis gap below
// it, to avoid holding the pack at 100% indefinitely (long-term battery
// wear). charge_limit_pct is clamped to 50..100.
/* The three fields status_task reads, under one mutex take and with NO
 * qmx_settings_t copy on the caller's stack. sizeof(qmx_settings_t) is
 * 4268 B (measured from the ELF, 2026-11-22) and status_task held two at
 * once on a 13 KB stack - see the comment on the definition in settings.c.
 * Any NULL argument is skipped. */
void settings_get_status_fields(bool *charge_limit_en,
                                uint8_t *charge_limit_pct,
                                bool *resmon_en);

void settings_set_charge_limit_en(bool v);
void settings_set_charge_limit_pct(uint8_t pct);

// Display sleep: minutes of touch inactivity before the backlight turns off
// (0 = never). Any touch wakes it; a two-finger double-tap sleeps immediately.
void settings_set_display_sleep_min(uint8_t minutes);

// Power-cycle relay wiring (debounced flush). Set as a group - the three are
// only ever written together from one form, so they share a dirty bit, the
// same way the LoTW state/county fields share DIRTY_LOTW_DXCC.
// Out-of-range values are clamped to the defaults rather than stored: a pin
// outside gpio_relay.c's 53/54 whitelist would be refused at pulse time
// anyway, and silently keeping it would leave the form showing a setting that
// can never fire.
void settings_set_gpio_relay(uint8_t pin, bool level, uint16_t ms);

// Read the stored relay wiring. Narrow accessor rather than
// settings_load_all() - that is a multi-kilobyte struct and this is read from
// the web handler; see the task-stack notes in CLAUDE.md.
void settings_get_gpio_relay(uint8_t *pin, bool *level, uint16_t *ms);

/* Drive only the selected relay pin, leaving the other hi-Z. The setter
 * re-configures the pads immediately - it has to, because turning it on means
 * RELEASING a pin that is currently driven. See gpio_relay_solo above. */
/* False when the settings partition could not be opened: NOTHING persists
 * this session and every setter is a no-op. See the definition for why that
 * has to be visible rather than logged. */
bool settings_persist_ok(void);

void settings_set_gpio_relay_solo(bool solo);
bool settings_get_gpio_relay_solo(void);

// PORT.A ownership mode (port_a_mode_t). Narrow getter for gpio_relay.c's
// refusals, main.c's boot branch and /api/status - all of them sit on stacks
// that must not carry a qmx_settings_t. Returns PORT_A_MODE_RELAY before
// settings_init(), so a caller running early sees the safe answer.
//
// The setter is the LIVE MODE SEQUENCER, and it is the
// ONLY way the mode changes: it refuses while a relay pulse or power cycle is
// in flight, hands the pins between the two backends, rolls back if the new
// backend cannot start, and writes NVS only once the hardware already matches.
// Returns false when the mode did NOT change (refusal, or a failed UART
// start), so the UI can say so instead of showing a setting that is not real.
// Callers must not write s_pending.port_a_mode directly.
uint8_t settings_get_port_a_mode(void);

/* M-Bus GNSS receiver (Module GPS v2.1 on GPIO2). Narrow accessors - time_sync
 * and main run on small stacks and must not copy qmx_settings_t. */
bool settings_get_gnss_mbus_en(void);
void settings_set_gnss_mbus_en(bool en);
bool    settings_set_port_a_mode(uint8_t mode);

/* RX input source. Narrow accessors for the same reason as the GNSS pair:
 * app_main() reads the source on a small stack, before anything that could
 * afford to copy qmx_settings_t.
 *
 * ⛔ settings_set_rx_source() DOES NOT SWITCH ANYTHING. It records the choice
 * and returns true if a restart is now needed to apply it - the source is
 * latched at boot (see rx_source_t). Every caller must tell the operator;
 * silently storing it would be a control that looks like it did something. */
uint8_t settings_get_rx_source(void);
bool    settings_set_rx_source(uint8_t src);
uint8_t settings_get_line_in_gain_db(void);
void    settings_set_line_in_gain_db(uint8_t db);

/* CW profiles (#359). Narrow accessors, NOT settings_load_all() - that copies a
 * multi-hundred-byte struct and CLAUDE.md records four crash-loops from doing
 * it on a small task stack. idx is 0..CW_PROFILE_COUNT-1.
 * Returns false for an unused slot (centre_hz == 0). */
#define CW_PROFILE_COUNT 4
/* Longest profile name that can be READ on the Tab5. Not a storage limit - the
 * field is 12 bytes - but the limit that matters, because the drawer picker is
 * four buttons across a 520 px drawer, i.e. 116 px each, and at montserrat_20 a
 * name longer than this cannot be shown whole. Enforced in
 * settings_set_cw_profile() rather than in the two callers, so the web form and
 * a config import obey the same rule. The button also ellipsizes, so a name
 * from an older store can never spill into its neighbour. */
#define CW_PROFILE_NAME_MAX 9
/* T188 - what the operator last used on each band: the frequency and the mode.
 * Keyed by the band's centre frequency from cat_get_band_list(), not by its
 * index - the list is the radio's own and may be reordered. Written straight
 * to NVS (a band change is rare and deliberate), not through the dirty bits:
 * DIRTY_WORDS has none left.
 *   _get: false if the band was never stored. Either out pointer may be NULL;
 *         mode comes back "" when only a frequency is known.
 *   _set: freq_hz 0 = keep the stored frequency; mode NULL or "" = keep the mode. */
bool settings_band_mem_get(uint32_t center_hz, uint32_t *freq_hz, char *mode, size_t mode_sz);
void settings_band_mem_set(uint32_t center_hz, uint32_t freq_hz, const char *mode);
/* T195 - the spectrum dB range (Min/Max) each band was LEFT with, keyed like
 * band memory above (Samuel W7STF asked whether the range is per band; it was
 * one global pair, so every band change meant re-setting it). The global
 * db_min/db_max stay the CURRENT range - the web form and config files keep
 * reading them - and a band's stored pair is copied into them on entry.
 *   _get: false if the band was never stored.
 *   _set: ignored for a range under 10 dB, as ui_set_db_range() does. */
bool settings_band_db_get(uint32_t center_hz, int *db_min, int *db_max);
void settings_band_db_set(uint32_t center_hz, int db_min, int db_max);
/* RTTY page dial per band (operator, 2026-11-12: "whenever a specific rtty
 * Freq has been chosen ... make that Freq persistent per band"). Keyed like
 * band memory, own blob for the same reason as T195's. Separate from band
 * memory so the panadapter's recall is untouched.
 *   _get: false if the band was never stored.  _set: freq_hz 0 is ignored. */
bool settings_band_rtty_get(uint32_t center_hz, uint32_t *freq_hz);
void settings_band_rtty_set(uint32_t center_hz, uint32_t freq_hz);

bool settings_get_cw_profile(int idx, char *name, size_t name_sz,
                             uint16_t *centre_hz, uint8_t *mask);
void settings_set_cw_profile(int idx, const char *name,
                             uint16_t centre_hz, uint8_t mask);

/* Tune snap (#347). Narrow accessor - the touch handler reads this on every
 * tap and must not copy the whole settings struct onto taskLVGL's stack. */
uint16_t settings_get_tune_snap_hz(void);
void settings_set_tune_snap_hz(uint16_t hz);

// Resource-monitor floating overlay: shown/hidden, and its dragged position
// (offset in pixels from the screen's top-left, debounced flush). Position
// is deliberately NOT part of DIRTY_CONFIG_EXPORT_MASK - purely cosmetic
// placement, same as the freq keypad's position.
void settings_set_resmon_en(bool v);
void settings_set_resmon_pos(int16_t dx, int16_t dy);

// Force any pending writes to flash immediately. Call before reboot
// if you want absolute certainty. Normally not needed.
void settings_flush(void);

#ifdef __cplusplus
}
#endif