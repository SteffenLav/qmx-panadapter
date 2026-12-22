#include "cat.h"
#include "cat_keying_cmds.h"
#include "tx_band_guard.h"
#include "tx_subnet.h"      /* T206 - the TX interlock, consulted before the band guard */
#include "cw_txq.h"
#include "util/cat_restore.h"   // what the band scan sends to undo itself

#include <string.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>   // isxdigit - validating the UI; unique id
#include <sys/time.h>  // gettimeofday - the GP probe compares against SNTP
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/stream_buffer.h"
#include "esp_log.h"
#include "esp_attr.h"      // EXT_RAM_BSS_ATTR - the CAT RX queue's storage
#include "util/psram_task.h"
#include "esp_timer.h"
#include "esp_err.h"

#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"
#include "bsp/m5stack_tab5.h"

#include "wspr_rx.h"   // wspr_pa_guard_release_pending - see the VN; handler
#include "ui.h"
#include "cw_screen_view.h"   // cw_screen_feed_decoded() (TB; RX path)
#include "diag_log.h"
#include "cw_speed.h"
#include "cw_decode.h"   // TB; - the QMX decodes CW itself, we just read it
#include "settings.h"     // cw_tx_offset_hz - the CW split maintainer reads it live

static const char *TAG = "cat";

#define QMX_VID  0x0483
#define QMX_PID  0xA34C
#define CAT_BAUD_RATE 38400
#define CAT_POLL_INTERVAL_MS 50   // Phase 5.10H: was 200 -> 100 -> 50 (FA every 150 ms)
#define CAT_RX_BUFFER_SIZE 128

#define EVT_DEV_CONNECTED  BIT0
#define EVT_DEV_GONE       BIT1
/* How long the radio may say nothing while we are polling it every 50 ms
 * before the link is treated as dead. Generous by a factor of a hundred: the
 * failure this catches lasted ten minutes and counting. */
#define CAT_RX_DEAD_US     (5 * 1000000)

// USB Audio Class descriptor sub-types we care about
#define USB_CLASS_AUDIO              0x01
#define USB_SUBCLASS_AUDIOCONTROL    0x01
#define USB_SUBCLASS_AUDIOSTREAMING  0x02
#define USB_DESC_TYPE_CS_INTERFACE   0x24
#define USB_DESC_TYPE_CS_ENDPOINT    0x25
#define UAC_AS_GENERAL               0x01
#define UAC_AS_FORMAT_TYPE           0x02
#define UAC_FORMAT_TYPE_I            0x01

static TaskHandle_t s_poll_task = NULL;
static EventGroupHandle_t s_evt_group = NULL;
static cdc_acm_dev_hdl_t s_cdc_dev = NULL;
static volatile bool s_cat_ready = false;

/* ⭐ THE ONE PLACE A CAT COMMAND LEAVES THIS FIRMWARE (T46).
 *
 * Every write to the radio goes through here. Before 2026-10-21 this file made
 * 68 `cdc_acm_host_data_tx_blocking()` calls, 65 of them repeating
 * `s_cdc_dev` plus the cast, the length and the timeout by hand. Jim KC9KKO
 * found that while writing a network transport and had to re-apply the same
 * funnel on every release of ours; it was 63 sites when he measured it on
 * v1.16.11,
 * which is the shape of the problem - roughly one new write site a week.
 * (A plain grep says 69 or 71: two of those are comments, and one is this
 * function's own call. The number of CALL SITES was 68.)
 *
 * ⛔ THE REASON TO DO IT IS NOT THE NETWORK TRANSPORT. We are not taking that
 * (the radio and the Tab5 are co-located by design, and handing the burst
 * schedule to a relay would move transmit timing - and six unattended keying
 * paths - onto software this tree cannot audit). It is that 65 copies of a
 * transport call cannot be changed, instrumented or guarded in one place.
 *
 * ⚠ IT TAKES A LOCAL COPY OF THE HANDLE, deliberately. Every old call site
 * passed the global straight in, so a site that had already checked
 * `if (!s_cdc_dev)` could still hand NULL to the driver if EVT_DEV_GONE
 * cleared it in between - two tasks on one `cdc_acm_dev_hdl_t` is what
 * aborted the device for Dirk DK7CVD (2026-06-29). The copy does not close
 * that race (the handle can still be closed under us), it only stops the NULL.
 *
 * ⚠ NO SITE INSPECTS A SPECIFIC ERROR from the write - checked across all 65
 * before the conversion - so returning ESP_ERR_INVALID_STATE for a missing
 * device flips no caller's logic. Sites that test `!= ESP_OK`, `== ESP_OK`, or
 * ignore the result all behave as before.
 *
 * ⛔ THREE WRITES ARE DELIBERATELY NOT ROUTED THROUGH THIS, and each says so
 * at the site: the two terminal-probe writes (a separate handle on the QMX's
 * port 2, not the CAT port) and cat_usb_shutdown()'s last "TA0;RX;" (it holds
 * its own copy taken before it clears s_cdc_dev, and that ordering IS the
 * discipline - reading the global there would undo it). */
/* ⭐ WHAT WAS SAID LAST, for the CAT RX watchdog to print when the radio goes
 * silent. Randy N4OPI, 2026-11-29 14:01: the QMX stopped answering on BOTH
 * serial ports while its audio ran and it stayed on USB, and the log could not
 * say what we had sent just before - poll commands are not logged. If one
 * command precedes the silence every time, this is what shows it.
 *
 * Every CAT write records itself here: cat_tx() and the few sites that call
 * cdc_acm_host_data_tx_blocking() directly (CW KY, the shutdown RX). The
 * received side keeps the last bytes and when they came. Fixed-size, under a
 * spinlock, no allocation. */
#define TX_HIST_N    20
#define TX_HIST_LEN  24
static struct { int64_t us; char s[TX_HIST_LEN]; } s_tx_hist[TX_HIST_N];
static int          s_tx_hist_next = 0;
static uint32_t     s_tx_hist_total = 0;
static char         s_rx_tail[96];
static size_t       s_rx_tail_len = 0;
static portMUX_TYPE s_hist_mux = portMUX_INITIALIZER_UNLOCKED;
static bool         s_silent_handed_off = false;   /* RX watchdog: host asked to reopen once */

static void tx_hist_note(const void *data, size_t len)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_hist_mux);
    int i = s_tx_hist_next;
    size_t n = len < TX_HIST_LEN - 1 ? len : TX_HIST_LEN - 1;
    for (size_t k = 0; k < n; k++) {
        char c = ((const char *)data)[k];
        s_tx_hist[i].s[k] = (c >= 32 && c < 127) ? c : '.';
    }
    s_tx_hist[i].s[n] = '\0';
    s_tx_hist[i].us = now;
    s_tx_hist_next = (i + 1) % TX_HIST_N;
    s_tx_hist_total++;
    portEXIT_CRITICAL(&s_hist_mux);
}

static void rx_tail_note(const uint8_t *data, size_t len)
{
    portENTER_CRITICAL(&s_hist_mux);
    for (size_t k = 0; k < len; k++) {
        if (s_rx_tail_len == sizeof(s_rx_tail) - 1) {
            memmove(s_rx_tail, s_rx_tail + 1, sizeof(s_rx_tail) - 2);
            s_rx_tail_len--;
        }
        char c = (char)data[k];
        s_rx_tail[s_rx_tail_len++] = (c >= 32 && c < 127) ? c : '.';
    }
    s_rx_tail[s_rx_tail_len] = '\0';
    portEXIT_CRITICAL(&s_hist_mux);
}

/* Printed once per silence event: oldest first, each with how long before
 * now it was written. Copied out under the lock, logged outside it. */
static void cat_dump_history(int64_t now_us, int64_t last_rx_us)
{
    struct { int64_t us; char s[TX_HIST_LEN]; } h[TX_HIST_N];
    char rx[sizeof(s_rx_tail)];
    int first; uint32_t total;
    portENTER_CRITICAL(&s_hist_mux);
    memcpy(h, s_tx_hist, sizeof(h));
    memcpy(rx, s_rx_tail, sizeof(rx));
    first = s_tx_hist_next; total = s_tx_hist_total;
    portEXIT_CRITICAL(&s_hist_mux);
    ESP_LOGW(TAG, "silence history: last bytes in %lld ms ago: \"%s\"",
             (long long)((now_us - last_rx_us) / 1000), rx);
    int n = total < TX_HIST_N ? (int)total : TX_HIST_N;
    int start = total < TX_HIST_N ? 0 : first;
    for (int k = 0; k < n; k++) {
        int i = (start + k) % TX_HIST_N;
        ESP_LOGW(TAG, "silence history: sent %6lld ms ago: %s",
                 (long long)((now_us - h[i].us) / 1000), h[i].s);
    }
}

/* Called by the RX watchdog after it prints the history. The Tab5 has nothing
 * to do here. Another host build may override it to close and reopen its own
 * serial port. */
__attribute__((weak)) bool cat_link_silent_hook(void) { return false; }

static esp_err_t cat_tx(const void *data, size_t len, uint32_t timeout_ms)
{
    cdc_acm_dev_hdl_t dev = s_cdc_dev;
    if (!dev) return ESP_ERR_INVALID_STATE;
    tx_hist_note(data, len);
    return cdc_acm_host_data_tx_blocking(dev, (const uint8_t *)data, len, timeout_ms);
}

bool cat_is_ready(void)
{
    return s_cat_ready;
}
static bool s_audio_dumped = false;

static char s_rx_buf[CAT_RX_BUFFER_SIZE];
static size_t s_rx_len = 0;
// Decoded-CW poll pacing - see the TB phase in poll_task().
#define TB_POLL_MIN_US 500000
static int64_t s_last_tb_us = 0;
static char   s_mm_resp[64] = {0};  // last MM response, set by process_cat_message
static size_t s_mm_resp_len = 0;
static char   s_tm_resp[16] = {0};  // last TM response, set by process_cat_message
static size_t s_tm_resp_len = 0;
static volatile int64_t s_tm_resp_us = 0;  // esp_timer time the TM response landed (GPS-tick sync)

/* GP reply: "GP+DD.DDDDDD+DDD.DDDDDD+YYYYMMDDHHMMSS;" - 39 chars nominal, but
 * the length is NOT asserted. The sign convention changed under us once
 * already (the 1.04_004 manual says longitude EAST is negative; QRP Labs later
 * fixed that as a bug and this bench runs 1_04_010), so anything that depends
 * on the width or the signs of the coordinate fields is a hostage. Only the
 * trailing 14 digits are parsed, and they are what we came for. */
static char   s_gp_resp[48] = {0};
static size_t s_gp_resp_len = 0;
static volatile int64_t s_gp_resp_us = 0;
static char   s_pc_resp[16] = {0};  // last PC (power output) response
static size_t s_pc_resp_len = 0;
static char   s_sw_resp[16] = {0};  // last SW (SWR) response
static size_t s_sw_resp_len = 0;
static char   s_qmx_fw[24] = {0};   // QMX firmware version from VN; (e.g. "1_03_002QMX")
/* UI; - the STM32's 96-bit unique ID as 24 hex chars, i.e. WHICH RADIO this is.
 * 1_04_003 and later only; stays empty on anything older, and an empty string
 * means "unknown", never "a radio with no id". See settings.h's per-radio
 * calibration note for what it is for. */
static char   s_qmx_uid[28] = {0};
// Last AF gain read back from the radio via AG;, in the radio's own 0.25 dB
// steps. -1 = never read. The QMX shows this value on its LCD IN DECIBELS
// (operation manual: "the new volume is displayed ... The volume is shown in
// decibels"), so dB = this / 4 and the drawer slider works in dB to match the
// radio's display exactly.
static volatile int s_af_gain = -1;
/* Last keyer speed read back via KS;, in WPM. -1 = never read.
 * ⛔ NOT 0 for "unknown": 0 is straight-key mode on this radio (op
 * manual 4.5), so a 0 sentinel here would make a real setting
 * indistinguishable from never having asked. */
static volatile int s_keyer_wpm = -1;
/* F36: while a keyboard send runs, the radio holds the SEND speed. See
 * cw_speed.h. Written by the poll task only; s_tb_rx_us says whether the TB
 * t-field below is recent enough to mean "still keying". */
static cw_speed_t       s_cw_speed;
static volatile int64_t s_tb_rx_us = 0;
// Last RF gain read back via RG;, in dB (the radio's own unit here - unlike AG
// there is no quarter-dB scaling). -1 = never read. This is the per-band "RF
// gain (dB)" from the QMX's Band Configuration, 0-99, default 54.
static volatile int s_rf_gain = -1;
// Last SP; (split state) answer: -1 unknown, 0 off, 1 on. Declared up here with
// the other response state because the RX parser runs long before the CW-split
// maintainer that consumes it.
static volatile int s_split_readback = -1;
static char   s_q9_resp[16] = {0};  // last Q9 (IQ mode) response, e.g. "Q91;"
static size_t s_q9_resp_len = 0;
static volatile bool s_iq_mode_confirmed = false;  // true once Q9; readback confirms IQ mode ON
static volatile uint32_t s_vn_answers = 0;         // VN; replies seen - link-up waits on it
// A failed handshake is re-checked before the banner goes up - see iq_recheck().
#define IQ_RECHECK_DELAY_US  20000000LL   // > the 12 s late answers measured (Randy, 11-29)
#define IQ_RECHECK_MAX       3
static volatile int64_t s_iq_recheck_at_us = 0;   // 0 = none scheduled
static int s_iq_rechecks_done = 0;
static char   s_q3_resp[16] = {0};  // last Q3 (VOX enable) response, e.g. "Q30;"
static size_t s_q3_resp_len = 0;
static volatile bool s_vox_disabled = false;  // true once Q3; readback confirms VOX OFF
static uint64_t s_diag_poll_hb_us = 0;  // last diag poll-heartbeat timestamp
static uint64_t s_wspr_pa_check_us = 0; // last non-blocking WSPR PA-guard check
static uint64_t s_wspr_decl_check_us = 0; // last T219 pre-WSPR voltage restore check
#define CAT_POLL_STACK 4096         // internal RAM; high-water logged in poll_task

static uint32_t s_last_freq_hz = 0;
static char s_last_mode_digit = 0;  // Phase 5.10: cached Kenwood mode digit

/* ⭐ T129 (Bryan N0LUF): IS THE RADIO TRANSMITTING, WHOEVER KEYED IT.
 *
 * The Tab5 knew about a transmission only when it started one, so a paddle or
 * straight key on the QMX painted the operator's own CW across the waterfall
 * (T124: 1.0 W into a dummy load lifts the I/Q ~6 dB - the radio's own front
 * end). In CW the poll now asks "KD;SW;" ~4x a second:
 *   KD; - key state, KD1 = key down. CW only (DiGi answers ?;).
 *   SW; - a value only while transmitting; bare "SW;" in receive. This is the
 *         behaviour cat_query_power_swr() already relies on.
 * ⚠ NEITHER HAS BEEN MEASURED AGAINST A HAND KEY. KD may follow each element
 * (key up between dits), SW the whole T/R state. So "transmitting" is EITHER,
 * held for CAT_TX_HANG_US after the last sighting so the gaps between elements
 * do not unblank the waterfall row by row - and every change of either is
 * logged with both readings, so the first paddle session says which tracks.
 * Read by render.c to stop adding waterfall rows. */
#define CAT_TX_POLL_US 250000
#define CAT_TX_HANG_US 700000
static volatile int64_t s_tx_seen_us = 0;
static volatile bool    s_kd_down = false, s_sw_tx = false;
static int64_t          s_last_txpoll_us = 0;

static void tx_sense_note(char which, bool tx)
{
    bool *slot = (which == 'K') ? (bool *)&s_kd_down : (bool *)&s_sw_tx;
    if (*slot != tx) {
        *slot = tx;
        ESP_LOGI(TAG, "TX sense: %s -> %s (KD %d, SW %d)",
                 which == 'K' ? "KD" : "SW", tx ? "TX" : "RX",
                 (int)s_kd_down, (int)s_sw_tx);
    }
    if (tx) s_tx_seen_us = esp_timer_get_time();
}

bool cat_radio_transmitting(void)
{
    int64_t t = s_tx_seen_us;
    return t != 0 && (esp_timer_get_time() - t) < CAT_TX_HANG_US;
}
static int  s_cw_offset_hz = 700;   // CW LO offset read from QMX at connect, default 700
// Which VFO the radio RECEIVES on, from "FR;": 0 = VFO A, 1 = VFO B, 2 = Split.
// -1 = not asked yet / no answer. We poll and write FA, i.e. VFO A ONLY, so a radio
// receiving on B makes every frequency the Tab5 sets invisible and inaudible while
// band select still appears to work - see ensure_rx_vfo_a(). (Markus DL8MBY.)
static int  s_rx_vfo_mode = -1;
// Does the radio report a permanently fitted GPS (QMX+ Internal)? Read once at
// link-up from its GPS & Ser. Ports menu. False until asked, and false on any
// firmware that does not report the item - the safe direction (#174).
static bool s_qmx_gps_source_internal = false;
/* Has the radio ANSWERED the GPS-source question yet? Distinct from the answer
 * itself: "no permanent GPS" and "not asked yet" are both false, and treating
 * them the same is what let us overwrite a GPS radio's clock in the first ~20 s
 * of a session, before the query had landed. See push_to_qmx() in time_sync.c. */
static bool s_qmx_gps_source_known = false;

/* "USB serial ports" on the radio (1 or 2), read at link-up and set to 2 when
 * it says 1 - see the link-up step. -1 = not asked, or not reported. */
static int s_qmx_usb_ports = -1;

/* Position from the last GP reply we understood. 0,0 is a real place in the
 * Atlantic, so "never had one" is a flag, not a magic value. */
static double s_qmx_gps_lat, s_qmx_gps_lon;
static bool   s_qmx_gps_pos_valid = false;
static cat_band_entry_t s_band_list[CAT_MAX_BANDS];
static int              s_band_count = 0;

/* === BAND-LIST TEST STUB (2026-10-04, Brian WA6JFK). KEPT DELIBERATELY. ===
 *
 * ⛔ NOT a temp instrument - do NOT delete it at a cleanup. It was written to
 * test one fix and kept on purpose (operator's decision, 2026-10-04), because
 * it is the ONLY way to exercise a short-band radio on this bench and the bug
 * class it tests has now recurred three times. Nothing here is on a hot path:
 * one `>= 0` compare in cat_get_band_list().
 *
 * The fix for "the browser offers bands the radio does not have" cannot be
 * tested on this bench: the QMX+ here reports all 12 bands, so filtered and
 * unfiltered produce an identical dropdown. This pretends the radio has a
 * SHORT band list so the difference becomes visible.
 *
 * ⛔ RAM ONLY, NEVER NVS, and cleared by any reboot. A persisted band stub
 * would be indistinguishable from a radio fault later, and the whole point of
 * this fix is that a wrong band list is hard to spot.
 *
 * Set with {"action":"band_stub","names":"160,80,60,40,30,20"}; an empty or
 * absent "names" clears it and the real list comes back. */
static cat_band_entry_t s_band_stub[CAT_MAX_BANDS];
static int              s_band_stub_count = -1;   /* <0 = inactive */

int cat_band_stub_set(const char *csv)
{
    if (!csv || !*csv) {
        s_band_stub_count = -1;
        ESP_LOGW(TAG, "BAND STUB CLEARED - the real radio band list is back");
        return -1;
    }
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%s", csv);
    int n = 0;
    for (char *tok = strtok(tmp, ","); tok && n < CAT_MAX_BANDS; tok = strtok(NULL, ",")) {
        while (*tok == ' ') tok++;
        char *e = tok + strlen(tok);
        while (e > tok && (e[-1] == ' ' || e[-1] == 'm' || e[-1] == 'M')) *--e = 0;
        if (!*tok) continue;
        snprintf(s_band_stub[n].name, sizeof(s_band_stub[n].name), "%s", tok);
        /* center_hz is left 0: nothing in the filtering path reads it, and a
         * made-up centre would be a second lie to debug later. */
        s_band_stub[n].center_hz = 0;
        n++;
    }
    s_band_stub_count = n;
    ESP_LOGW(TAG, "BAND STUB ACTIVE: %d band(s) - the radio's real list is HIDDEN", n);
    return n;
}

const cat_band_entry_t *cat_get_band_list(int *out_count)
{
    if (s_band_stub_count >= 0) {          /* TEMP TEST STUB - see above */
        if (out_count) *out_count = s_band_stub_count;
        return s_band_stub;
    }
    if (out_count) *out_count = s_band_count;
    return s_band_list;
}

/* Does the RADIO have this band? (2026-10-04, Brian WA6JFK.)
 *
 * WHY THIS IS A SHARED PREDICATE AND NOT THREE COPIES OF THE TEST:
 * every Tab5 screen already filters its band buttons against the live CAT
 * band list - ft8_screen_view.c's build_preset_column() walks it by name,
 * wspr_screen_view.c's wspr_bands_available() does the same - and the web
 * server did not. It served static tables straight to the browser, so the
 * page offered bands the radio does not have, and picking one sent an FA for
 * a frequency the QMX cannot tune. Brian reported 6 m / 10 m / 12 m from the
 * web UI landing on a frequency nowhere near the band.
 *
 * ⛔ nradio == 0 MEANS "CAT HAS NOT TOLD US YET", NOT "NO BANDS". It must
 * allow everything, exactly as wspr_bands_available() already does - the band
 * list arrives seconds after the browser can first ask, and filtering against
 * an empty list would serve an empty dropdown and read as a worse bug than
 * the one being fixed. Same rule as the CW filter widths at webserver.c:4428,
 * where "the radio did not say" means show all eight.
 *
 * This is the third browser-vs-Tab5 asymmetry of the same shape, after
 * Samuel W7STF's set_mode and set_freq. The others were a dropped call; this
 * one is a missing filter. */
bool cat_radio_has_band(const char *name)
{
    if (!name || !*name) return false;
    int n = 0;
    const cat_band_entry_t *b = cat_get_band_list(&n);
    if (n <= 0 || !b) return true;        /* not known yet - allow all */
    /* .name is a fixed char array in cat_band_entry_t, never a pointer, so
     * there is nothing to null-check here - GCC 12+ rejects the attempt. */
    for (int i = 0; i < n; i++)
        if (strcmp(b[i].name, name) == 0) return true;
    return false;
}
static uint64_t s_last_tx_us = 0;   // for rate-limiting cat_set_frequency
// True only while WE hold the radio in split for the CW transmit offset. Lives
// here rather than beside cw_split_maintain() because cat_request_rit_hz(),
// further up this file, refuses a RIT offset while it is set - the two controls
// are mutually exclusive (see that function).
static bool     s_split_engaged = false;
static volatile uint32_t s_poll_holds  = 0;      /* cat_hold_t bits - see cat.h */
static volatile bool     s_poll_paused = false;  /* == (s_poll_holds != 0), read on the poll path */

// Pending mode digit (Kenwood MD digit '1'-'9') requested from the LVGL thread.
// 0 = nothing pending. Drained by the poll task to avoid a CDC race.
static volatile char s_pending_mode_digit = 0;
static char hamlib_mode_to_digit(const char *mode);  // forward declaration

// Pending frequency (Hz) requested while a TX burst owned the pipe. Drained by
// the poll task once the burst releases it. 0 = nothing pending. See the long
// note in cat_set_frequency() - Randy N4OPI's band change that never took.
static volatile uint32_t s_pending_freq_hz = 0;

// Pending SSB filter bandwidth (Hz) requested from the LVGL thread. The poll
// task drains it on its next cycle so the write happens on the one thread that
// owns the CDC pipe - writing MMSSB|Bandwidth= directly from the UI thread
// raced the FA/MD/FW poll and the QMX got a garbled command (returned ?;),
// which is why BW changes worked only intermittently. 0 = nothing pending.
static volatile uint32_t s_pending_ssb_bw = 0;
/* WSPR PA-voltage guard (#290). Tenths of a volt; 0 = nothing pending.
 * The QMX's own Virtual U3S WSPR runs the PA at 50% voltage (a quarter of the
 * power) because ~110 s of key-down out of every 120 cooks the BS170s. Our
 * WSPR TX is CAT-driven (TX;/TA;/RX;) and therefore does NOT go through that
 * mode, so it gets none of that protection unless we apply it ourselves. */
static volatile uint16_t s_pending_pa_mv10 = 0;      /* set request, 0 = none */
static volatile bool     s_pa_query_pending = false; /* read it back          */
/* Ask the radio whether IT is in split, for callers that are about to transmit
 * and need the answer to be the RADIO's rather than ours. s_split_engaged says
 * only whether WE put it there; a split the operator (or a menu visit) left on
 * is invisible to it. See cat_request_split_read(). */
static volatile bool     s_split_query_pending = false;
/* Set when OUR query goes out, cleared by the reply that answers it.
 * ⛔ WITHOUT THIS THE PARSER STEALS OTHER PEOPLE'S MM REPLIES. s_mm_resp is
 * shared by every MM user in this file, so an unrelated MM Get that happens
 * to answer with a number was filed as the PA voltage. Caught on hardware
 * 2026-08-29: a boot-time MM query answered MM15.0; on a radio whose Max. PA
 * voltage was 11.5, the guard halved 15.0 and would have RESTORED 15.0 -
 * turning the operator's PA UP, the one thing its own comment forbids. */
static volatile bool     s_pa_awaiting_reply = false;
static volatile int16_t  s_pa_voltage_x10 = -1;      /* -1 = not yet known    */
/* T219: a PA write that must first learn the value it replaces. See
 * cat_request_pa_voltage_x10_noting_prior(). 0 = no such write pending. */
static volatile uint16_t s_pa_note_for_x10 = 0;
static int               s_pa_note_stage   = 0;      /* poll task only        */
static int64_t           s_pa_note_deadline_us = 0;  /* poll task only        */
// Last SSB filter width the user set. While non-zero and we're in USB/LSB, the
// FW; poll is dropped from the rotation - reading the filter makes the QMX
// re-assert a stale active width and our setting reverts.
static volatile uint32_t s_ssb_bw_pinned = 0;

// ⛔ "THE RADIO MAY STILL BE TRANSMITTING." Set by ft8_tx when a stop command
// (TA0; / RX;) could not be delivered, cleared only when RX; actually gets
// through. See cat_request_force_rx().
static volatile bool s_force_rx_pending = false;
// Pending AF gain (QMX volume) write, drained by the poll task. Same
// poll-task-owns-the-pipe rule as the filter writes above. Stored +1 so that 0
// can mean "nothing pending" while still allowing a genuine request of AG 0
// (mute) to go through.
static volatile uint32_t s_pending_af_gain_p1 = 0;
// Set when someone wants the radio's current AF gain read back (drawer open).
static volatile bool s_af_gain_query_pending = false;
/* T139 sidetone (CW monitor) level, both halves of it. +1 encoded like the AF
 * gain: 0 has to mean "nothing pending" while a genuine request of 0 (silent
 * monitor) still goes through. The abs/rel pending flag is a tri-state because
 * both of its real values are meaningful. */
static volatile uint32_t s_pending_sidetone_vol_p1 = 0;
static volatile int      s_pending_sidetone_abs    = -1;   /* -1 = nothing pending */
static volatile bool     s_sidetone_query_pending  = false;
static volatile int      s_sidetone_vol = -1;              /* -1 = never read */
static volatile int      s_sidetone_abs = -1;              /* -1 unknown, 0 rel, 1 abs */
/* Top of the range as the RADIO reported it during MM discovery. 0 = not
 * known, which the drawer reads as "offer no control" - the operation manual
 * documents the default (70) and no range, so there is nothing to hard-code
 * that would not be an invention. */
static volatile uint16_t s_sidetone_vol_max = 0;
/* T144 (Michael KZ4LY / Gyula HA3HZ): Semi QSK mode + its paired delay.
 * MM path and list discovered LIVE on bench1 2026-11-04 via the cat_raw dev
 * endpoint - not guessed: MMCW|CW Keyer|Semi QSK (type 5 List, list type
 * 18) and MMCW|CW Keyer|Custom Semi QSK (type 3 Number, 0-999). ML18;
 * answered "OFF|Auto|Contest|Custom dits|Custom decidits|Custom ms",
 * matching the 1_04_001 manual's own wording exactly, so CW_QSK_MODES
 * below is hardcoded rather than re-discovered every boot - same choice
 * the WSPR/SSB/CW bandwidth lists elsewhere in this project already make
 * for a firmware-fixed list. A write of "Auto" was read back as "Auto" on
 * the bench and took effect with no MU; needed (unlike sidetone/PA
 * voltage/CW profile) - send it anyway; relying on this radio's "MM
 * Effect" setting staying Instant on every unit would be the same bet
 * that cost a whole session on the PA-voltage guard.
 * CW_QSK_MODE_COUNT lives in cat.h - shared with callers that build a
 * selector from cat_cw_qsk_modes(). */
static const char *const s_qsk_modes[CW_QSK_MODE_COUNT] = {
    "OFF", "Auto", "Contest", "Custom dits", "Custom decidits", "Custom ms",
};
static char              s_pending_qsk_mode[20] = "";  /* "" = nothing pending */
static volatile int      s_pending_qsk_delay     = -1;  /* -1 = nothing pending */
static volatile bool     s_qsk_query_pending     = false;
static char              s_qsk_mode[20]          = "";  /* "" = never read */
static volatile int      s_qsk_delay             = -1;  /* -1 = never read */
/* +1 encoded for the same reason as the AF gain above: 0 has to mean
 * "nothing pending" while a genuine request of 0 WPM (straight key)
 * still goes through. */
static volatile uint32_t s_pending_keyer_p1 = 0;
static volatile bool s_keyer_query_pending = false;
/* Pending CW profile (#359), drained by the poll task. centre_hz 0 = nothing
 * queued. One slot: a second request before the first is applied simply
 * replaces it, which is what a picker's double-tap should do anyway. */
static volatile uint16_t s_pending_prof_centre = 0;
static volatile uint8_t  s_pending_prof_mask   = 0;

// CW filter width pending write, drained by the poll task as "MMCW|CW passband=".
// Same poll-task ownership as SSB: a direct cross-thread write (e.g. from the
// web/httpd thread) would race the FA/MD/FW poll and garble into ?;. CW commits
// cleanly on its own so no pin is needed - the FW; poll reads the new width back.
static volatile uint32_t s_pending_cw_passband = 0;
// Pending RF gain (RG) write / read-back, drained by the poll task. Same
// poll-task-owns-the-pipe rule as the AF gain above; +1 encoding so a genuine
// request of 0 dB is distinguishable from "nothing pending".
static volatile uint32_t s_pending_rf_gain_p1 = 0;
static volatile bool     s_rf_gain_query_pending = false;

// User-level "release the radio" pause (Stan, via Samuel W7STF): the QMX's own
// menu and its Terminal Applications (Band Configuration) speak over this very
// CDC pipe, so our 50 ms FA/MD/FW poll lands in the middle of whatever the
// operator is doing on the radio. Deliberately a SEPARATE flag from
// s_poll_paused: that one is owned by the FT8 TX burst and is cleared at the
// end of every burst, which would silently cancel the operator's pause.
static volatile bool s_user_paused = false;
// Set when the IQ-mode handshake should be re-run on a live link (resume from
// pause, or the dead-stream watchdog's cheapest recovery step). Drained by the
// poll task, which owns the pipe.
static volatile bool s_pending_iq_reassert = false;

// ---- RIT (receiver incremental tuning) -------------------------------------
//
// Unlike XIT - which the QMX simply does not have, hence the split dance for the
// CW transmit offset - RIT is real and present in BOTH 1_03 and 1_04, so no
// firmware gate is needed. RT sets the mode, RU/RD the offset, RC clears.
//
// ⚠ RU/RD ARE NOT RELIABLY ABSOLUTE. The CAT manual says they set the offset
// absolutely OR move it relatively, depending on the QMX's own System Config
// setting "CAT RU and RD" - which we cannot read and have no business changing.
// So every write goes RC; FIRST (clear to zero, unambiguous in both firmwares)
// and THEN a single RU/RD, which lands on exactly the value we asked for under
// EITHER setting. Never send RU/RD without the RC in front of it.
//
// We own the value rather than polling IF; for it - same reasoning as the pinned
// SSB filter width: the display has to know the offset every frame, and a poll
// would be both slower and a fifth thing competing for this pipe.
static volatile int  s_pending_rit_hz  = 0;
static volatile bool s_rit_pending     = false;
static int           s_rit_hz          = 0;   // what we last commanded

bool cat_cw_tx_offset_engaged(void) { return s_split_engaged; }

void cat_request_rit_hz(int hz)
{
    // RIT and the CW transmit offset are mutually exclusive (Roy KI0ER). The CW
    // offset is implemented as SPLIT - RX on VFO A, TX on VFO B at A+offset -
    // because the QMX has no XIT. Adding RIT on top moves the receiver as well,
    // so the operator is then listening on one frequency, transmitting on a
    // second, and reading a dial that shows a third. Refusing is the honest
    // answer; silently accepting it is how someone ends up calling into empty
    // space and never knowing why.
    //
    // Enforced HERE rather than in the UI so the web API is covered by the same
    // rule. Clearing to zero is always allowed - standing RIT down must never be
    // the thing that gets refused.
    if (hz != 0 && s_split_engaged) {
        ESP_LOGW(TAG, "RIT %+d Hz refused: the CW transmit offset (split) is engaged", hz);
        return;
    }
    if (hz >  CAT_RIT_MAX_HZ) hz =  CAT_RIT_MAX_HZ;
    if (hz < -CAT_RIT_MAX_HZ) hz = -CAT_RIT_MAX_HZ;
    s_pending_rit_hz = hz;
    s_rit_pending    = true;
}

int cat_get_rit_hz(void) { return s_rit_hz; }

void cat_request_mode(const char *mode)
{
    s_pending_mode_digit = hamlib_mode_to_digit(mode);
}

void cat_request_cw_passband(uint32_t hz)
{
    s_pending_cw_passband = hz;
    ui_update_passband_width(hz);  // optimistic; FW; poll confirms within ~150 ms
}

// Same one-read-behind bug as the RF gain below, found by grepping the class
// rather than waiting for it to be reported: the volume slider and the web
// settings form both read s_af_gain, which only moved when an AG; answer landed.
// Nobody had reported it because the drawer is usually the only surface anyone
// changes volume from.
void cat_request_af_gain(uint16_t ag)
{
    if (ag > CAT_AF_GAIN_MAX) ag = CAT_AF_GAIN_MAX;
    s_pending_af_gain_p1 = (uint32_t)ag + 1;
    // Gated, and the read-back deliberately NOT queued here - see
    // cat_request_rf_gain() for both reasons.
    if (cat_is_ready()) s_af_gain = ag;
}

/* Max. PA voltage, in TENTHS of a volt (115 = 11.5 V). Menu and item spelling
 * were read off the radio's own Protection menu through the terminal, not
 * guessed - CLAUDE.md records that guessing MM tokens has cost real time.
 *
 * WARNING: an MM Set is written to the QMX's EEPROM, so this must be called
 * once per session, never per burst. */
void cat_request_pa_voltage_x10(uint16_t v_x10)
{
    s_pending_pa_mv10 = v_x10;
}

/* T219 (Randy N4OPI, 2026-11-25): WSPR -> FT8 left Max. PA voltage at WSPR's
 * declared-power value, because nothing had recorded the value it replaced.
 *
 * Same write as above, but the poll task first reads the radio's CURRENT
 * value, and hands it to wspr_pa_decl_note_prior() just before the write goes
 * out. Done here, in the task that owns the pipe, because only here is the
 * order certain:
 *  - Reading the cache from the caller does not work. It is -1 on the paths
 *    that matter most (boot into WSPR before CAT is up; just after link-up,
 *    which clears it). Queueing a query next to the write from the caller
 *    gives no order either: the caller cannot tell when the reply landed.
 *  - A fresh query, not the cached value: the cache cannot see a change made
 *    on the radio's own front panel. So the poll task clears the cache and
 *    then queries, and waits for THAT answer.
 * Bounded: if the radio has not answered in 1.5 s the write goes out anyway
 * and the prior is reported as -1 (unknown). A declared power that is not
 * applied is the dangerous direction; a restore that cannot happen is not. */
void cat_request_pa_voltage_x10_noting_prior(uint16_t v_x10)
{
    s_pa_note_for_x10 = v_x10;
    s_pending_pa_mv10 = v_x10;
}

void cat_query_pa_voltage(void)
{
    s_pa_query_pending = true;
}

/* ⭐ WHY THIS EXISTS: a WSPR beacon in split transmits on VFO B while FA; still
 * reports A, so the Tab5, wsprnet and everyone who copies the spot are told a
 * frequency the signal was never on. John W5JSS, 2026-09-18: his WSPR was not
 * being spotted, and it started working the moment he "cleared the B VFO
 * display" - the QMX's dual-VFO state, which this file already records as not
 * clearable over CAT (only MU; or a power cycle).
 *
 * Deliberately a QUERY and nothing more. Standing someone's split down for them
 * is what cw_split_maintain() explicitly refuses to do - "an operator running
 * their own split has not asked us to interfere" - and that rule does not stop
 * applying because the mode changed. The caller refuses to key instead. */
void cat_request_split_read(void)
{
    s_split_query_pending = true;
}

/* -1 unknown / not answered yet, 0 simplex, 1 split. NEVER treat -1 as split:
 * refusing to transmit on "don't know" would ground the beacon on any radio
 * that is slow to answer. */
int cat_get_split_state(void)
{
    return s_split_readback;
}

int16_t cat_get_pa_voltage_x10(void)
{
    return s_pa_voltage_x10;
}

/* T219: false while a PA write, or the read-back that follows it, is still on
 * its way. A write does NOT clear the cache (only a raw terminal command does),
 * so until the read-back lands cat_get_pa_voltage_x10() still holds the value
 * from BEFORE the write. A confirm-by-read-back check must not act on that. */
bool cat_pa_voltage_settled(void)
{
    return s_pending_pa_mv10 == 0 && s_pa_note_for_x10 == 0
        && !s_pa_query_pending && !s_pa_awaiting_reply;
}

void cat_request_ssb_bandwidth(uint32_t hz)
{
    s_pending_ssb_bw = hz;
    s_ssb_bw_pinned  = hz;
    // Drive the BW label optimistically from the requested value. While a width
    // is pinned, FW; is dropped from the poll (it makes the QMX revert the live
    // filter), so no FW response ever arrives to refresh the label via
    // ui_update_passband_width(). The touch path updated the label itself; the
    // web path did not, so a web BW change applied to the radio but never showed
    // on the Tab5. Doing it here covers every caller (touch, web, mode restore).
    ui_update_passband_width(hz);
}

// Optimistic cache update + a queued read-back, and BOTH are load-bearing
// (Samuel W7STF, v1.8.0: "QMX RF gain doesn't appear to track between Tab5 and
// Web-UI"). s_rf_gain used to change only when an RG; answer arrived, so every
// reader of cat_get_rf_gain() - the drawer on open, and /api/settings on every
// GET - served the value from BEFORE this write. Change it on one surface, open
// the other, and you saw the old number; the second open was right. Setting the
// cache here makes the two agree immediately, and the read-back still lets the
// radio correct us if it clamped or ignored the write, so the radio remains the
// source of truth.
void cat_request_rf_gain(uint8_t db)
{
    if (db > CAT_RF_GAIN_DB_MAX) db = CAT_RF_GAIN_DB_MAX;
    s_pending_rf_gain_p1 = (uint32_t)db + 1;
    // Gated on the link being up, because -1 means "the radio has never told us"
    // and both UIs render that as "reading..."/unknown rather than as a number.
    // With no radio attached the write is never going to leave the poll task, so
    // caching it would turn an honest unknown into a figure nothing ever applied
    // - the same rule as never writing a signal report we did not exchange.
    // ⚠ DO NOT queue the read-back here. The poll task services the query branch
    // BEFORE the write branch, so asking from this side sent RG; first, the radio
    // answered with its PRE-WRITE value, and that overwrote the optimistic figure -
    // making a stale read guaranteed instead of merely likely. Measured on hardware
    // 2026-08-12: wrote 55, read 54, and only the NEXT read said 55. The read-back is
    // queued by the write branch itself, after the value has gone out.
    if (cat_is_ready()) s_rf_gain = db;
}

void cat_query_rf_gain(void)
{
    s_rf_gain_query_pending = true;
}

int cat_get_rf_gain(void) { return s_rf_gain; }

void cat_request_iq_reassert(void)
{
    s_pending_iq_reassert = true;
}

bool cat_user_pause_active(void) { return s_user_paused; }

void cat_user_pause_set(bool paused)
{
    if (s_user_paused == paused) return;
    s_user_paused = paused;
    if (paused) {
        // Drop anything queued but not yet sent. These would otherwise flush
        // the moment we resume - minutes later, describing a radio state the
        // operator has since changed by hand in the very menu they paused us
        // to use.
        s_pending_mode_digit    = 0;
        s_pending_freq_hz       = 0;
        s_pending_ssb_bw        = 0;
        s_pending_cw_passband   = 0;
        s_pending_af_gain_p1    = 0;
        s_pending_rf_gain_p1    = 0;
        s_af_gain_query_pending = false;
        s_rf_gain_query_pending = false;
        s_pending_keyer_p1      = 0;
        s_keyer_query_pending   = false;
        /* T139: and the sidetone pair, which matters more than most here - the
         * operator pauses us precisely to use the radio's own CW menu, and
         * these two live in it. Flushing a queued write minutes later would
         * overwrite what they just set by hand. The READ-BACKS are dropped
         * too, and the stored values below are left alone on purpose: they are
         * last known, which is what the surfaces label them as. */
        s_pending_sidetone_vol_p1 = 0;
        s_pending_sidetone_abs    = -1;
        s_sidetone_query_pending  = false;
        ESP_LOGI(TAG, "CAT paused by operator - radio released (no polling)");
    } else {
        // Coming back: the radio may have been through its own menu, which can
        // drop IQ mode (Q9 is session state) and stop the audio stream. Re-run
        // the handshake before trusting the spectrum again - the poll task does
        // it on its next cycle, since it owns the pipe.
        s_pending_iq_reassert = true;
        /* T139: re-read the sidetone pair. The pause exists so the operator
         * can work the radio's own CW menu, which is where both of these
         * live, so assuming they are unchanged is exactly the wrong bet. */
        s_sidetone_query_pending = true;
        ESP_LOGI(TAG, "CAT resumed by operator - re-checking IQ mode");
    }
}

int cat_get_af_gain(void) { return s_af_gain; }

void cat_request_keyer_wpm(uint16_t wpm)
{
    /* No clamp. The CAT manual states no range for KS, so a ceiling here
     * would be invented, and an invented ceiling silently refusing a speed
     * the radio would have accepted is worse than letting the radio answer
     * for itself. The read-back below is what the surfaces then show. */
    s_pending_keyer_p1 = (uint32_t)wpm + 1;
}

void cat_query_keyer_wpm(void)
{
    s_keyer_query_pending = true;
}

/* ⚠ The PADDLE speed, also while the radio is at the send speed (F36) - every
 * surface that shows or steps "WPM" means the paddle. */
int cat_get_keyer_wpm(void) { return s_cw_speed.over ? s_cw_speed.key_wpm : s_keyer_wpm; }

void cat_query_af_gain(void)
{
    // Just asks; process_cat_message() stores the answer in s_af_gain. Queued
    // through the same pending mechanism as the write so the poll task owns the
    // pipe (see cat_request_af_gain).
    s_af_gain_query_pending = true;
}

/* ---- T139: the CW sidetone (monitor) level -------------------------------
 * See cat.h for why this is MM and not a two-letter command, why nothing is
 * cached in NVS, and why the write is deferred to a slider RELEASE. */
void cat_request_sidetone_vol(uint16_t v)
{
    uint16_t top = s_sidetone_vol_max;
    /* No discovered range means no write. Clamping against a number invented
     * here would send the radio a value its own menu may refuse, and the
     * refusal arrives as a bare ?; that tells the operator nothing. */
    if (!top) return;
    if (v > top) v = top;
    s_pending_sidetone_vol_p1 = (uint32_t)v + 1;
}

void cat_request_sidetone_absolute(bool absolute)
{
    s_pending_sidetone_abs = absolute ? 1 : 0;
}

void cat_query_sidetone(void)
{
    s_sidetone_query_pending = true;
}

int cat_get_sidetone_vol(void)      { return s_sidetone_vol; }
int cat_get_sidetone_absolute(void) { return s_sidetone_abs; }
uint16_t cat_sidetone_vol_max(void) { return s_sidetone_vol_max; }

/* ---- CW-page sidetone auto-management - see cat.h for the why ----------- */
static volatile bool s_sidetone_automirror = false;

void cat_sidetone_set_automirror(bool on) { s_sidetone_automirror = on; }
bool cat_sidetone_automirror_active(void) { return s_sidetone_automirror; }

void cat_sidetone_mirror_from_af_gain(uint16_t ag)
{
    if (!s_sidetone_automirror) return;
    uint16_t top = s_sidetone_vol_max;
    if (!top) return;   // range not discovered - same guard as cat_request_sidetone_vol()
    uint32_t db = ag / 4;
    if (db > CAT_AF_GAIN_DB_MAX) db = CAT_AF_GAIN_DB_MAX;
    /* 15% floor: the point of this feature is that the sidetone must never go
     * silent, which plain Relative does not guarantee (it has no floor at
     * all) - so this is a deliberate improvement over Relative, not a copy
     * of it. The rest of the range is a straight line in dB, same unit the
     * QMX volume slider already uses. */
    uint16_t floor = (uint16_t)((uint32_t)top * 3 / 20);
    uint16_t span  = (uint16_t)(top - floor);
    uint16_t target = (uint16_t)(floor + (uint32_t)span * db / CAT_AF_GAIN_DB_MAX);
    cat_request_sidetone_vol(target);
}

int cat_get_cw_offset_hz(void) { return s_cw_offset_hz; }
bool cat_qmx_gps_source_internal(void) { return s_qmx_gps_source_internal; }
bool cat_qmx_gps_source_known(void)    { return s_qmx_gps_source_known; }
int  cat_qmx_usb_serial_ports(void)    { return s_qmx_usb_ports; }
const char *cat_get_qmx_fw(void) { return s_qmx_fw; }
const char *cat_get_qmx_uid(void) { return s_qmx_uid; }
bool cat_get_iq_mode_confirmed(void) { return s_iq_mode_confirmed; }
bool cat_get_vox_disabled(void) { return s_vox_disabled; }

bool cat_qmx_fw_at_least(int major, int minor, int patch)
{
    if (s_qmx_fw[0] == '\0') return false;
    int maj = 0, min = 0, pat = 0;
    if (sscanf(s_qmx_fw, "%d_%d_%d", &maj, &min, &pat) != 3) return false;
    if (maj != major) return maj > major;
    if (min != minor) return min > minor;
    return pat >= patch;
}

// Extra "PC;SW;" poll step for a live readout while QMX SWR Tune mode (MD8;,
// 1_04+) is transmitting. See cat_tune_poll_set_active() in cat.h.
static volatile bool s_tune_poll_active = false;
void cat_tune_poll_set_active(bool active) { s_tune_poll_active = active; }

// ---- CW keyer / decoder surface (CW page, v1.4) ----------------------------
// KY send text is APPENDED to a queue (cw_txq.c) by the LVGL thread and handed
// to the radio by the poll task, one chunk at a time, each only once the TB
// t-field says the previous one has finished - see cw_txq.h for why it waits
// for EMPTY rather than topping the radio's buffer up.
//
// ⛔ THIS USED TO BE ONE STAGING SLOT, and a second send before the first
// drained REPLACED it. The comment here said the radio's "80-char circular KY
// buffer does the real queuing" - nobody had measured that, and nothing could
// be typed while the radio keyed (Ralph DL1HR asked for type-ahead,
// 2026-11-10) or stopped before it was keyed (T145, Michael KZ4LY).
// KY message format. The QMX has TWO separate KY implementations selected by
// its own "KY TS480" System Config item: the default QRP Labs / Elecraft-like
// free-length form ("KY <text>;") and the Kenwood TS480 form (a FIXED
// 24-character space-padded message). On the bench QMX+ (fw 1_04_004) the
// free-length form is accepted but never keys - TB's t-field, the only honest
// "is it keying" observable, stays 0, while the radio's own front-panel
// message send does move it (see docs/cw-page-design.md). The TS480 path is a
// different code path inside the radio and is the cheapest remaining thing to
// try. Set true ONLY together with "KY TS480 = YES" on the radio - the two
// must agree.
//
// If TS480 turns out to be the working path, this is also where the ABORT
// answer lives: in that mode a message of ALL SPACES stops sending.
#define CAT_KY_TS480_LEN 24
static volatile bool    s_ky_ts480_compat = false;  // EXPERIMENT 2026-08-04
static cw_txq_t         s_cw_txq;                     // zero-init == cw_txq_init()
static portMUX_TYPE     s_cw_send_mux = portMUX_INITIALIZER_UNLOCKED;
/* s_keyer_wpm is declared once near the top - the branch had its own copy,
 * removed with the rest of its keyer pipeline (merge 2026-10-19). */
static volatile int     s_cw_tx_remaining = -1;       // TB t-field, -1 unknown
static volatile bool    s_cw_poll_active = false;     // TB; poll while CW page shown

bool cat_request_cw_send(const char *text)
{
    if (!text || !text[0]) return true;
    /* F36: the speed may have been turned on the radio since the last read, and
     * it is the one to restore. The query goes out before the queue drains. */
    if (settings_get_cw_send_wpm() && !s_cw_speed.over) s_keyer_query_pending = true;
    portENTER_CRITICAL(&s_cw_send_mux);
    bool ok = cw_txq_push(&s_cw_txq, text);
    portEXIT_CRITICAL(&s_cw_send_mux);
    if (!ok) ESP_LOGW(TAG, "CW queue full - refused '%s'", text);
    return ok;
}

int cat_cw_send_cancel(void)
{
    portENTER_CRITICAL(&s_cw_send_mux);
    int n = cw_txq_cancel(&s_cw_txq);
    portEXIT_CRITICAL(&s_cw_send_mux);
    if (n) ESP_LOGI(TAG, "CW queue cancelled - %d char(s) never sent", n);
    return n;
}

int cat_cw_send_queued(void)
{
    portENTER_CRITICAL(&s_cw_send_mux);
    int n = cw_txq_queued(&s_cw_txq);
    portEXIT_CRITICAL(&s_cw_send_mux);
    return n;
}

int  cat_get_cw_tx_remaining(void) { return s_cw_tx_remaining; }

void cat_cw_poll_set_active(bool active)
{
    s_cw_poll_active = active;
    if (!active) {
        s_cw_tx_remaining = -1;   // stale TX-progress must not linger
        /* Leaving the CW page stops what has not been keyed yet. Typed-ahead
         * text going out after the operator has left the page that shows it
         * would be transmission nobody is watching. */
        cat_cw_send_cancel();
    }
}
esp_err_t cat_send_raw_cmd(const char *fmt, ...)
{
    if (!s_cdc_dev) return ESP_ERR_INVALID_STATE;
    char buf[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    size_t len = strlen(buf);
    ESP_LOGI("cat", "raw cmd: %s", buf);
    /* A raw command that touches Max. PA voltage invalidates our cached copy.
     * The reply to a HAND-sent read is correctly refused by the gated parser
     * (it is not a reply to a query we made), so without this the cache keeps
     * an old value and the next burst LABELS ITSELF WRONG - which happened on
     * 2026-08-29: a burst at a hand-set 7.5 V announced PA=15.0 V. A label that
     * can be stale is worse than one that admits it does not know. */
    if (strstr(buf, "Max. PA voltage")) s_pa_voltage_x10 = -1;
    return cat_tx(buf, len, 200);
}

/* ⛔ THE ONE DOOR FOR CAT TEXT FROM OUTSIDE THE FIRMWARE - T64.
 *
 * `/api/cmd {"action":"cat_raw","cmd":"TX;"}` keyed the radio in every release
 * up to v1.20.3: cat_send_raw_cmd() has no guard, and the action has no gate,
 * so any browser that could reach the web UI could transmit on any frequency.
 * The band guard's six other sites are found by grepping our source for the
 * literal "TX;" (tools/check_tx_guard.py), and a command that arrives at
 * RUNTIME is invisible to that - the checker passed the build that shipped it.
 * Proven reachable on the released build 2026-10-22 with a harmless `FA;`.
 *
 * So the fix is not another call site, it is a DOOR: one place that runtime
 * text has to pass, which classifies it and consults the guard with the RF that
 * would actually be emitted. The checker now refuses any direct
 * cat_send_raw_cmd() under main/net/, which is what keeps the next pass-through
 * (T63) honest.
 */
esp_err_t cat_send_external_cmd(const char *cmd, int sockfd, char *err, size_t err_len)
{
    if (err && err_len) err[0] = '\0';
    if (!cmd || !cmd[0]) return ESP_ERR_INVALID_ARG;
    if (!s_cdc_dev) return ESP_ERR_INVALID_STATE;

    cat_keying_t k;
    cat_keying_classify(cmd, &k);
    if (k.keys) {
        /* T206 TX INTERLOCK, FIRST. Who is asking is settled before anything
         * about what they asked for, because the cheapest refusal is the one
         * that never looked at the dial. The fd is the request's own socket
         * and the peer comes from getpeername(); a NEGATIVE fd is a refusal
         * while the interlock is on - this door exists for text from OUTSIDE
         * the firmware, so "no socket" means the caller cannot be placed,
         * which is exactly the case to refuse. */
        char serr[220];
        if (!tx_subnet_allows_fd(sockfd, "raw CAT", serr, sizeof serr)) {
            ESP_LOGW("cat", "external cmd REFUSED by the TX interlock (%s): %s", k.verb, cmd);
            if (err && err_len) snprintf(err, err_len, "%s", serr);
            return ESP_ERR_NOT_ALLOWED;
        }
        /* ⛔ The dial is the only thing we know about what this will emit, so
         * not knowing it is a refusal here. The internal paths are documented
         * to pass in that case - a guard that blocks every burst on a flaky
         * link is worse than one gap - but a raw command is never the only way
         * to get a signal out, so refusing costs the operator nothing. */
        uint32_t dial = cat_get_frequency();
        if (dial == 0) {
            ESP_LOGW("cat", "external cmd REFUSED (%s keys, dial unknown): %s", k.verb, cmd);
            if (err && err_len) {
                snprintf(err, err_len,
                         "%s would key the radio and the dial is not known yet", k.verb);
            }
            return ESP_ERR_NOT_ALLOWED;
        }
        /* dial + audio is what goes on the air, which is the whole lesson of
         * the 60 m fault. With no TA in the text the carrier is at the dial. */
        uint32_t lo = dial, hi = dial;
        if (k.audio_known) {
            lo = dial + k.audio_hz;
            hi = lo;
        }
        char why[96];
        if (!tx_band_guard_allows(lo, hi, "raw CAT", why, sizeof(why))) {
            ESP_LOGW("cat", "external cmd REFUSED (%s): %s - %s", k.verb, cmd, why);
            if (err && err_len) snprintf(err, err_len, "%s", why);
            return ESP_ERR_NOT_ALLOWED;
        }
        ESP_LOGW("cat", "external cmd KEYS (%s) and the guard allowed it at %lu Hz: %s",
                 k.verb, (unsigned long)lo, cmd);
    }
    return cat_send_raw_cmd("%s", cmd);
}

/* PC has 0.1 W steps. At a low Max. PA voltage the radio transmits and PC
 * still reads 0: 1.3 V (the 0.10 W step) gave PC00 with SW151, measured on
 * bench1 2026-12-23, and PSK31 aborted with "set SSB Input to USB" (Bryan
 * N0LUF). At 8.5 V a PSK31 over read 0.6 W; 5.0 V leaves about 0.2 W.
 * A zero reading proves a fault only with a bare SW (radio in receive), an
 * unknown PA voltage, or 5.0 V and up. */
bool cat_zero_power_is_no_rf(float swr)
{
    const int pa = cat_get_pa_voltage_x10();
    return swr < 0 || pa < 0 || pa >= 50;
}

esp_err_t cat_query_power_swr(float *power_w, float *swr)
{
    if (!s_cdc_dev) return ESP_ERR_INVALID_STATE;

    s_pc_resp_len = 0;
    s_sw_resp_len = 0;

    esp_err_t err = cat_tx("PC;SW;", 6, 200);
    if (err != ESP_OK) return err;

    for (int wi = 0; wi < 20 && (s_pc_resp_len == 0 || s_sw_resp_len == 0); wi++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (power_w) {
        // QMX PC; power scaling is firmware-dependent. Re-measured 2026-06-28
        // on-air: raw/5 read 2x the real power, so it's raw/10 now (matches
        // standard Kenwood ×10). The earlier raw/5 was calibrated against older
        // QMX firmware (1_03); the 1_04 beta changed PC encoding (see memory
        // reference_qmx_1_04_firmware). Keep this in sync with
        // cat_pwr_swr_async_read() below.
        *power_w = (s_pc_resp_len >= 3) ? (float)atoi(s_pc_resp + 2) / 10.0f : -1.0f;
    }
    if (swr) {
        // Bare "SW;" (len 3, nothing between prefix and terminator) means the
        // radio was in Receive mode when queried - no valid reading.
        *swr = (s_sw_resp_len > 3) ? (float)atoi(s_sw_resp + 2) / 100.0f : -1.0f;
    }

    ESP_LOGI(TAG, "PC;SW; -> pc='%s' sw='%s'", s_pc_resp, s_sw_resp);

    if (s_pc_resp_len == 0 && s_sw_resp_len == 0) return ESP_ERR_TIMEOUT;
    return ESP_OK;
}

// Split, non-blocking variant of cat_query_power_swr() for LIVE display during
// an FT8 burst. cat_query_power_swr() blocks up to ~600 ms waiting for the
// response, which would overrun the 160 ms FT8 symbol timing and corrupt the
// transmitted signal. Instead the caller fires _send() once (a ~ms CDC write,
// bounded to 50 ms) right after a symbol, keeps transmitting, and _read()s the
// async-captured response a few symbols later (pure buffer parse, no wait). The
// RX path (process_cat_message) fills s_pc_resp/s_sw_resp regardless of who is
// waiting, so the response lands on its own. The QMX answers PC;/SW; while
// keyed, same as the unchanged end-of-burst query.
esp_err_t cat_pwr_swr_async_send(void)
{
    if (!s_cdc_dev) return ESP_ERR_INVALID_STATE;
    s_pc_resp_len = 0;
    s_sw_resp_len = 0;
    return cat_tx("PC;SW;", 6, 50);
}

// Parse whatever response has arrived since the last _send(). Returns ESP_OK
// with a valid reading once both PC; and SW; have answered; ESP_ERR_TIMEOUT
// (and *power_w/*swr left at -1) if they haven't yet. Never blocks.
esp_err_t cat_pwr_swr_async_read(float *power_w, float *swr)
{
    if (power_w) *power_w = (s_pc_resp_len >= 3) ? (float)atoi(s_pc_resp + 2) / 10.0f  : -1.0f;  // see cat_query_power_swr re: /10
    if (swr)     *swr     = (s_sw_resp_len >  3) ? (float)atoi(s_sw_resp + 2) / 100.0f : -1.0f;
    if (s_pc_resp_len == 0 || s_sw_resp_len == 0) return ESP_ERR_TIMEOUT;
    // Log the RAW strings, not just the scaled result. The /10 divisor is the one
    // thing about this path that has actually been wrong before (it was /5 in
    // v0.16.0, changed to /10 on 2026-06-28 after an on-air measurement), and a
    // field report of "the power reading is always X" cannot be settled without
    // knowing what the radio actually sent. This is the blocking path only - the
    // FT8 burst reads it once per transmission, so ~1 line per 15 s.
    ESP_LOGI(TAG, "pwr/swr raw: pc='%s' sw='%s'", s_pc_resp, s_sw_resp);
    return ESP_OK;
}

/* See cat.h for the measurement that made this a count instead of a flag. */
static const char *hold_name(uint32_t mask)
{
    if (mask == 0)                                     return "nobody";
    if (mask == CAT_HOLD_TX_BURST)                     return "a TX burst";
    if (mask == CAT_HOLD_TIME_SYNC)                    return "the time sync";
    return "a TX burst + the time sync";
}

void cat_poll_hold(cat_hold_t who)
{
    const uint32_t before = s_poll_holds;
    s_poll_holds |= (uint32_t)who;
    s_poll_paused = (s_poll_holds != 0);
    if (s_poll_holds != before)
        ESP_LOGI(TAG, "background poll HELD by %s", hold_name(s_poll_holds));
}

void cat_poll_release(cat_hold_t who)
{
    const uint32_t before = s_poll_holds;
    s_poll_holds &= ~(uint32_t)who;
    s_poll_paused = (s_poll_holds != 0);
    if (s_poll_holds != before)
        ESP_LOGI(TAG, "background poll released by %s - now held by %s",
                 hold_name((uint32_t)who), hold_name(s_poll_holds));
}

bool cat_poll_held_by_other(cat_hold_t me)
{
    return (s_poll_holds & ~(uint32_t)me) != 0;
}

static void link_task(void *arg);
static void poll_task(void *arg);
static bool handle_rx(const uint8_t *data, size_t data_len, void *user_arg);
static void cat_rx_task(void *arg);
static void cat_rx_queue_init(void);
static bool cat_rx_queue_ready(void);
static void handle_cdc_event(const cdc_acm_host_dev_event_data_t *event, void *user_ctx);
static esp_err_t try_open_qmx(void);
static void process_cat_message(const char *msg, size_t len);
static void diag_log_rx(const char *msg, size_t len);

/* ⭐ "IS THE TAB5 EVEN LISTENING YET?" - see cat_host_is_up().
 *
 * Dennis WN4FLA and Gyula HA3HZ, 2026-09-30/10-01: the "Now turn on or reboot
 * your QMX/+" overlay appears the instant the screen does, which is BEFORE this
 * function has run. At that point the Tab5 has not opened the CDC host at all,
 * so a QMX that is switched on and perfectly healthy is still reported as
 * missing - the prompt is describing the Tab5's own start-up, not the radio.
 *
 * Measured on bench dev: cat_init() returns at 7,403 ms. Everything before that
 * is the Tab5's own boot and nothing about the radio can be concluded from it.
 *
 * ⛔ DELIBERATELY NO SETTLE TIMER ON TOP. Once the host is open the prompt is
 * legitimate again - the radio may genuinely be off, or still enumerating - and
 * a fixed "wait N seconds more" would be inventing a number. The same bench
 * shows 45 s between cat_init() and the first CAT answer when the QMX needed a
 * power cycle, so any settle long enough to cover enumeration would be long
 * enough to hide a genuinely dead radio. */
static volatile bool s_cat_host_up;

bool cat_host_is_up(void)
{
    return s_cat_host_up;
}

esp_err_t cat_init(void)
{
    ESP_LOGI(TAG, "CAT init (Phase 3.1 - descriptor dump on first connect)");

    s_evt_group = xEventGroupCreate();
    if (!s_evt_group) return ESP_ERR_NO_MEM;

    esp_err_t err = ESP_OK;
err = cdc_acm_host_install(NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cdc_acm_host_install failed: 0x%x", err);
        return err;
    }
    ESP_LOGI(TAG, "CDC-ACM host driver installed");

    /* CAT RX processing, off the USB task - see handle_rx(). Created BEFORE the
     * link task, so the first byte the radio sends has somewhere to go. */
    cat_rx_queue_init();
    if (!cat_rx_queue_ready()) return ESP_ERR_NO_MEM;
    /* 4096 -> 9216, 2026-09-15: crashed on hardware within seconds of the QMX
     * enumerating - "Stack protection fault", task cat_rx, core 1, ~6.5 s of
     * uptime. The old 4096 figure was "proven" against the CDC driver's own
     * stack before this session's two qmx_settings_t growths (Calibrate
     * Power's table, then its 23 -> 45-step sweep - see
     * [[feedback_generous_not_incremental_stack_fix]]); whatever
     * process_cat_message() reaches on a band/frequency change apparently
     * touches it too. Bumped generously rather than root-caused further,
     * same as every other task in this sweep - PSRAM-backed, costs nothing
     * but PSRAM. */
    if (!psram_task_create(cat_rx_task, "cat_rx", 9216, NULL, 4, 1)) {
        ESP_LOGE(TAG, "could not start cat_rx");
        return ESP_FAIL;
    }

    BaseType_t ok = xTaskCreatePinnedToCore(
        // 5120, not 8192: measured peak use 2,696 B (hwm 6,008 B free of an
        // 8,704 B block, 2026-08-28, util/dma_owners #284). Leaves ~2.4 KB
        // spare. ⛔ Stays in INTERNAL RAM on purpose - psram_task.h names cat's
        // link and poll tasks as ones that must not take a PSRAM stack.
        link_task, "cat_link", 5120, NULL, 5, NULL, 1);
    if (ok != pdPASS) return ESP_FAIL;

    ESP_LOGI(TAG, "CAT link task started, waiting for QMX (VID=0x%04X PID=0x%04X)",
             QMX_VID, QMX_PID);
    s_cat_host_up = true;
    return ESP_OK;
}

static void handle_cdc_event(const cdc_acm_host_dev_event_data_t *event, void *user_ctx)
{
    switch (event->type) {
    case CDC_ACM_HOST_ERROR:
        /* Logged and otherwise IGNORED, until 2026-09-07. Caught live on the
         * bench: one of these arrived and CAT RECEIVE NEVER CAME BACK - ID;,
         * VN; and every MM Get went unanswered for the following ten minutes,
         * while the poll heartbeat kept printing "FA/MD/FW cycling" and
         * /api/status kept serving a frozen frequency and mode as though they
         * were live. Audio was unaffected throughout, because UAC is a separate
         * interface, so nothing on either screen suggested a fault.
         *
         * A DISCONNECTED event below runs the whole reconnect path. An error
         * did nothing at all, which is the gap. It is not fixed HERE, though -
         * one transient error is not proof of a dead link, and this callback
         * cannot know. The watchdog in poll_task decides, on the only evidence
         * that settles it: whether bytes are still arriving.
         *
         * 2026-12-06, CAUSE FOUND: stock in_xfer_cb() returned after the
         * error and never polled IN again, so receive was dead by
         * construction. Mark N8MH's radio proved it: 3 queued "Q91" replies
         * arrived at once on reopen. apply_cdc_acm_in_error_rearm.ps1 now
         * re-arms the poll right after this callback returns; the watchdog
         * stays as the backstop for a re-arm that fails or is rate-limited. */
        ESP_LOGE(TAG, "CDC-ACM error: %d - IN poll re-armed by the driver patch, "
                      "watchdog still armed", event->data.error);
        break;
    case CDC_ACM_HOST_DEVICE_DISCONNECTED:
        ESP_LOGW(TAG, "QMX disconnected");
        xEventGroupSetBits(s_evt_group, EVT_DEV_GONE);
        break;
    case CDC_ACM_HOST_SERIAL_STATE:
        break;
    default:
        break;
    }
}

/* Last time ANY byte arrived from the radio. The CAT link is polled at 50 ms,
 * so on a healthy link this is never more than a few tens of ms old - which is
 * what makes a multi-second silence unambiguous rather than a judgement call. */
static volatile int64_t s_last_rx_us = 0;

int64_t cat_last_rx_us(void) { return s_last_rx_us; }

/* ⛔ THE USB TASK MUST NEVER WAIT ON THE DISPLAY - SO THIS ONLY QUEUES BYTES.
 *
 * handle_rx() is the CDC-ACM data callback: it runs on the driver's "USB-CDC"
 * task, PRIORITY 10, core 0. It used to parse and act on every message right
 * here, and process_cat_message() updates the UI - ui_refresh_bandplan_strip()
 * alone waits up to 100 ms for display_lock() on EVERY FA reply, ~7 times a
 * second. While LVGL was busy drawing, the USB-CDC task blocked on the LVGL
 * mutex and PRIORITY INHERITANCE lifted taskLVGL from 4 to 10 - above
 * audio_task (6) and the UAC driver task (5) on the same core. So every heavy
 * redraw starved the isochronous audio pump and the radio's audio was lost at
 * the wire, and the CDC task itself stalled, which is the "TX transfer
 * timeout" once a second.
 *
 * Measured 2026-09-11 on a WSPR page with the spot map open (it redraws
 * ~1,300 line segments plus a great circle per report): 11-13 % of each
 * cycle's audio lost and 0 decodes, against 0.3-0.6 % and 4-8 decodes with it
 * closed. cpu_owners caught taskLVGL at CURRENT priority 10 in every sample -
 * its base is 4 - which is what pointed here. The drawer's "gaps" have the
 * same shape.
 *
 * Now the bytes go into a stream buffer and cat_rx_task does the rest, at
 * priority 4 on core 1: equal to LVGL's base, so waiting for the display there
 * can never raise LVGL above anything. Every CAT wait loop yields with
 * vTaskDelay, so a lower-priority processor still gets the answer in time. */
#define CAT_RX_SB_BYTES 1024
static EXT_RAM_BSS_ATTR uint8_t s_rx_sb_storage[CAT_RX_SB_BYTES + 1];
static StaticStreamBuffer_t     s_rx_sb_struct;
static StreamBufferHandle_t     s_rx_sb;
static volatile uint32_t        s_rx_sb_dropped;

static void cat_rx_queue_init(void)
{
    if (!s_rx_sb)
        s_rx_sb = xStreamBufferCreateStatic(CAT_RX_SB_BYTES, 1, s_rx_sb_storage, &s_rx_sb_struct);
}
static bool cat_rx_queue_ready(void) { return s_rx_sb != NULL; }

static bool handle_rx(const uint8_t *data, size_t data_len, void *user_arg)
{
    if (!data_len) return true;
    s_last_rx_us = esp_timer_get_time();
    rx_tail_note(data, data_len);
    size_t sent = s_rx_sb ? xStreamBufferSend(s_rx_sb, data, data_len, 0) : 0;
    if (sent < data_len) s_rx_sb_dropped += (uint32_t)(data_len - sent);
    return true;
}

static void cat_rx_task(void *arg)
{
    (void)arg;
    uint8_t  chunk[64];
    uint32_t dropped_seen = 0;
    for (;;) {
        size_t n = xStreamBufferReceive(s_rx_sb, chunk, sizeof(chunk), portMAX_DELAY);
        if (s_rx_sb_dropped != dropped_seen) {
            /* Counted, never silent - and the half-assembled message is
             * discarded, because bytes are missing from the middle of it. */
            ESP_LOGW(TAG, "CAT RX queue full - %u byte(s) dropped",
                     (unsigned)(s_rx_sb_dropped - dropped_seen));
            dropped_seen = s_rx_sb_dropped;
            s_rx_len = 0;
        }
        for (size_t i = 0; i < n; i++) {
            char c = (char)chunk[i];
            if (s_rx_len >= CAT_RX_BUFFER_SIZE - 1) {
                ESP_LOGW(TAG, "RX buffer overflow, dropping accumulated data");
                s_rx_len = 0;
            }
            s_rx_buf[s_rx_len++] = c;
            if (c == ';') {
                s_rx_buf[s_rx_len] = '\0';
                diag_log_rx(s_rx_buf, s_rx_len);
                process_cat_message(s_rx_buf, s_rx_len);
                s_rx_len = 0;
            }
        }
    }
}

// Diagnostic RX logging with poll de-duplication. The FA/MD/FW poll responses
// repeat every ~150 ms; logging each verbatim swamps the ring. Log them only
// when the value changes (the per-field "Freq=/Mode=/Passband=" logs already
// mark the real transitions); everything else — MM, VN, ID, ?;, garbles — is
// logged in full since it's infrequent and high-value.
static void diag_log_rx(const char *msg, size_t len)
{
    if (!diag_log_enabled()) return;
    // Dedup routine poll responses (fixed short strings: FA…=14, MD…=4, FW…=7).
    // A response longer than its cache slot is treated as non-routine (e.g. a
    // garble) and always logged.
    static char last_fa[16], last_md[8], last_fw[12], last_tb[52], last_kd[12], last_sw[12];
    char  *slot    = NULL;
    size_t slot_sz = 0;
    // TB is polled several times a second in CW and is EMPTY most of the time.
    // Logging every one put ~2.3 lines/s into the ring for as long as the
    // operator stays in CW - measured at 60 in 26 s on the bench - which buries
    // a diagnostic download and rotates the 256 KB flash log far faster. An
    // empty buffer is not an event; decoded TEXT always is, and is never
    // dropped, because it is the whole point of the feature.
    if (len >= 6 && msg[0] == 'T' && msg[1] == 'B' &&
        msg[3] == '0' && msg[4] == '0') return;   // TBt00; - nothing decoded
    /* TM: the GPS second-tick sync polls TM; every few ms for up to 1.3 s and
     * logged all ~200 replies every 5 minutes (log audit 2026-09-13). The one
     * reading that matters is logged by cat_gps_tick_sync() and time_sync. */
    if (len >= 2 && msg[0] == 'T' && msg[1] == 'M') return;
    /* RG: the read-back is already logged as "RF gain read back: N dB". */
    if (len >= 2 && msg[0] == 'R' && msg[1] == 'G') return;
    if      (len >= 2 && msg[0] == 'F' && msg[1] == 'A') { slot = last_fa; slot_sz = sizeof(last_fa); }
    else if (len >= 2 && msg[0] == 'M' && msg[1] == 'D') { slot = last_md; slot_sz = sizeof(last_md); }
    else if (len >= 2 && msg[0] == 'F' && msg[1] == 'W') { slot = last_fw; slot_sz = sizeof(last_fw); }
    // TB polls at 1 Hz while the CW page is up; the empty "TB000;" response is
    // the steady state and would swamp the ring. Responses WITH decoded text
    // differ each time and are high-value, so the dedup passes them through.
    else if (len >= 2 && msg[0] == 'T' && msg[1] == 'B') { slot = last_tb; slot_sz = sizeof(last_tb); }
    /* KD;SW; is the T129 poll, every ~0.6 s in CW: "KD0;" and a bare "SW;" in
     * receive, ~3.3 lines/s that are not events (measured 2026-11-29: they were
     * most of the lines in a CW session's diag log). Logged on change only,
     * like FA. */
    else if (len >= 2 && msg[0] == 'K' && msg[1] == 'D') { slot = last_kd; slot_sz = sizeof(last_kd); }
    else if (len >= 2 && msg[0] == 'S' && msg[1] == 'W') { slot = last_sw; slot_sz = sizeof(last_sw); }
    if (slot && len < slot_sz) {
        if (strcmp(msg, slot) == 0) return;   // unchanged poll response — skip
        memcpy(slot, msg, len + 1);           // cache new value (len+1 <= slot_sz)
    }
    ESP_LOGI(TAG, "RX<- %s", msg);
}

static void process_cat_message(const char *msg, size_t len)
{
    // TB: decoded CW from the radio's own decoder. First, because it is the
    // only response whose payload is arbitrary text - it can legitimately
    // contain the punctuation the QMX decodes (? . , " ` ( ) + - : @ $ < ! >),
    // so it must not fall through to any parser that pattern-matches on
    // characters. cw_decode_feed() re-validates the whole frame and drops
    // anything malformed rather than letting it into the text.
    if (len >= 6 && msg[0] == 'T' && msg[1] == 'B') {
        /* ⛔ BOTH CONSUMERS, FROM ONE PARSE. This branch used to call only
         * cw_decode_feed() and then return, which made the SECOND TB branch
         * further down - the one feeding cw_screen_feed_decoded() and setting
         * s_cw_tx_remaining - unreachable: its condition is a strict subset of
         * this one. So from the moment cw_decode.c was added the CW page's
         * ticker, cw_qso's callsign capture, the station card, the copilot
         * hints and the ESM ladder all received nothing, while the panadapter
         * line and /api/status kept working - which is exactly how it
         * presented on the bench (operator, 2026-09-11): decoded text in the
         * API, the placeholder still on the CW page.
         *
         * cw_decode_parse_tb() is the portable, fully-validating parser
         * (host-tested in test/cw_decode_harness.c) - so parse ONCE here and
         * hand the payload to both, rather than having two parsers of the same
         * frame that can disagree. */
        char cw_buf[CW_DECODE_MAX_CHUNK + 1];
        int  tx_pending = 0;
        int  cw_n = cw_decode_parse_tb(msg, cw_buf, sizeof(cw_buf), &tx_pending);
        if (cw_n >= 0) {
            s_cw_tx_remaining = tx_pending;
            s_tb_rx_us = esp_timer_get_time();
            /* The type-ahead queue's only clock: the next chunk goes when this
             * reads empty (cw_txq.h). */
            portENTER_CRITICAL(&s_cw_send_mux);
            cw_txq_on_tb(&s_cw_txq, tx_pending, esp_timer_get_time());
            portEXIT_CRITICAL(&s_cw_send_mux);
            cw_decode_feed(msg);                          /* line model + web */
            if (cw_n > 0) cw_screen_feed_decoded(cw_buf, cw_n);  /* CW page */
        } else {
            ESP_LOGW(TAG, "Bad TB response (len=%u)", (unsigned)len);
        }
        return;
    }
    if (len == 14 && msg[0] == 'F' && msg[1] == 'A') {
        uint32_t freq_hz = 0;
        for (size_t i = 2; i < 13; i++) {
            char d = msg[i];
            if (d < '0' || d > '9') {
                ESP_LOGW(TAG, "Bad digit in FA response: '%c'", d);
                return;
            }
            freq_hz = freq_hz * 10 + (d - '0');
        }
        if (freq_hz != s_last_freq_hz) {
            s_last_freq_hz = freq_hz;
            ESP_LOGI(TAG, "Freq = %lu Hz (%lu.%03lu MHz)",
                     (unsigned long)freq_hz,
                     (unsigned long)(freq_hz / 1000000),
                     (unsigned long)((freq_hz / 1000) % 1000));
            ui_update_frequency(freq_hz);
        }
        // ui_update_frequency() above (pan reset, freq label, axis labels)
        // is gated on freq change and must stay that way. But the Band
        // label update nested inside it can be silently dropped on the
        // very first FA response after link-up (UI init / display_lock
        // race) - and since the VFO often doesn't move again, the gated
        // path above never re-fires and "Band: ---" sticks forever.
        // ui_refresh_band_label() is cheap (band_from_freq + label set,
        // no side effects) so call it unconditionally every poll.
        ui_refresh_band_label(freq_hz);
        // Same reason, for the frequency readout itself: a dropped label write
        // is permanent otherwise, because the gated branch above will not fire
        // again for this frequency. Caught with the top bar reading 14.263.000
        // while the radio and the spectrum were both on 14.074 (2026-08-20).
        ui_refresh_freq_label(freq_hz);
        ui_refresh_bandplan_strip(freq_hz);
        return;
    }

    // MD response: "MDn;" — Kenwood mode digit. QMX uses:
    // 1=LSB, 2=USB, 3=CW, 5=AM (1_04+), 6=FSK, 7=CW-R, 8=SWR Tune (1_04+),
    // 9=FSK-R. Digit 4 (FM) never occurs on a QMX but is kept for Kenwood
    // compatibility. See docs/qmx-1_04-cat-comparison.md.
    if (len == 4 && msg[0] == 'M' && msg[1] == 'D') {
        char d = msg[2];
        if (d < '1' || d > '9') {
            ESP_LOGW(TAG, "Bad mode digit in MD response: '%c'", d);
            return;
        }
        static const char *kw_modes[] = {
            "?", "LSB", "USB", "CW", "FM", "AM", "DiGi", "CW-R", "TUNE", "DiGi-R"
        };
        const char *mode_str = kw_modes[d - '0'];
        if (d != s_last_mode_digit) {
            const bool was_cw = (s_last_mode_digit == '3' || s_last_mode_digit == '7');
            const bool is_cw  = (d == '3' || d == '7');
            s_last_mode_digit = d;
            ESP_LOGI(TAG, "Mode = %s (raw %c)", mode_str, d);
            ui_update_mode(mode_str);

            // Leaving CW throws the decoded line away (Gyula HA3HZ, 2026-09-08).
            // The pane hides itself outside CW/CW-R, so nothing was visibly
            // wrong at the time - but the text survived, and coming back to CW
            // minutes later it was still sitting there, reading as freshly
            // decoded. There is no way to tell it from live text: the radio
            // hands over finished characters with no timing, so the pane cannot
            // age them. What it CAN do is not show a line it has no reason to
            // believe in. Fires on the transition only, so a CW session is
            // untouched.
            if (was_cw && !is_cw) {
                cw_decode_clear();
                ESP_LOGI(TAG, "left CW - cleared the decoded line");
            }

            // #214 (Samuel W7STF): coming back INTO SSB with a filter pinned,
            // repaint the width from the pin - nothing else ever will.
            //
            // The poll drops FW; whenever a width is pinned AND the mode is
            // USB/LSB, because reading the filter back makes the QMX revert it.
            // In CW that suppression is off, so the label happily tracks the CW
            // passband. Switch CW -> LSB and the suppression turns straight back
            // on, so the label is frozen at whatever it last showed: he watched
            // a CW signal on 40 m, moved to LSB, and the bandwidth stayed at
            // 50 Hz - a CW width, in an SSB mode.
            //
            // The pin is the right value to show: setting it wrote BOTH
            // MMSSB|Filter RX (committed) and MMSSB|Bandwidth (live) to it, so
            // it IS the radio's SSB filter. Repaint rather than clearing the pin
            // and re-reading - a bare FW; here would make the radio revert the
            // filter, which is the whole reason the pin exists.
            if ((d == '1' || d == '2') && s_ssb_bw_pinned != 0) {
                ui_update_passband_width(s_ssb_bw_pinned);
            }
        }
        return;
    }

    // Phase 5.10G: FW (filter width) response: "FWnnnn;" - 4 digits in Hz.
    // Accept 4..5 digits (len 7 or 8) for safety.
    if ((len == 7 || len == 8) && msg[0] == 'F' && msg[1] == 'W') {
        uint32_t hz = 0;
        for (size_t i = 2; i < len - 1; i++) {
            char d = msg[i];
            if (d < '0' || d > '9') {
                ESP_LOGW(TAG, "Bad digit in FW response: '%c'", d);
                return;
            }
            hz = hz * 10 + (d - '0');
        }
        ui_update_passband_width(hz);
        /* ⛔ ON THE EDGE, NOT ON EVERY FW. This handler runs for every FW
         * response, and the poll task cycles FA/MD/FW continuously - so
         * setting the query here unconditionally asked the radio for its
         * keyer speed every 200 ms forever. MEASURED on the bench the first
         * time it was flashed: a KS; query and a read-back on every poll
         * cycle, filling the log and spending the CAT pipe on a value that
         * changes when the operator turns a knob.
         *
         * Ask once, when the link actually comes up, so the web settings
         * page has a real number the first time it is opened rather than
         * reporting -1 and only showing the speed on a second load. */
        bool was_ready = s_cat_ready;
        s_cat_ready = true;
        if (!was_ready) s_keyer_query_pending = true;
        /* F36: the Tab5 restarted during a send, so the radio is still at the
         * send speed. The idle path below puts the paddle speed back. */
        uint8_t ks_restore = was_ready ? 0 : settings_get_cw_ks_restore();
        if (ks_restore && !s_cw_speed.over) {
            s_cw_speed = (cw_speed_t){ .over = true, .key_wpm = ks_restore - 1 };
            ESP_LOGI(TAG, "Keyer speed: restoring %d WPM after a restart", ks_restore - 1);
        }
        return;
    }
    /* GP response: GPS coordinates + date + time, straight from the receiver
     * rather than from the radio's own clock. That distinction is the whole
     * point - see cat_gps_gp_sync(). Accepted on the prefix and a plausible
     * length only; the fields are picked apart in cat_gps_gp_parse(). */
    if (len >= 16 && len < sizeof(s_gp_resp) && msg[0] == 'G' && msg[1] == 'P') {
        s_gp_resp_us  = esp_timer_get_time();
        s_gp_resp_len = len;
        memcpy(s_gp_resp, msg, len);
        s_gp_resp[len] = '\0';
        return;
    }
    // TB response: "TBtnns...;" - t = KY chars remaining (0-9, 0 = receive
    // mode), nn = decoded-char count, s = that many decoded characters from
    // the QMX's own CW decoder (buffer is emptied by the read). A decoded ';'
    // would split the tokenizer early and land here with a short len - warn
    // and drop rather than feed a truncated fragment (no ';' in the standard
    // CW charset, so this is theoretical).
    /* (The second TB branch that used to live here is gone: it was unreachable
     * behind the one at the top of this function, which returns for every TB
     * response. Its two jobs - s_cw_tx_remaining and cw_screen_feed_decoded()
     * - are done up there now, off the same single parse.) */

    /* ⛔ THE BRANCH'S KS PARSER IS DELETED HERE - MERGE 2026-10-19, and this
     * one was dangerous rather than merely redundant. It returned for every KS
     * reply, so main's parser further down never ran - and main's is the one
     * that accepts 0..999 and reads 0 as straight-key mode (Ralph DL1HR's
     * keyer work). Keeping both would have silently reverted that on this
     * branch while the code for it sat right there, unreachable. Exactly the
     * shadowed-duplicate shape the TB note above records. */

    // TM response: "TMhhmmss;" - 9 chars, real-time-clock time-of-day.
    if (len == 9 && msg[0] == 'T' && msg[1] == 'M') {
        s_tm_resp_us  = esp_timer_get_time();   // stamp arrival for GPS-tick phase lock
        s_tm_resp_len = len;
        memcpy(s_tm_resp, msg, len);
        s_tm_resp[len] = '\0';
        return;
    }
    // MM response: starts with "MM", ends with ";"
    if (len >= 3 && msg[0] == 'M' && msg[1] == 'M') {
        s_mm_resp_len = len;
        memcpy(s_mm_resp, msg, len < sizeof(s_mm_resp) ? len : sizeof(s_mm_resp) - 1);
        s_mm_resp[len < sizeof(s_mm_resp) ? len : sizeof(s_mm_resp) - 1] = '\0';
        /* Max. PA voltage read-back (#290). A Get answers with the bare
         * value, e.g. MM11.5; - the same shape the GPS-source probe
         * documents. Parsed into tenths so the guard restores EXACTLY what
         * was there rather than assuming the 11.5 V factory default: an
         * operator who has already turned their PA down must never be turned
         * back UP by us. */
        if (s_pa_awaiting_reply) {
            s_pa_awaiting_reply = false;
            const char *v = s_mm_resp + 2;
            if (*v >= '0' && *v <= '9') {
                int whole = atoi(v);
                int tenth = 0;
                const char *dot = strchr(v, '.');
                if (dot && dot[1] >= '0' && dot[1] <= '9') tenth = dot[1] - '0';
                int x10 = whole * 10 + tenth;
                /* Sanity: the QMX PA runs single-digit to mid-teens volts.
                 * Anything else is a different MM reply landing here. */
                if (x10 > 0 && x10 <= 200) {
                    s_pa_voltage_x10 = (int16_t)x10;
                    ESP_LOGI(TAG, "Max. PA voltage read back: %d.%d V",
                             x10 / 10, x10 % 10);
                }
            }
        }
        return;
    }
    // PC response: "PCnn;" - power output in tenths of a watt, queried via
    // cat_query_power_swr() during FT8 TX (radio must be keyed for a valid
    // reading).
    if (len >= 3 && msg[0] == 'P' && msg[1] == 'C') {
        s_pc_resp_len = len < sizeof(s_pc_resp) ? len : sizeof(s_pc_resp) - 1;
        memcpy(s_pc_resp, msg, s_pc_resp_len);
        s_pc_resp[s_pc_resp_len] = '\0';
        return;
    }
    // SW response: "SWnnn;" - SWR in hundredths, or bare "SW;" if the radio
    // is in Receive mode (no valid reading). Queried via cat_query_power_swr().
    if (len >= 3 && msg[0] == 'S' && msg[1] == 'W') {
        s_sw_resp_len = len < sizeof(s_sw_resp) ? len : sizeof(s_sw_resp) - 1;
        memcpy(s_sw_resp, msg, s_sw_resp_len);
        s_sw_resp[s_sw_resp_len] = '\0';
        tx_sense_note('S', len > 3);    // T129: a value only while transmitting
        return;
    }
    // KD response: "KD0;" key up, "KD1;" key down. CW only - DiGi answers ?;.
    // Only ever sent as the READ "KD;" (T129 poll); this firmware never sets it.
    if (len == 4 && msg[0] == 'K' && msg[1] == 'D' && (msg[2] == '0' || msg[2] == '1')) {
        tx_sense_note('K', msg[2] == '1');
        return;
    }
    // QMX returns "?;" for unsupported commands; we just log once.
    if (len == 2 && msg[0] == '?' && msg[1] == ';') {
        static bool warned = false;
        if (!warned) {
            ESP_LOGW(TAG, "QMX returned ?; (one or more poll commands unsupported)");
            warned = true;
        }
        return;
    }
    // AG response: "AG0nnn;" (Kenwood TS-480 form; the QMX also answers a bare
    // "AG;" with the same). Value is in 0.25 dB steps, so the dB figure the
    // radio puts on its own LCD is this / 4.
    if (len >= 4 && msg[0] == 'A' && msg[1] == 'G') {
        const char *p = msg + 2;
        if (*p == '0') p++;          // skip the receiver digit when present
        int v = atoi(p);
        if (v >= 0 && v <= CAT_AF_GAIN_MAX) {
            s_af_gain = v;
            ESP_LOGI(TAG, "AF gain read back: %d (%.2f dB)", v, v * 0.25);
        }
        return;
    }
    /* KS response: "KSnnn;" - keyer speed in WPM. The radio is the authority
     * on what it accepted, so this is what every surface displays, not the
     * number that was sent. 0 is straight-key mode and is a legal answer. */
    if (len >= 3 && msg[0] == 'K' && msg[1] == 'S') {
        int v = atoi(msg + 2);
        if (v >= 0 && v <= 999) {
            s_keyer_wpm = v;
            if (v == 0) ESP_LOGI(TAG, "Keyer speed read back: 0 (straight key)");
            else        ESP_LOGI(TAG, "Keyer speed read back: %d WPM", v);
        }
        return;
    }
    // SP response: "SPn;" - split state, 0 = simplex, 1 = split. Read back after
    // we engage split for the CW TX offset, because a successful CDC write only
    // proves the bytes reached the radio (the lesson Q9/IQ mode taught us the
    // hard way). Getting this wrong is silent and costly: we would believe we
    // are transmitting 500 Hz up while actually sitting on top of the DX.
    if (len >= 3 && msg[0] == 'S' && msg[1] == 'P') {
        s_split_readback = (msg[2] == '1') ? 1 : 0;
        return;
    }
    // FR response: "FRn;" - which VFO the radio RECEIVES on. 0 = A, 1 = B,
    // 2 = Split (the QMX's own three-state VFO Mode, per its CAT manual: "0, 1, 2
    // correspond to VFO A, VFO B or Split respectively"). Parsed because we can
    // only tell the operator their radio was on the wrong one if we know what it
    // was. Deliberately NOT confused with FA: that test is msg[1] == 'A'.
    if (len >= 3 && msg[0] == 'F' && msg[1] == 'R' && msg[2] >= '0' && msg[2] <= '2') {
        s_rx_vfo_mode = msg[2] - '0';
        return;
    }
    // RG response: "RGnnn;" - RF gain in dB (manual's own example: "RG; returns
    // RG063 for 63dB"). Note this is a plain dB number, NOT the 0.25 dB steps AG
    // uses - the two commands look alike and are not.
    if (len >= 4 && msg[0] == 'R' && msg[1] == 'G') {
        int v = atoi(msg + 2);
        if (v >= 0 && v <= CAT_RF_GAIN_DB_MAX) {
            s_rf_gain = v;
            ESP_LOGI(TAG, "RF gain read back: %d dB", v);
        }
        return;
    }
    // VN response: "VN<version>;" — QMX/QDX firmware version string, e.g.
    // "VN1_03_002QMX;". Store the part between "VN" and the trailing ";".
    if (len >= 4 && msg[0] == 'V' && msg[1] == 'N') {
        size_t vlen = len - 3;  // drop "VN" prefix and ";" suffix
        if (vlen >= sizeof(s_qmx_fw)) vlen = sizeof(s_qmx_fw) - 1;
        memcpy(s_qmx_fw, msg + 2, vlen);
        s_qmx_fw[vlen] = '\0';
        s_vn_answers++;
        ESP_LOGI(TAG, "QMX firmware: %s", s_qmx_fw);
        // Re-evaluate 1_04+-gated drawer sections (AM mode, Tune button) now
        // that the version is known - the drawer may already have been built
        // (lazy, first-open) before VN; answered.
        ui_notify_qmx_fw_known();
        return;
    }
    /* UI response: "UI<24 hex>;" - the processor's unique id, i.e. which radio
     * is on the other end of the cable. Handing it to settings is what makes
     * the power calibration per-RADIO instead of per-band-name; see
     * settings_radio_identity_changed(). Only 1_04_003 and later answer at
     * all, and an unrecognisable answer is left as "unknown" rather than
     * stored - a WRONG identity would swap a calibration for no reason. */
    if (len >= 4 && msg[0] == 'U' && msg[1] == 'I' && msg[2] != ';') {
        size_t ulen = len - 3;
        if (ulen >= sizeof(s_qmx_uid)) ulen = sizeof(s_qmx_uid) - 1;
        memcpy(s_qmx_uid, msg + 2, ulen);
        s_qmx_uid[ulen] = '\0';
        bool hex = ulen >= 16;
        for (size_t i = 0; i < ulen && hex; i++)
            if (!isxdigit((unsigned char)s_qmx_uid[i])) hex = false;
        if (!hex) {
            ESP_LOGW(TAG, "QMX unique id not recognised ('%s') - ignoring", s_qmx_uid);
            s_qmx_uid[0] = '\0';
        } else {
            ESP_LOGI(TAG, "QMX unique id: %s", s_qmx_uid);
            settings_radio_identity_changed(s_qmx_uid);
        }
        return;
    }
    // Q9 response: "Q9n;" — IQ mode state, queried at link-up to confirm the
    // Q9 1; enable command was actually accepted (the CDC write succeeding
    // only proves the bytes reached the radio, not that it parsed them — see
    // memory project_q9_iq_mode_verification).
    if (len >= 3 && msg[0] == 'Q' && msg[1] == '9') {
        s_q9_resp_len = len < sizeof(s_q9_resp) ? len : sizeof(s_q9_resp) - 1;
        memcpy(s_q9_resp, msg, s_q9_resp_len);
        s_q9_resp[s_q9_resp_len] = '\0';
        return;
    }
    // Q3 response: "Q3n;" — VOX enable state, queried at link-up to confirm
    // VOX was disabled for the session (same write-echo caveat as Q9 above).
    if (len >= 3 && msg[0] == 'Q' && msg[1] == '3') {
        s_q3_resp_len = len < sizeof(s_q3_resp) ? len : sizeof(s_q3_resp) - 1;
        memcpy(s_q3_resp, msg, s_q3_resp_len);
        s_q3_resp[s_q3_resp_len] = '\0';
        return;
    }
    if (len == 6 && msg[0] == 'I' && msg[1] == 'D') {
        ESP_LOGI(TAG, "Radio ID: %s", msg);
        return;
    }
}

// Does this radio expose more than one CDC interface?
//
// The QMX can be configured for THREE virtual COM ports (firmware 1_02_000+, a
// System config parameter), expressly so a terminal session can run at the same
// time as CAT. If a second interface is there, the Tab5's terminal can own it
// outright and never touch the CAT pipe - which removes the entire risk of
// leaving the radio in terminal mode with CAT dead.
//
// Read-only and safe: it opens an interface, says whether that worked, and
// closes it again. Nothing is written to the radio, so a device with only one
// interface simply reports a failure and is otherwise untouched.
int cat_probe_extra_cdc_ports(void)
{
    if (!s_cdc_dev) {
        ESP_LOGW(TAG, "port probe: no QMX open, nothing to probe");
        return -1;
    }
    const cdc_acm_host_device_config_t cfg = {
        .connection_timeout_ms = 1000,
        .out_buffer_size = 64,
        .in_buffer_size  = 64,
        .event_cb = NULL,
        .data_cb  = NULL,
        .user_arg = NULL,
    };
    // ⚠ SCAN THE WHOLE RANGE, and do NOT stop at the first gap. The QMX's CDC
    // functions are NOT contiguous: measured on Windows against a QMX with
    // "USB serial ports" set to 2 (VID_0483 PID_A34C), the interfaces are
    //
    //     MI_00  CDC #1  (COM10)      <- interfaces 0-1
    //     MI_02  QMX Transceiver      <- the audio function, 2-4
    //     MI_05  CDC #2  (COM4)       <- the second serial port starts at 5
    //
    // An earlier version of this probe tried 1 and 2 and broke out on the first
    // failure, so it never reached 5 and reported "1 port" for a radio that was
    // presenting two the whole time. The audio function sits between them; that
    // is the gap.
    int found = 1;   // interface 0 is the one we are already using
    for (int idx = 1; idx <= 7; idx++) {
        cdc_acm_dev_hdl_t h = NULL;
        esp_err_t e = cdc_acm_host_open(QMX_VID, QMX_PID, idx, &cfg, &h);
        if (e == ESP_OK && h) {
            found++;
            ESP_LOGW(TAG, "port probe: CDC interface %d EXISTS - a terminal could own it", idx);
            cdc_acm_host_close(h);
        } else {
            ESP_LOGI(TAG, "port probe: interface %d not a CDC port (0x%x)", idx, e);
        }
    }
    // NB `found` counts openable INTERFACES, not ports. A CDC-ACM function is two
    // interfaces (control + data), so a two-port radio reports 5 and 6 here and
    // the honest reading is "the second port's function starts at 5" - which is
    // what Windows shows as MI_05. Do not quote this number as a port count.
    ESP_LOGW(TAG, "port probe: %d openable CDC interface(s); second port function starts at 5",
             found);
    return found;
}

// ---- Terminal probe (#147) -------------------------------------------------
// Open the QMX's SECOND serial port, press Enter, and capture what it sends back.
//
// The whole point of using port 2 is that CAT on port 1 is never touched, so
// this cannot take the panadapter down even if the session is left open. That is
// also what makes the QMX manual's warning survivable: "do not simply close the
// terminal emulator window ... it will not accept CAT commands" applies to the
// port hosting the session, and CAT lives on the other one.
//
// What we are trying to learn: is the stream ANSI/VT100 escape sequences, or
// plain re-sent lines? That decides whether the Tab5 needs a small VT100 parser
// or can simply paint rows.
#define TERMPROBE_CAP 1024
static EXT_RAM_BSS_ATTR uint8_t  s_termprobe_buf[TERMPROBE_CAP];
static volatile int s_termprobe_len;

static bool termprobe_rx(const uint8_t *data, size_t len, void *arg)
{
    (void)arg;
    for (size_t i = 0; i < len && s_termprobe_len < TERMPROBE_CAP; i++)
        s_termprobe_buf[s_termprobe_len++] = data[i];
    return true;   // buffer consumed
}

int cat_probe_terminal(void)
{
    const cdc_acm_host_device_config_t cfg = {
        .connection_timeout_ms = 1000,
        .out_buffer_size = 64,
        .in_buffer_size  = 512,
        .event_cb = NULL,
        .data_cb  = termprobe_rx,
        .user_arg = NULL,
    };
    cdc_acm_dev_hdl_t h = NULL;
    esp_err_t e = cdc_acm_host_open(QMX_VID, QMX_PID, 5, &cfg, &h);
    if (e != ESP_OK || !h) {
        ESP_LOGE(TAG, "terminal probe: cannot open interface 5 (0x%x)", e);
        return -1;
    }
    const cdc_acm_line_coding_t lc = {
        .dwDTERate = CAT_BAUD_RATE, .bCharFormat = 0, .bParityType = 0, .bDataBits = 8,
    };
    cdc_acm_host_line_coding_set(h, &lc);
    cdc_acm_host_set_control_line_state(h, true, true);

    s_termprobe_len = 0;
    ESP_LOGW(TAG, "terminal probe: sending CR to port 2");
    const uint8_t cr = '\r';
    /* ⛔ NOT cat_tx(): `h` is a SEPARATE handle this function opened on the
     * QMX's port 2, and cat_tx() writes to the CAT port. Routing it would send
     * the probe down the wrong interface. */
    cdc_acm_host_data_tx_blocking(h, &cr, 1, 200);
    vTaskDelay(pdMS_TO_TICKS(1500));

    int n = s_termprobe_len;
    ESP_LOGW(TAG, "terminal probe: %d byte(s) received", n);
    // Hex + printable, 32 per line. ESC (0x1b) is the byte that answers the
    // question, so it must be visible as hex rather than swallowed by the log.
    for (int off = 0; off < n; off += 32) {
        char hex[32 * 3 + 1], txt[33];
        int m = (n - off > 32) ? 32 : n - off;
        for (int i = 0; i < m; i++) {
            snprintf(&hex[i * 3], 4, "%02x ", s_termprobe_buf[off + i]);
            uint8_t c = s_termprobe_buf[off + i];
            txt[i] = (c >= 32 && c < 127) ? (char)c : '.';
        }
        txt[m] = '\0';
        ESP_LOGW(TAG, "  %04d  %s |%s|", off, hex, txt);
    }
    // Leave the session as we found it: Ctrl-Q backs out of any nested app.
    const uint8_t ctrl_q = 0x11;
    cdc_acm_host_data_tx_blocking(h, &ctrl_q, 1, 200);   /* ⛔ port 2, as above */
    vTaskDelay(pdMS_TO_TICKS(200));
    cdc_acm_host_close(h);
    return n;
}

static esp_err_t try_open_qmx(void)
{
    const cdc_acm_host_device_config_t cfg = {
        .connection_timeout_ms = 1000,
        .out_buffer_size = 256,
        .in_buffer_size = 256,
        .event_cb = handle_cdc_event,
        .data_cb = handle_rx,
        .user_arg = NULL,
    };

    esp_err_t err = cdc_acm_host_open(QMX_VID, QMX_PID, 0, &cfg, &s_cdc_dev);
    if (err != ESP_OK) return err;

    ESP_LOGI(TAG, "QMX CDC opened");

    const cdc_acm_line_coding_t lc = {
        .dwDTERate = CAT_BAUD_RATE,
        .bCharFormat = 0,
        .bParityType = 0,
        .bDataBits = 8,
    };
    err = cdc_acm_host_line_coding_set(s_cdc_dev, &lc);
    if (err != ESP_OK) {
        /* CLOSE what we opened. Until 2026-12-06 this returned with the device
         * still open: link_task retried every 2 s, every retry found the leaked
         * entry in the driver's device list and failed "Could not claim
         * interface", and when the radio was finally unplugged or powered off
         * that entry still held the freed USB device handle - the next open
         * walked the list and crashed (Load access fault in usbh_dev_get_info,
         * cdc_acm_host.c:329, task cat_link). Seen on another radio 2026-12-06: its USB
         * hung at a WSPR key-down, the reopen got this far, and pulling the
         * radio's power then rebooted the Tab5. Same code path for a QMX. */
        ESP_LOGE(TAG, "line_coding_set failed: 0x%x - closing the half-open port", err);
        cdc_acm_dev_hdl_t dev = s_cdc_dev;
        s_cdc_dev = NULL;
        cdc_acm_host_close(dev);
        return err;
    }

    cdc_acm_host_set_control_line_state(s_cdc_dev, true, true);
    ESP_LOGI(TAG, "QMX configured: %d baud, 8N1", CAT_BAUD_RATE);

    cat_tx("ID;", 3, 500);

    // Phase 3.1 — dump audio descriptors ONCE per session
    if (!s_audio_dumped) {
        ESP_LOGI(TAG, "=== Dumping QMX descriptors ===");
        cdc_acm_host_desc_print(s_cdc_dev);
        ESP_LOGI(TAG, "=== End descriptor dump ===");
        s_audio_dumped = true;
    }

    return ESP_OK;
}

// ---- CW transmit offset (Roy KI0ER, 2026-08-07) ----------------------------
//
// "It would be quite a luxury to add a menu option to Not Zero-Beat CW Reply
// ... such that whatever frequency I tune to via the Panadapter for RX, my
// effective TX frequency will add that predefined offset." The point is QRP
// courtesy and audibility: everyone answering a CW CQ zero-beat arrives as one
// mud-pit, and a station slightly off stands out.
//
// "SLIGHTLY" IS THE WHOLE POINT, and the figure in this comment used to be
// 400-600 Hz, which was wrong twice over. Roy KI0ER retracted his own original
// number ("I forgot to divide by 2") and Michael KZ4LY explained why it cannot be
// right: you are trying to land INSIDE the other station's filter, and most CW
// operators run 500 Hz or narrower - 200 Hz is not unusual - with the passband
// least usable at its edges, exactly where a QRP signal has least energy to
// spare. Around 100 Hz or less is what actually works; Roy uses +60 on his own
// rig. The slider stops at CW_TX_OFFSET_MAX_HZ (300) for that reason.
//
// The QMX has no XIT (its own CAT manual: "XIT status: always 0 because QMX has
// no XIT"), so this is done with SPLIT: receive on VFO A, transmit on VFO B,
// with B held at A + offset. FB/FR/FT/SP all exist in 1_03 as well as 1_04, so
// no firmware gate is needed.
//
// Maintained here, in the poll task, rather than bolted onto cat_set_frequency:
//   - the poll task owns the CDC pipe, and this needs two more writes;
//   - it therefore follows EVERY way the frequency can move - a tap on the
//     panadapter, a spot click, a memory recall, a band change, the web UI, and
//     the radio's own tuning knob - which is exactly Roy's "I can change
//     frequency to another station, and not touch anything else, and the offset
//     will follow".
//
// Rules that matter more than the mechanism:
//   - CW only. Any other mode stands it down: an offset transmit in SSB or a
//     digital mode would be a mistake, not a courtesy.
//   - We only ever clear split if WE set it. An operator running their own
//     split has not asked us to interfere with it.
//   - Re-asserted whenever the base frequency moves, and every 30 s regardless,
//     so a radio that dropped split on its own (band change, menu visit) is
//     brought back into line rather than transmitting on top of the DX.
//
// ⚠ We read `SP;` back but deliberately NEVER send `FB;`. The vendor CAT manual
// documents the FB *Get* as answering with an **FA**-prefixed string ("FB;"
// returns "FA00007016000;"). Whether that is a manual typo or the radio's real
// behaviour, querying it is a trap: our FA handler would take VFO B's value as
// the dial frequency, and since VFO B is computed FROM the dial, the offset
// would compound on every cycle and walk the radio up the band. One read-back
// command is worth having; that one is not.
#define CW_SPLIT_REFRESH_US  30000000LL
// s_split_engaged is declared up with the other CAT state, because
// cat_request_rit_hz() needs it and sits earlier in this file.
static uint32_t s_split_base_hz = 0;       // the RX frequency B was computed from
static int64_t  s_split_last_us = 0;
static bool     s_split_warned = false;    // one warning per failed engage, not per poll
static bool     s_split_verify_pending = false;  // awaiting the SP; answer after a clear

// How often to re-read the radio's CW offset while we are in CW. A human turning
// a menu knob is slow, so this is deliberately lazy - it costs one MM query and a
// short bounded wait, and only in CW.
#define CW_OFFSET_REFRESH_US  (5LL * 1000 * 1000)
static int64_t s_cw_off_last_us = 0;

// Re-read the QMX's CW offset so the display stops trusting a value that may be
// hours stale.
//
// It used to be read in exactly ONE place - the one-time link-up sequence in
// link_task - and never again. So the moment the operator changed CW offset or
// CW centre on the radio (front panel or terminal), our compensation froze at
// whatever it happened to be when the link came up, for the rest of the session.
// Reported by Roy KI0ER (#165): the dial agreed with the radio but the waterfall
// did not, and tapping a CW signal tuned him ~30 Hz off, so he transmitted off
// frequency as if XIT were on. His errors were non-linear in the value he had
// asked for, which is what a stale CONSTANT looks like - not a scale error.
//
// Measured on the bench before writing this (QMX 1_04_004, Auto-offset/tone=YES,
// passband 300): setting CW centre to 650 dragged BOTH CW offset and Sidetone
// freq. to 650, and restoring 700 took all three back - so `CW offset` is the
// right item to read and it tracks the centre. Four consecutive reads returned
// the same value with the passband untouched, i.e. reading is stable and has no
// FW;-style re-assert side effect, which is what makes polling it safe at all.
//
// Returns true if it used the pipe this cycle.
/* Which CW filter widths the radio itself offers, as a bitmask over
 * CW_FILTER_WIDTHS. 0 means "not known, or the radio says none" - see below.
 *
 * Uwe DL8UG: the Tab5 lists all eight widths in CW while his QMX has only a few
 * enabled, and he "keeps mis-tapping them with my fat fingers". He configures
 * the set once, in CW > Choose filters, and asked us to read it on first
 * connect.
 *
 * ⭐ VERIFIED ON HARDWARE 2026-09-07, including the case that matters. The rows
 * are a Mask menu (type 7, list type 6 = DISABLED/ENABLED) and are read one at a
 * time by INDEX:
 *
 *     MMCW|Choose filters|0;   ->   MMENABLED;  /  MMDISABLED;
 *
 * ⛔ By index and never by name: the row names ARE the numbers, so
 * "MMCW|Choose filters|50;" is parsed as a path index and returns ?; - the CAT
 * manual states this explicitly. Index order is 50 100 150 200 250 300 400 500,
 * confirmed by discovery (MMCW|Choose filters|N?; -> MM7|6|<width>;) and then by
 * disabling exactly 50 and 400 on the radio and reading back exactly those two.
 *
 * ⛔⛔ AND THE ALL-ZERO CASE IS REAL, NOT DEFENSIVE. On this bench, before the
 * menu had ever been opened, all eight read DISABLED while the radio was quite
 * happily running a 200 Hz filter - the mask appears not to be written until
 * something visits that menu. Hiding the disabled ones there would leave the
 * operator with NO CW bandwidth at all. So zero means "show everything", which
 * is also exactly right for older firmware, a radio that does not answer, and a
 * link that dies mid-read. */
static const uint16_t s_cw_filter_width[CW_FILTER_COUNT] = {
    50, 100, 150, 200, 250, 300, 400, 500
};
uint16_t cat_cw_filter_width(int idx)
{
    if (idx < 0 || idx >= CW_FILTER_COUNT) return 0;
    return s_cw_filter_width[idx];
}

static uint8_t s_cw_filter_mask = 0;

uint8_t cat_cw_filter_mask(void) { return s_cw_filter_mask; }

/* Read all eight rows. Called once from link_task, deliberately not polled:
 * Uwe asked for "the first initial connect", it is eight round trips, and the
 * CAT link is the one thing on this board that must not be given extra work.
 * Changing the set on the radio therefore needs a reconnect to be picked up,
 * which is the same bargain the radio's own menus make. */
static void cw_filters_read(void)
{
    uint8_t mask = 0;
    for (int i = 0; i < CW_FILTER_COUNT; i++) {
        char q[40];
        int  n = snprintf(q, sizeof(q), "MMCW|Choose filters|%d;", i);
        s_mm_resp_len = 0;
        if (n <= 0 || cat_tx(q, (size_t)n, 200) != ESP_OK) {
            ESP_LOGW(TAG, "CW filters: write failed at index %d - offering all widths", i);
            s_cw_filter_mask = 0;
            return;
        }
        for (int wi = 0; wi < 20 && s_mm_resp_len == 0; wi++) vTaskDelay(pdMS_TO_TICKS(10));
        if (s_mm_resp_len < 3 || strncmp(s_mm_resp, "MM", 2) != 0) {
            /* No answer, or ?; - older firmware, or a radio that does not have
             * this menu. Not an error worth alarming about: fall back. */
            ESP_LOGI(TAG, "CW filters: no answer at index %d - offering all widths", i);
            s_cw_filter_mask = 0;
            return;
        }
        if (strncmp(s_mm_resp + 2, "ENABLED", 7) == 0) mask |= (uint8_t)(1u << i);
    }

    if (mask == 0) {
        ESP_LOGI(TAG, "CW filters: the radio reports none enabled - offering all widths "
                      "(its CW > Choose filters menu has probably never been opened)");
    } else {
        char list[64] = "";
        size_t o = 0;
        for (int i = 0; i < CW_FILTER_COUNT; i++)
            if (mask & (1u << i))
                o += (size_t)snprintf(list + o, sizeof(list) - o, "%s%u",
                                      o ? " " : "", (unsigned)cat_cw_filter_width(i));
        ESP_LOGI(TAG, "CW filters enabled on the radio: %s Hz (mask 0x%02X)", list, mask);
    }
    s_cw_filter_mask = mask;
}

/* ---- T139: read the sidetone pair off the radio ---------------------------
 *
 * One MM read each, both clean (only MM *writes* spray a menu redraw back at
 * us). Called from the same places as cw_filters_read() plus on demand when a
 * surface opens, because unlike the filter mask these two are things the
 * operator may change on the radio's own CW menu mid-session.
 *
 * Paths are the operation manual's own spelling, CW menu: "Sidetone volume"
 * and "Sidetone abs/rel". By NAME and not by index: the manual recommends it,
 * and unlike "Choose filters" these row names are words, so there is no
 * name-looks-like-an-index trap here (#350). */
#define MM_SIDETONE_VOL  "MMCW|Sidetone volume"
#define MM_SIDETONE_ABS  "MMCW|Sidetone abs/rel"

/* Wait for an MM answer to land in s_mm_resp. Returns false on silence or on a
 * bare "?;" refusal. Callers clear s_mm_resp_len before transmitting. */
static bool mm_answer_wait(int tenths)
{
    for (int i = 0; i < tenths && s_mm_resp_len == 0; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (s_mm_resp_len < 3 || strncmp(s_mm_resp, "MM", 2) != 0) return false;
    if (strncmp(s_mm_resp, "MM?", 3) == 0) return false;
    return true;
}

/* Discovery: ask the radio what KIND of parameter the sidetone volume is, and
 * derive the slider's top from that instead of hard-coding one.
 *
 * MMCW|Sidetone volume?;  ->  MM<type>|<len>|Sidetone volume;
 *
 * type 4 is Byte, which the CAT manual defines as 0-255. type 3 is Number with
 * <len> giving the character length of the value field, so len 2 means 0-99.
 * Anything else is not a number and we must not offer a slider for it. */
static void sidetone_discover(void)
{
    s_mm_resp_len = 0;
    const char *q = MM_SIDETONE_VOL "?;";
    if (cat_tx(q, strlen(q), 200) != ESP_OK || !mm_answer_wait(30)) {
        /* Older firmware, or a radio that does not have this menu item. Not
         * worth alarming about - the surfaces simply do not offer the control,
         * which is the honest outcome. */
        ESP_LOGI(TAG, "sidetone: no discovery answer - the monitor-level control "
                      "will not be offered");
        s_sidetone_vol_max = 0;
        return;
    }
    /* "MM4|0|Sidetone volume;" - type, then the length field, then the name. */
    int type = atoi(s_mm_resp + 2);
    const char *bar = strchr(s_mm_resp + 2, '|');
    int len = bar ? atoi(bar + 1) : 0;

    uint16_t top = 0;
    if (type == 4) {
        top = 255;                       /* Byte, per the CAT manual */
    } else if (type == 3 && len >= 1 && len <= 3) {
        top = 1;
        for (int i = 0; i < len; i++) top = (uint16_t)(top * 10);
        top = (uint16_t)(top - 1);       /* len 2 -> 99 */
    } else {
        ESP_LOGW(TAG, "sidetone: discovery says type %d len %d ('%s') - not a "
                      "number this can offer a slider for", type, len, s_mm_resp);
        s_sidetone_vol_max = 0;
        return;
    }
    s_sidetone_vol_max = top;
    ESP_LOGI(TAG, "sidetone: volume is MM type %d, range 0-%u (from the radio, "
                  "not assumed)", type, (unsigned)top);
}

/* Read both current values. Leaves a getter at -1 if the radio did not answer,
 * which the surfaces show as "reading..." rather than inventing a number. */
static void sidetone_read(void)
{
    s_mm_resp_len = 0;
    const char *qv = MM_SIDETONE_VOL ";";
    if (cat_tx(qv, strlen(qv), 200) == ESP_OK && mm_answer_wait(30)) {
        int v = atoi(s_mm_resp + 2);
        if (v >= 0 && (s_sidetone_vol_max == 0 || v <= (int)s_sidetone_vol_max))
            s_sidetone_vol = v;
    }
    vTaskDelay(pdMS_TO_TICKS(40));

    s_mm_resp_len = 0;
    const char *qa = MM_SIDETONE_ABS ";";
    if (cat_tx(qa, strlen(qa), 200) == ESP_OK && mm_answer_wait(30)) {
        /* The radio answers with the list VALUE, and the CAT manual's own
         * example shows it upper-cased ("MMIAMBIC A;") where the menu prints
         * mixed case - so match on the first letter, case-insensitively,
         * rather than on an exact spelling we have not measured. */
        char c = s_mm_resp[2];
        if (c == 'A' || c == 'a')      s_sidetone_abs = 1;
        else if (c == 'R' || c == 'r') s_sidetone_abs = 0;
        else ESP_LOGW(TAG, "sidetone: abs/rel answered '%s', which is neither", s_mm_resp);
    }
}

/* Defined further down, beside the link-up sequence that also uses it -
 * needed here too, by qsk_apply_pending() below. */
static bool iq_mode_handshake(int max_attempts);

#define MM_QSK_MODE  "MMCW|CW Keyer|Semi QSK"
#define MM_QSK_DELAY "MMCW|CW Keyer|Custom Semi QSK"

/* T144: read both halves. The mode answer is a full word ("OFF", "Auto",
 * "Custom dits"...), unlike sidetone abs/rel's single-letter match - matched
 * against the known list exactly, case-sensitively, since that is what the
 * radio was measured to answer with and an unrecognised reply is worth
 * seeing rather than silently coercing to the nearest guess. */
static void qsk_read(void)
{
    s_mm_resp_len = 0;
    const char *qm = MM_QSK_MODE ";";
    if (cat_tx(qm, strlen(qm), 200) == ESP_OK && mm_answer_wait(30)) {
        /* s_mm_resp keeps the terminator: the radio's answer arrives as
         * "MMOFF;", so compare only up to the ';'. A plain strcmp() against
         * "OFF" never matched, from T144 (155f97d6, v1.24.2) until a CAT log
         * showed "answered 'OFF;'" - the mode read back as
         * "(unknown)" and every write reported "only PARTLY applied". */
        const char *v = s_mm_resp + 2;
        size_t vlen = strcspn(v, ";");
        bool matched = false;
        for (int i = 0; i < CW_QSK_MODE_COUNT; i++) {
            if (strlen(s_qsk_modes[i]) == vlen && strncmp(v, s_qsk_modes[i], vlen) == 0) {
                v = s_qsk_modes[i];
                strncpy(s_qsk_mode, v, sizeof(s_qsk_mode) - 1);
                s_qsk_mode[sizeof(s_qsk_mode) - 1] = '\0';
                matched = true;
                break;
            }
        }
        if (!matched) ESP_LOGW(TAG, "Semi QSK answered '%s', not one of the known modes", v);
    }
    vTaskDelay(pdMS_TO_TICKS(40));

    s_mm_resp_len = 0;
    const char *qd = MM_QSK_DELAY ";";
    if (cat_tx(qd, strlen(qd), 200) == ESP_OK && mm_answer_wait(30)) {
        int v = atoi(s_mm_resp + 2);
        if (v >= 0 && v <= 999) s_qsk_delay = v;
    }
}

/* T144 drain, on the poll task - same shape as sidetone_apply_pending():
 * both halves in one pass, one MU; reload, then read back and say whether
 * it actually landed. Returns true if it used the pipe this cycle. */
static bool qsk_apply_pending(void)
{
    char mode_rq[sizeof(s_pending_qsk_mode)];
    strncpy(mode_rq, s_pending_qsk_mode, sizeof(mode_rq) - 1);
    mode_rq[sizeof(mode_rq) - 1] = '\0';
    int delay_rq = s_pending_qsk_delay;
    if (!mode_rq[0] && delay_rq < 0) return false;
    s_pending_qsk_mode[0] = '\0';   /* claim both before the slow part */
    s_pending_qsk_delay   = -1;

    char cmd[56];
    if (mode_rq[0]) {
        int n = snprintf(cmd, sizeof(cmd), MM_QSK_MODE "=%s;", mode_rq);
        if (n > 0) cat_tx(cmd, (size_t)n, 200);
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    if (delay_rq >= 0) {
        int n = snprintf(cmd, sizeof(cmd), MM_QSK_DELAY "=%d;", delay_rq);
        if (n > 0) cat_tx(cmd, (size_t)n, 200);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    /* Measured NOT strictly needed for Semi QSK on bench1 (readback matched
     * with no MU; sent) - sent anyway rather than betting every unit's "MM
     * Effect" setting stays Instant, which is exactly the assumption that
     * cost a session on the PA-voltage guard (see its own comment above). */
    cat_tx("MU;", 3, 200);
    vTaskDelay(pdMS_TO_TICKS(250));
    iq_mode_handshake(4);

    qsk_read();

    bool mode_ok  = !mode_rq[0] || strcmp(s_qsk_mode, mode_rq) == 0;
    bool delay_ok = delay_rq < 0 || s_qsk_delay == delay_rq;
    if (mode_ok && delay_ok) {
        ESP_LOGI(TAG, "Semi QSK: radio now reports %s, delay %d ms",
                 s_qsk_mode[0] ? s_qsk_mode : "(unknown)", s_qsk_delay);
    } else {
        ESP_LOGW(TAG, "Semi QSK: only PARTLY applied - asked %s / %d ms, radio "
                      "reports %s / %d ms. Try again; if it repeats, set it on "
                      "the radio's own CW menu.",
                 mode_rq[0] ? mode_rq : "(unchanged)", delay_rq,
                 s_qsk_mode[0] ? s_qsk_mode : "(unknown)", s_qsk_delay);
    }
    return true;
}

void cat_request_cw_qsk_mode(const char *mode)
{
    if (!mode) return;
    strncpy(s_pending_qsk_mode, mode, sizeof(s_pending_qsk_mode) - 1);
    s_pending_qsk_mode[sizeof(s_pending_qsk_mode) - 1] = '\0';
}

void cat_request_cw_qsk_delay(int ms)
{
    if (ms < 0) ms = 0;
    if (ms > 999) ms = 999;
    s_pending_qsk_delay = ms;
}

void cat_query_cw_qsk(void) { s_qsk_query_pending = true; }
const char *cat_get_cw_qsk_mode(void) { return s_qsk_mode; }
int cat_get_cw_qsk_delay(void) { return s_qsk_delay; }
const char *const *cat_cw_qsk_modes(void) { return s_qsk_modes; }

bool cat_apply_cw_profile(uint16_t centre_hz, uint8_t mask)
{
    if (!s_cdc_dev || !centre_hz) return false;
    s_pending_prof_mask   = mask;
    s_pending_prof_centre = centre_hz;   /* set LAST - it is the "go" flag */
    return true;
}

/* Drain of the above, on the poll task. Returns true if it used the pipe.
 *
 * Order matters: the mask rows first, the centre last, then ONE reload. The
 * centre is what visibly changes for the operator, so it is the write closest
 * to the reload and least likely to be lost if anything goes wrong earlier. */
/* Write MMCW|CW center= and CONFIRM it, retrying.
 *
 * ⛔ THE WRITE IS NOT THE POINT - THE READ-BACK IS. Caught on the bench
 * 2026-09-07: inside the profile burst this write was refused (the radio
 * answered ?;) while the eight mask rows before it all landed, and the apply
 * still logged success because it had only ever checked that it SENT the bytes.
 * That is the WSPR PA-guard trap exactly - four indicators agreeing about
 * STORED state while the radio did something else.
 *
 * The cause is spacing, not syntax: the same command sent on its own answers
 * MM700; first time. An MM write makes the radio redraw its menu and spray ANSI
 * cursor codes back down the CAT port (measured - "[1;253H[2;253H[0;0H"), and a
 * command arriving into that redraw is rejected. So each attempt gets real
 * quiet time, and each is checked rather than hoped for. */
static bool cw_center_write_confirmed(uint16_t centre_hz)
{
    for (int attempt = 1; attempt <= 4; attempt++) {
        char cmd[40];
        int n = snprintf(cmd, sizeof(cmd), "MMCW|CW center=%u;", (unsigned)centre_hz);
        if (n > 0)
            cat_tx(cmd, (size_t)n, 200);
        vTaskDelay(pdMS_TO_TICKS(200));      /* let the menu redraw finish */

        s_mm_resp_len = 0;
        const char *q = "MMCW|CW center;";
        if (cat_tx(q, strlen(q), 200) != ESP_OK) continue;
        for (int wi = 0; wi < 30 && s_mm_resp_len == 0; wi++) vTaskDelay(pdMS_TO_TICKS(10));
        if (s_mm_resp_len >= 4 && strncmp(s_mm_resp, "MM", 2) == 0 &&
            atoi(s_mm_resp + 2) == (int)centre_hz) {
            if (attempt > 1)
                ESP_LOGI(TAG, "CW profile: centre %u Hz confirmed on attempt %d",
                         (unsigned)centre_hz, attempt);
            return true;
        }
        ESP_LOGW(TAG, "CW profile: centre %u Hz not confirmed (attempt %d/4, radio said '%s')",
                 (unsigned)centre_hz, attempt, s_mm_resp_len ? s_mm_resp : "nothing");
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    return false;
}

/* Drain of cat_apply_cw_profile(), on the poll task. Returns true if it used
 * the pipe.
 *
 * Order matters: the mask rows first, the centre last, then ONE reload. And
 * NOTHING here is taken on trust - the centre is read back per attempt, and the
 * mask is re-read from the radio at the end rather than assumed, so a partial
 * apply is visible instead of silent. */
static bool cw_profile_apply_pending(void)
{
    uint16_t centre = s_pending_prof_centre;
    if (!centre) return false;
    uint8_t mask = s_pending_prof_mask;
    s_pending_prof_centre = 0;           /* claim it before the slow part */

    ESP_LOGI(TAG, "CW profile: centre %u Hz, filters mask 0x%02X - applying",
             (unsigned)centre, mask);

    char cmd[48];
    for (int i = 0; i < CW_FILTER_COUNT; i++) {
        /* By INDEX, never by name: the row names ARE the numbers, so
         * "MMCW|Choose filters|50=..." is read as a path index (#350).
         * ENABLED/DISABLED is the radio's own wording, confirmed by reading a
         * row back (it answers MMENABLED;). */
        int n = snprintf(cmd, sizeof(cmd), "MMCW|Choose filters|%d=%s;",
                         i, (mask & (1u << i)) ? "ENABLED" : "DISABLED");
        if (n > 0)
            cat_tx(cmd, (size_t)n, 200);
        /* 120 ms, not 40: an MM write sprays a menu redraw back at us and the
         * next command must not arrive into it. 40 ms was measured refusing the
         * write that followed the eighth row. */
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    bool centre_ok = cw_center_write_confirmed(centre);

    /* ⛔ WITHOUT THIS THE RADIO HAS STORED EVERYTHING AND APPLIED NOTHING.
     * "MM Effect" defaults to on-demand, so an MM Set does not take effect until
     * a menu is entered or the host reloads - which is what cost a bench session
     * on the WSPR PA guard, where the read-back agreed and the radio still ran
     * at full power. */
    const char *mu = "MU;";
    cat_tx(mu, 3, 200);
    vTaskDelay(pdMS_TO_TICKS(250));

    /* ⛔ AND MU; DROPS IQ MODE. Q9 is session state, so the reload leaves the
     * radio streaming ordinary audio and the spectrum goes flat - measured, and
     * documented in CLAUDE.md against exactly this command. */
    iq_mode_handshake(4);

    /* Ask the RADIO what its filters are now, rather than storing what we asked
     * for. Costs eight MM reads, which are clean (only writes spray), and it is
     * the difference between the BW list describing the radio and describing an
     * intention. */
    cw_filters_read();

    if (centre_ok && s_cw_filter_mask == mask) {
        ESP_LOGI(TAG, "CW profile applied: centre %u Hz, filters 0x%02X, IQ mode re-asserted",
                 (unsigned)centre, s_cw_filter_mask);
    } else {
        ESP_LOGW(TAG, "CW profile only PARTLY applied - centre %s, filters asked 0x%02X "
                      "but radio reports 0x%02X. Try again; if it repeats, apply it on "
                      "the radio's own CW menu.",
                 centre_ok ? "ok" : "REFUSED", mask, s_cw_filter_mask);
    }
    return true;
}

/* ---- T139: drain of the sidetone writes, on the poll task ----------------
 *
 * Both halves in ONE pass, then ONE reload. They are nearly always set
 * together (switch to Absolute, then pick a level), and MU; costs a flat
 * spectrum while the IQ handshake runs - so paying that once for two writes
 * rather than twice is the whole reason this is a combined drain and not two.
 *
 * ⛔ READ BACK, DO NOT TRUST THE WRITE. The exact same MM write inside the CW
 * profile burst was refused with a bare ?; while the writes around it landed,
 * and the apply still logged success because it had only checked that the
 * bytes went out (2026-09-07, cw_center_write_confirmed). The confirming read
 * here is the point; the write is not.
 *
 * Returns true if it used the pipe this cycle. */
static bool sidetone_apply_pending(void)
{
    uint32_t vol_p1 = s_pending_sidetone_vol_p1;
    int      abs_rq = s_pending_sidetone_abs;
    if (!vol_p1 && abs_rq < 0) return false;
    s_pending_sidetone_vol_p1 = 0;        /* claim both before the slow part */
    s_pending_sidetone_abs    = -1;

    char cmd[48];
    if (abs_rq >= 0) {
        int n = snprintf(cmd, sizeof(cmd), MM_SIDETONE_ABS "=%s;",
                         abs_rq ? "Absolute" : "Relative");
        if (n > 0) cat_tx(cmd, (size_t)n, 200);
        /* 120 ms, not 40: an MM write sprays a menu redraw back down the port
         * and the next command must not arrive into it - 40 ms was measured
         * refusing the write that followed (cw_profile_apply_pending). */
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    if (vol_p1) {
        int n = snprintf(cmd, sizeof(cmd), MM_SIDETONE_VOL "=%u;",
                         (unsigned)(vol_p1 - 1));
        if (n > 0) cat_tx(cmd, (size_t)n, 200);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    /* ⛔ WITHOUT THIS THE RADIO HAS STORED IT AND APPLIED NOTHING. "MM Effect"
     * defaults to on demand, which cost a whole bench session on the WSPR PA
     * guard where every read-back agreed and the radio still ran at full
     * power. */
    cat_tx("MU;", 3, 200);
    vTaskDelay(pdMS_TO_TICKS(250));
    /* ⛔ AND MU; DROPS IQ MODE - Q9 is session state, so the reload leaves the
     * radio streaming ordinary audio and the spectrum goes flat. */
    iq_mode_handshake(4);

    int want_vol = vol_p1 ? (int)(vol_p1 - 1) : -1;
    sidetone_read();

    bool vol_ok = (want_vol < 0) || (s_sidetone_vol == want_vol);
    bool abs_ok = (abs_rq  < 0)  || (s_sidetone_abs == abs_rq);
    if (vol_ok && abs_ok) {
        ESP_LOGI(TAG, "sidetone: radio now reports volume %d, %s", s_sidetone_vol,
                 s_sidetone_abs == 1 ? "Absolute" :
                 s_sidetone_abs == 0 ? "Relative" : "abs/rel unknown");
    } else {
        ESP_LOGW(TAG, "sidetone: only PARTLY applied - asked volume %d / %s, radio "
                      "reports %d / %s. Try again; if it repeats, set it on the "
                      "radio's own CW menu.",
                 want_vol, abs_rq < 0 ? "(unchanged)" : abs_rq ? "Absolute" : "Relative",
                 s_sidetone_vol,
                 s_sidetone_abs == 1 ? "Absolute" :
                 s_sidetone_abs == 0 ? "Relative" : "unknown");
    }
    return true;
}

static bool cw_offset_refresh(void)
{
    if (s_last_mode_digit != '3' && s_last_mode_digit != '7') return false;
    int64_t now = esp_timer_get_time();
    if (s_cw_off_last_us != 0 && (now - s_cw_off_last_us) < CW_OFFSET_REFRESH_US) return false;
    s_cw_off_last_us = now;

    const char *q = "MMCW|CW offset;";
    s_mm_resp_len = 0;
    if (cat_tx(q, strlen(q), 200) != ESP_OK) {
        return true;   // transient; the poll's own error handling owns the link
    }
    for (int wi = 0; wi < 10 && s_mm_resp_len == 0; wi++) vTaskDelay(pdMS_TO_TICKS(10));
    if (s_mm_resp_len < 4 || strncmp(s_mm_resp, "MM", 2) != 0) return true;

    int val = atoi(s_mm_resp + 2);
    if (val < CW_CENTER_MIN_HZ || val > CW_CENTER_MAX_HZ) return true;
    if (val != s_cw_offset_hz) {
        // Change-detected: a per-poll log line here would be 12 lines a minute of
        // nothing happening, and the diag ring is the budget (CLAUDE.md).
        ESP_LOGI(TAG, "QMX CW offset changed on the radio: %d -> %d Hz",
                 s_cw_offset_hz, val);
        s_cw_offset_hz = val;
        ui_seed_cw_pitch_hz((uint16_t)val);
    }
    return true;
}

// Returns true if it used the pipe this cycle (caller should yield before the
// next poll command, same as the other drained writes).
static bool cw_split_maintain(void)
{
    // Scalar accessor, NOT settings_load_all() - a qmx_settings_t is ~500 bytes
    // and this runs every 50 ms on a 4 KB task stack (CLAUDE.md, "Task stacks on
    // this board are TINY": a wifi_known_t[6] at ~590 B crash-looped sys_evt).
    int off = (int)settings_get_cw_tx_offset_hz();
    bool want = (off != 0) && (s_last_mode_digit == '3' || s_last_mode_digit == '7');
    uint32_t base = s_last_freq_hz;

    if (!want) {
        if (!s_split_engaged) {
            // Did the SP0; below actually take? Judged here, on a later cycle, once
            // the SP; answer has landed. THIS IS THE DANGEROUS DIRECTION and it was
            // unchecked: engaging split verifies itself and warns loudly, but
            // clearing did not, so a dropped SP0; would leave the radio in split
            // with this maintainer stood down - transmitting off frequency in a mode
            // where nothing is watching any more. Roy KI0ER suspected exactly this
            // of the FT8 hand-over; measured 2026-08-12, the clear does happen, but
            // "it worked on the bench" is not the same as verified in the field.
            if (s_split_verify_pending && s_split_readback >= 0) {
                s_split_verify_pending = false;
                if (s_split_readback == 1) {
                    ESP_LOGE(TAG, "split still ON after clearing it - transmit may be "
                                  "off frequency");
                    ui_toast("Radio still in split - check VFO B");
                } else {
                    ESP_LOGI(TAG, "split confirmed off");
                }
            }
            return false;
        }
        // PUT VFO B BACK **FIRST**, WHILE SPLIT IS STILL ON. SP0; only turns split
        // off; VFO B keeps whatever we last wrote to it, so the QMX goes on showing
        // an offset B for the rest of the session - which is what Roy KI0ER saw
        // after switching to FT8, and reasonably read as "the offset is still
        // active".
        //
        // ⚠ ORDER IS LOAD-BEARING, measured on hardware 2026-08-12: the first
        // version sent SP0; and then FB, and the radio kept B at A+60 - it will not
        // take an FB write once split is off. And the log line said "VFO B restored"
        // while reporting the SP0; return code, so it claimed success for a write
        // whose result was never looked at. Both are why this now writes FB before
        // SP0; and reports its OWN result.
        esp_err_t efb = ESP_OK;
        if (base != 0) {
            char fb[20];
            int n = snprintf(fb, sizeof fb, "FB%011lu;", (unsigned long)base);
            efb = cat_tx(fb, (size_t)n, 200);
            vTaskDelay(pdMS_TO_TICKS(30));
        }
        // Now stand down: back to simplex, transmitting where we listen.
        esp_err_t e = cat_tx("SP0;", 4, 200);
        // ⚠ AND PUT THE VFO MODE BACK, which SP0; does NOT do. The QMX has a single
        // three-state VFO Mode - A / B / Split - and the CAT manual is explicit that
        // it is FR/FT that select it: "0, 1, 2 correspond to VFO A, VFO B or Split
        // respectively ... because in the QMX the VFO mode use does not correspond
        // exactly to TS-480". SP0; clears split in the Kenwood sense but leaves the
        // radio's own mode at Split, so the LCD goes on showing both VFOs for the
        // rest of the session. That is what the operator saw after this had already
        // been "fixed" twice: B matched A, split read off, and the display was still
        // A/B. FR0; is what actually returns the radio to plain VFO A.
        vTaskDelay(pdMS_TO_TICKS(30));
        esp_err_t efr = cat_tx("FR0;", 4, 200);
        // The manual says FR and FT both select the same three-state VFO Mode, so send
        // BOTH - and then ASK, because FR0; alone demonstrably did not clear the A/B
        // display and I am not going to guess a fourth time. The answers arrive as
        // plain RX lines in the diag log (our FA parser cannot mistake them: it tests
        // for "FA"), which is enough to tell whether the mode really is 0 and the
        // display is driven by something else, or the write is simply not landing.
        vTaskDelay(pdMS_TO_TICKS(30));
        cat_tx("FT0;", 4, 200);
        vTaskDelay(pdMS_TO_TICKS(30));
        cat_tx("FR;", 3, 200);
        vTaskDelay(pdMS_TO_TICKS(30));
        cat_tx("FT;", 3, 200);
        // Ask the radio to confirm simplex, judged on a later cycle above.
        vTaskDelay(pdMS_TO_TICKS(30));
        s_split_readback = -1;
        s_split_verify_pending = true;
        cat_tx("SP;", 3, 200);
        s_split_engaged = false;
        s_split_warned = false;
        ESP_LOGI(TAG, "CW TX offset off - VFO B -> %lu (%s), split off (%s), VFO mode A (%s)",
                 (unsigned long)base, efb == ESP_OK ? "ok" : "fail",
                 e == ESP_OK ? "ok" : "fail", efr == ESP_OK ? "ok" : "fail");
        return true;
    }
    if (base == 0) return false;   // no FA reading yet; nothing to offset from

    int64_t now = esp_timer_get_time();
    bool moved = (base != s_split_base_hz);
    if (s_split_engaged && !moved && (now - s_split_last_us) < CW_SPLIT_REFRESH_US) {
        // Steady state: check the answer to the SP; we sent when we engaged. If
        // the radio says it is NOT in split, the operator is about to transmit
        // on top of the station they are calling - say so loudly, once.
        if (s_split_readback == 0 && !s_split_warned) {
            s_split_warned = true;
            ESP_LOGE(TAG, "CW TX offset: radio reports split OFF after we set it - "
                          "transmit is NOT offset");
            ui_toast("CW TX offset not applied - radio refused split");
        }
        return false;
    }

    int64_t tx = (int64_t)base + off;
    if (tx < 0) tx = 0;
    char cmd[20];
    int n = snprintf(cmd, sizeof cmd, "FB%011lld;", (long long)tx);
    esp_err_t e1 = cat_tx(cmd, (size_t)n, 200);
    vTaskDelay(pdMS_TO_TICKS(30));
    // SP1 is re-sent with every FB, not just on the first one: it is one short
    // command, and it is the difference between "the offset is applied" and
    // "we quietly transmitted on top of the station" if the radio dropped split
    // while we were not looking.
    esp_err_t e2 = cat_tx("SP1;", 4, 200);
    // Ask what actually happened. The answer lands asynchronously in
    // s_split_readback and is judged on a later cycle, so this costs one short
    // write and no waiting.
    vTaskDelay(pdMS_TO_TICKS(30));
    s_split_readback = -1;
    s_split_warned = false;
    cat_tx("SP;", 3, 200);
    s_split_engaged = true;
    s_split_base_hz = base;
    s_split_last_us = now;
    if (moved || e1 != ESP_OK || e2 != ESP_OK) {
        ESP_LOGI(TAG, "CW TX offset %+d Hz: RX %lu, TX %lld (FB=%s SP=%s)",
                 off, (unsigned long)base, (long long)tx,
                 e1 == ESP_OK ? "ok" : "fail", e2 == ESP_OK ? "ok" : "fail");
    }
    return true;
}

// Enable QMX IQ mode and CONFIRM the radio accepted it, retrying up to
// max_attempts times. Extracted from link_task in v1.6.0 so the same handshake
// can be re-run on a live link: leaving the QMX's own menu can drop IQ mode
// (Q9 is session state, not EEPROM) and stop the audio stream, which is Roy
// KI0ER's blank-decode-list report. Re-asserting is the cheapest recovery there
// is - free, invisible, and it does not disturb a working link if IQ was fine.
//
// MUST be called from whichever task owns the CDC pipe (link_task before the
// poll starts, or poll_task itself). Sets s_iq_mode_confirmed and drives the
// on-screen warning banner.
static bool iq_mode_handshake(int max_attempts)
{
    s_iq_mode_confirmed = false;
    for (int attempt = 1; attempt <= max_attempts; attempt++) {
        const char *iq_on = "Q9 1;";
        esp_err_t terr = cat_tx(iq_on, 5, 200);
        if (terr == ESP_OK) {
            ESP_LOGI(TAG, "QMX IQ mode enabled (Q9 1;) attempt %d/%d",
                     attempt, max_attempts);
        } else {
            ESP_LOGW(TAG, "Failed to enable QMX IQ mode (attempt %d/%d): 0x%x",
                     attempt, max_attempts, terr);
        }
        // Readback: a successful CDC write only proves the bytes reached the
        // radio, not that it accepted them. Query Q9; and check the radio
        // actually reports IQ mode on.
        //
        // The QMX echoes every write back ("Q91;") asynchronously. Without the
        // delay below that echo arrives DURING the wait loop for the real Q9;
        // response and triggers a false "confirmed ON" - IQ mode never actually
        // turns on, leaving the FT8 decoder with non-IQ audio (140 candidates,
        // 0 decodes), cleared only by a QMX power cycle. Wait long enough for
        // the write echo to arrive and be consumed, THEN flush and send the
        // real query.
        vTaskDelay(pdMS_TO_TICKS(150));
        s_q9_resp_len = 0;
        const char *iq_q = "Q9;";
        esp_err_t qerr = cat_tx(iq_q, strlen(iq_q), 200);
        if (qerr == ESP_OK) {
            for (int wi = 0; wi < 20 && s_q9_resp_len == 0; wi++) {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            if (s_q9_resp_len >= 3 && s_q9_resp[2] == '1') {
                ESP_LOGI(TAG, "QMX IQ mode confirmed ON (%s) on attempt %d/%d",
                         s_q9_resp, attempt, max_attempts);
                s_iq_mode_confirmed = true;
                break;
            }
            ESP_LOGW(TAG, "QMX IQ mode NOT confirmed (attempt %d/%d, raw='%s')",
                     attempt, max_attempts,
                     s_q9_resp_len ? s_q9_resp : "(no response)");
        } else {
            ESP_LOGW(TAG, "Failed to query QMX IQ mode state (attempt %d/%d): 0x%x",
                     attempt, max_attempts, qerr);
        }
        if (attempt < max_attempts) {
            vTaskDelay(pdMS_TO_TICKS(300));
        }
    }
    if (s_iq_mode_confirmed) {
        bool was_waiting = s_iq_rechecks_done > 0 || s_iq_recheck_at_us != 0;
        s_iq_recheck_at_us = 0;
        s_iq_rechecks_done = 0;
        ui_set_iq_mode_warning(false);
        if (was_waiting) ui_toast_ms("The radio confirmed I/Q mode - ready", 3000);
        return true;
    }
    /* ⛔ NO ANSWER IS NOT "OFF". Randy N4OPI, 2026-11-29 (diag 1632):
     * after a QMX menus session the radio answered CAT 10-12 s late. Both Q9;
     * reads above timed out at 400 ms, the banner went up, and the two Q91;
     * replies - I/Q ON - arrived 12 s later with nothing listening. Only a
     * power cycle cleared the banner. A late Q91; alone cannot clear it: the
     * QMX echoes the "Q9 1;" write as "Q91;" too (see the delay above), so a
     * late reply may be the echo. iq_recheck() asks again with a query-only
     * Q9; once the late traffic has drained, and the banner goes up only when
     * that fails IQ_RECHECK_MAX times. Meanwhile a toast says what is going on. */
    if (s_iq_rechecks_done < IQ_RECHECK_MAX) {
        s_iq_recheck_at_us = esp_timer_get_time() + IQ_RECHECK_DELAY_US;
        ESP_LOGW(TAG, "QMX IQ mode not confirmed after %d attempts - asking again in %lld s "
                 "(re-check %d/%d)", max_attempts, IQ_RECHECK_DELAY_US / 1000000,
                 s_iq_rechecks_done + 1, IQ_RECHECK_MAX);
        ui_toast_ms("Waiting for the radio to confirm I/Q mode - it is answering slowly",
                    (uint32_t)(IQ_RECHECK_DELAY_US / 1000) + 3000);
        return false;
    }
    s_iq_recheck_at_us = 0;
    s_iq_rechecks_done = 0;
    ESP_LOGE(TAG, "QMX IQ mode NOT confirmed after %d attempts and %d re-checks — "
             "panadapter will show mirrored/aliased spectrum; "
             "check QMX System Config IQ Mode setting or power-cycle the QMX",
             max_attempts, IQ_RECHECK_MAX);
    ui_set_iq_mode_warning(true);
    return false;
}

/* Query-only re-check after a failed handshake. Poll task only (owns the pipe).
 * Sends Q9; with NO write in front of it, so the answer cannot be the echo of
 * a write made here; the 20 s delay lets the late answers to the handshake's
 * own writes drain first. Q91; -> confirmed. Q90; -> the radio really is out of
 * I/Q mode: run the full handshake again. No answer -> schedule the next. */
static void iq_recheck(void)
{
    s_iq_recheck_at_us = 0;
    s_iq_rechecks_done++;
    s_q9_resp_len = 0;
    esp_err_t qerr = cat_tx("Q9;", 3, 200);
    for (int wi = 0; qerr == ESP_OK && wi < 100 && s_q9_resp_len == 0; wi++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (s_q9_resp_len >= 3 && s_q9_resp[2] == '1') {
        ESP_LOGI(TAG, "QMX IQ mode confirmed ON (%s) on re-check %d/%d",
                 s_q9_resp, s_iq_rechecks_done, IQ_RECHECK_MAX);
        s_iq_mode_confirmed = true;
        s_iq_rechecks_done = 0;
        ui_set_iq_mode_warning(false);
        ui_toast_ms("The radio confirmed I/Q mode - ready", 3000);
        return;
    }
    if (s_q9_resp_len >= 3) {
        ESP_LOGW(TAG, "QMX IQ mode re-check %d/%d: radio says %s - enabling again",
                 s_iq_rechecks_done, IQ_RECHECK_MAX, s_q9_resp);
        iq_mode_handshake(2);       /* schedules the next re-check itself if it fails */
        return;
    }
    ESP_LOGW(TAG, "QMX IQ mode re-check %d/%d: no answer in 2 s",
             s_iq_rechecks_done, IQ_RECHECK_MAX);
    if (s_iq_rechecks_done < IQ_RECHECK_MAX) {
        s_iq_recheck_at_us = esp_timer_get_time() + IQ_RECHECK_DELAY_US;
        ui_toast_ms("Waiting for the radio to confirm I/Q mode - it is answering slowly",
                    (uint32_t)(IQ_RECHECK_DELAY_US / 1000) + 3000);
        return;
    }
    s_iq_rechecks_done = 0;
    ESP_LOGE(TAG, "QMX IQ mode NOT confirmed after %d re-checks — panadapter will show "
             "mirrored/aliased spectrum; check QMX System Config IQ Mode setting or "
             "power-cycle the QMX", IQ_RECHECK_MAX);
    ui_set_iq_mode_warning(true);
}

static void poll_task(void *arg)
{
    ESP_LOGI(TAG, "Poll task started (%d ms interval, alternating FA/MD)", CAT_POLL_INTERVAL_MS);

    /* ⭐ PUT THE PA VOLTAGE BACK IF THE WSPR GUARD STILL OWES IT. A power cut
     * during a WSPR session never runs the leave path, so the radio can come up
     * still capped at about 1 W with the value to restore sitting in NVS and
     * nothing on the FT8 or panadapter path ever looking at it (Roy KI0ER).
     *
     * ⚠ HERE, not in the VN; handler where it was first put: that runs inside
     * the RX path before this task exists, and the reclaim needs to QUERY the
     * radio and read the answer - a query queued with no poll task to send it
     * would never go out. It verifies before writing (see its comment), so it
     * cannot push one radio's voltage onto another. Costs ~500 ms once, only
     * when something is actually owed, which is almost never. */
    wspr_pa_guard_reclaim_on_link();

    /* ⛔ CAT RX WATCHDOG. The link is polled every 50 ms, so a healthy radio
     * cannot be silent for seconds; silence that long means the receive path is
     * gone even though the writes still appear to succeed.
     *
     * Observed on the bench 2026-09-07 after a single "CDC-ACM error: 1": ten
     * minutes of no reply to anything, with the poll heartbeat still announcing
     * that it was cycling and /api/status still serving a frozen frequency. The
     * frozen values are the dangerous part - a dead link that reads as a live
     * one is worse than one that reads as dead, and it would explain a "the
     * radio stopped responding to the browser" report perfectly.
     *
     * EVT_DEV_GONE is what a real disconnect raises, so this reuses the entire
     * existing teardown-and-reopen path rather than inventing a second one. */
    int64_t last_wd_check = esp_timer_get_time();
    s_silent_handed_off = false;           /* a new link: the host has not been asked yet */

    int phase = 0;
    int poll_fail = 0;   // consecutive poll-TX failures; one transient timeout must not kill the poll
    while (s_cdc_dev != NULL) {
        /* RX watchdog - see the note above the declaration. Checked once a
         * second so the arithmetic costs nothing at the 50 ms poll rate, and
         * only while we are actually polling: a paused link (FT8 burst, the
         * operator pause, a terminal session) is legitimately silent and the
         * timer is re-armed on each of those paths below. */
        int64_t now_wd = esp_timer_get_time();
        if (now_wd - last_wd_check > 1000000) {
            last_wd_check = now_wd;
            if (s_last_rx_us && (now_wd - s_last_rx_us) > (int64_t)CAT_RX_DEAD_US) {
                ESP_LOGE(TAG, "CAT RX silent for %lld s while polling - the link is "
                              "gone even though writes still report success. Tearing "
                              "it down so the normal reconnect can run.",
                         (long long)((now_wd - s_last_rx_us) / 1000000));
                cat_dump_history(now_wd, s_last_rx_us);
                /* Tell the host. On a Tab5 there is nothing below this link to
                 * reset (weak, returns false). A host that owns the serial port
                 * itself can close and reopen it here; tearing down only THIS
                 * link would leave that port open (2026-11-29: reconnect cycles
                 * every ~35 s, never answered). Its loss path then raises the
                 * disconnect itself.
                 *
                 * ⛔ THEN DO NOT ALSO TEAR DOWN HERE. Doing both - this
                 * EVT_DEV_GONE and the host's detach at the same moment - froze
                 * the host in the first test (2026-11-29 21:42, last log line
                 * at the watchdog's second). If the host does nothing, the
                 * next firing (5 s on) falls back to the teardown. */
                s_last_rx_us = now_wd;          /* do not fire again while it reconnects */
                if (!s_silent_handed_off && cat_link_silent_hook()) {
                    s_silent_handed_off = true;
                    vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
                    continue;
                }
                s_silent_handed_off = false;
                xEventGroupSetBits(s_evt_group, EVT_DEV_GONE);
                vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
                continue;
            }
        }
        // v0.12.0: an FT8 TX burst owns the CDC-ACM link exclusively for its
        // ~12.7s duration (precise 160ms-cadence TA<freq>; sequence) - an
        // interleaved poll here would desync its timing or garble the
        // stream. Cooperative check only (never vTaskSuspend - that risks
        // deadlocking on the driver's internal mutex mid-transfer).
        if (s_poll_paused) {
            s_last_rx_us = esp_timer_get_time();   /* a TX burst owns the link; silence is expected */
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        // Operator pause: the radio has been handed back to its own front panel
        // (or to a Terminal Application on this same pipe). Send NOTHING - a
        // poll landing in the middle of the QMX's menu is exactly what this
        // control exists to prevent. Poll slowly here; nothing is waiting on us.
        if (s_user_paused) {
            s_last_rx_us = esp_timer_get_time();   /* radio handed to its own panel; silence is expected */
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        // Non-blocking WSPR PA-guard check, every ~15 s: catches a "leave WSPR
        // mode" restore whose single queued write was never confirmed and
        // silently failed to reach the radio - the gap the link-up reclaim
        // (above, at task start) cannot cover, since the CAT link never
        // dropped in that case. wspr_pa_guard_periodic_check() never blocks -
        // it only reads the cached answer to a query already in flight and
        // re-issues one if needed - so it is safe on this rotation.
        {
            uint64_t now = esp_timer_get_time();
            if (now - s_wspr_pa_check_us > 15000000ULL) {
                s_wspr_pa_check_us = now;
                wspr_pa_guard_periodic_check();
            }
            /* T219: the pre-WSPR voltage restore. 5 s, not 15 s: the case it
             * covers is an operator who leaves WSPR for FT8 and transmits
             * within seconds. Non-blocking, same shape as the call above. */
            if (now - s_wspr_decl_check_us > 5000000ULL) {
                s_wspr_decl_check_us = now;
                wspr_pa_decl_restore_check();

                /* Own stack high-water mark, logged on each NEW low only, so
                 * a deeper path shows in the capture the first time it runs.
                 * This 4 KB stack is internal RAM; NVS work stays off it (see
                 * settings.c, "Urgent writes"). Cheap: scans this task's own
                 * stack, not every task's like task_stacks_report() does. */
                static uint32_t s_poll_hwm_min = UINT32_MAX;
                uint32_t hwm = (uint32_t)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t));
                if (hwm < s_poll_hwm_min) {
                    s_poll_hwm_min = hwm;
                    if (hwm < 768) ESP_LOGW(TAG, "cat_poll stack: %lu B free of %d - LOW", (unsigned long)hwm, CAT_POLL_STACK);
                    else           ESP_LOGI(TAG, "cat_poll stack: %lu B free of %d", (unsigned long)hwm, CAT_POLL_STACK);
                }
            }
        }
        // Re-assert IQ mode: queued on resume-from-pause and by the dead-stream
        // watchdog. Runs here because this task owns the pipe; it blocks for up
        // to ~1 s per attempt, which is why it is not on the 50 ms rotation.
        if (s_pending_iq_reassert) {
            s_pending_iq_reassert = false;
            ESP_LOGI(TAG, "re-asserting QMX IQ mode");
            iq_mode_handshake(2);
            continue;
        }
        if (s_iq_recheck_at_us && esp_timer_get_time() >= s_iq_recheck_at_us) {
            iq_recheck();
            continue;
        }
        // Drain a pending SSB-filter write here (poll-task context owns the
        // CDC pipe), so it can't interleave with a poll command and get a ?;.
        // Target the committed "Filter RX" menu item - that's what FW; reads
        // and what shows in the QMX SSB menu (the "Bandwidth" token is a live
        // value that the QMX reverts). FW; will read the new width back.
        // A frequency the operator asked for while a TX burst held the pipe.
        // Drained FIRST: a band change also implies a mode change on its way,
        // and the QMX should land on the new frequency before anything else.
        uint32_t pf = s_pending_freq_hz;
        if (pf != 0) {
            s_pending_freq_hz = 0;
            s_last_tx_us = 0;            // it already waited; don't rate-limit it away
            ESP_LOGI(TAG, "sending deferred freq %lu Hz", (unsigned long)pf);
            cat_set_frequency(pf);       // s_poll_paused is false here, so it writes
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        char md = s_pending_mode_digit;
        if (md != 0) {
            s_pending_mode_digit = 0;
            char cmd[8];
            cmd[0] = 'M'; cmd[1] = 'D'; cmd[2] = md; cmd[3] = ';'; cmd[4] = 0;
            esp_err_t err = cat_tx(cmd, 4, 200);
            ESP_LOGI(TAG, "mode -> MD%c; (%s)", md, err == ESP_OK ? "ok" : "fail");
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        if (s_af_gain_query_pending) {
            s_af_gain_query_pending = false;
            static const char q[] = "AG;";
            esp_err_t err = cat_tx(q, 3, 200);
            ESP_LOGI(TAG, "AF gain query AG; (%s)", err == ESP_OK ? "sent" : "fail");
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        uint32_t ag_p1 = s_pending_af_gain_p1;
        if (ag_p1 != 0) {
            s_pending_af_gain_p1 = 0;
            unsigned ag = (unsigned)(ag_p1 - 1);
            // "AG0" + 3 digits. The vendor manual's own example drops the
            // leading zero ("AG091;" for 91) but its Get reply is "AG0091", so
            // the 3-digit form is the one the radio demonstrably speaks. Value
            // is in 0.25 dB steps, range 0-799 per the manual.
            char cmd[16];
            int n = snprintf(cmd, sizeof cmd, "AG0%03u;", ag);
            esp_err_t err = cat_tx(cmd, (size_t)n, 200);
            ESP_LOGI(TAG, "AF gain -> %s (%.2f dB) (%s)", cmd, ag * 0.25,
                     err == ESP_OK ? "ok" : "fail");
            if (err == ESP_OK) s_af_gain_query_pending = true;   // see the RF gain branch
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        if (s_keyer_query_pending) {
            s_keyer_query_pending = false;
            static const char q[] = "KS;";
            esp_err_t err = cat_tx(q, 3, 200);
            ESP_LOGI(TAG, "Keyer speed query KS; (%s)", err == ESP_OK ? "sent" : "fail");
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        uint32_t ks_p1 = s_pending_keyer_p1;
        if (ks_p1 != 0) {
            s_pending_keyer_p1 = 0;
            unsigned ks = (unsigned)(ks_p1 - 1);
            /* F36: during a send, a new paddle speed is what gets restored
             * afterwards. Writing it now would change the send in progress. */
            if (s_cw_speed.over) {
                s_cw_speed.key_wpm = (int)ks;
                settings_set_cw_ks_restore((uint8_t)(ks > 254 ? 255 : ks + 1));
                continue;
            }
            /* 3 digits, the Kenwood TS-480 form this radio emulates and the
             * same shape its AG/RG commands use. */
            char cmd[16];
            int n = snprintf(cmd, sizeof cmd, "KS%03u;", ks);
            esp_err_t err = cat_tx(cmd, (size_t)n, 200);
            ESP_LOGI(TAG, "Keyer speed -> %s (%s)", cmd, err == ESP_OK ? "ok" : "fail");
            /* ⛔ ALWAYS READ BACK. A successful CDC write only proves the
             * bytes reached the radio - the lesson Q9/IQ mode taught the hard
             * way - and here it also resolves the undocumented range: if the
             * QMX clamps, the surfaces show what it clamped to. */
            if (err == ESP_OK) s_keyer_query_pending = true;
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        if (s_rf_gain_query_pending) {
            s_rf_gain_query_pending = false;
            static const char q[] = "RG;";
            esp_err_t err = cat_tx(q, 3, 200);
            ESP_LOGI(TAG, "RF gain query RG; (%s)", err == ESP_OK ? "sent" : "fail");
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        if (s_rit_pending) {
            s_rit_pending = false;
            int hz = s_pending_rit_hz;
            // RC; first, ALWAYS - see the note on s_pending_rit_hz. It also
            // covers hz == 0 on its own, which is how RIT gets switched off.
            char cmd[24];
            int n = snprintf(cmd, sizeof cmd, "RC;");
            esp_err_t err = cat_tx(cmd, (size_t)n, 200);
            if (err == ESP_OK && hz != 0) {
                vTaskDelay(pdMS_TO_TICKS(20));
                unsigned mag = (unsigned)(hz < 0 ? -hz : hz);
                n = snprintf(cmd, sizeof cmd, "%s%03u;", hz > 0 ? "RU" : "RD", mag);
                err = cat_tx(cmd, (size_t)n, 200);
                vTaskDelay(pdMS_TO_TICKS(20));
                n = snprintf(cmd, sizeof cmd, "RT1;");
                cat_tx(cmd, (size_t)n, 200);
            } else if (err == ESP_OK) {
                vTaskDelay(pdMS_TO_TICKS(20));
                n = snprintf(cmd, sizeof cmd, "RT0;");
                cat_tx(cmd, (size_t)n, 200);
            }
            if (err == ESP_OK) s_rit_hz = hz;
            ESP_LOGI(TAG, "RIT -> %+d Hz (%s)", hz, err == ESP_OK ? "ok" : "fail");
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        uint32_t rg_p1 = s_pending_rf_gain_p1;
        if (rg_p1 != 0) {
            s_pending_rf_gain_p1 = 0;
            unsigned rg = (unsigned)(rg_p1 - 1);
            // 3-digit form, matching the shape the radio answers RG; with
            // ("RG063"). Applies to the CURRENTLY ACTIVE band only - the QMX
            // keeps RF gain per band in its Band Configuration, so changing
            // band brings a different value with it (which is why the drawer
            // re-reads on open rather than replaying a stored number).
            char cmd[16];
            int n = snprintf(cmd, sizeof cmd, "RG%03u;", rg);
            esp_err_t err = cat_tx(cmd, (size_t)n, 200);
            ESP_LOGI(TAG, "RF gain -> %s (%s)", cmd, err == ESP_OK ? "ok" : "fail");
            // Confirm it from HERE, after the value has gone out. Queued from the
            // requesting side it would be served first (this loop checks the query
            // ahead of the write) and would read back the old value.
            if (err == ESP_OK) s_rf_gain_query_pending = true;
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        /* Read Max. PA voltage. Served BEFORE the write below so a
         * request-then-confirm sequence cannot read the stale value - the
         * same ordering the RF-gain path documents. */
        /* Plain "SP;" - one short query, answered into s_split_readback by the
         * RX parser. Skipped while WE hold the radio in split for the CW
         * transmit offset: there the answer is known, and cw_split_maintain()
         * is already using the same readback for its own verification. */
        if (s_split_query_pending) {
            s_split_query_pending = false;
            if (!s_split_engaged) {
                s_split_readback = -1;
                cat_tx("SP;", 3, 200);
                vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
                continue;
            }
        }
        if (s_pa_query_pending) {
            s_pa_query_pending = false;
            const char *q = "MMProtection|Max. PA voltage;";
            s_pa_awaiting_reply = true;
            if (cat_tx(q, strlen(q), 200) != ESP_OK) {
                s_pa_awaiting_reply = false;   /* nothing is coming */
            }
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        uint16_t pav = s_pending_pa_mv10;
        /* T219: hold a noting-prior write until the radio has said what it is
         * replacing - see cat_request_pa_voltage_x10_noting_prior(). Another
         * writer that replaced the pending value cancels the note: its write is
         * not WSPR's, and the prior belongs to nobody. */
        int16_t pa_prior = -1;
        bool    pa_noting = false;
        if (pav != 0 && s_pa_note_for_x10 != 0) {
            if (s_pa_note_for_x10 != pav) {
                s_pa_note_for_x10 = 0;
                s_pa_note_stage   = 0;
            } else if (s_pa_note_stage == 0) {
                s_pa_note_stage = 1;
                s_pa_note_deadline_us = esp_timer_get_time() + 1500000;
                s_pa_voltage_x10   = -1;     /* wait for a FRESH answer, not the cache */
                s_pa_query_pending = true;
                vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
                continue;                    /* the query branch above sends it next */
            } else if (s_pa_voltage_x10 < 0
                       && esp_timer_get_time() < s_pa_note_deadline_us) {
                pav = 0;                     /* not yet: poll as normal, check again */
            } else {
                pa_noting = true;
                pa_prior  = s_pa_voltage_x10;   /* -1 = timed out, unknown */
                s_pa_note_for_x10 = 0;
                s_pa_note_stage   = 0;
            }
        }
        if (pav != 0) {
            s_pending_pa_mv10 = 0;
            if (pa_noting) wspr_pa_decl_note_prior(pa_prior, pav);
            char mm[48];
            int n = snprintf(mm, sizeof(mm), "MMProtection|Max. PA voltage=%u.%u;",
                             (unsigned)(pav / 10), (unsigned)(pav % 10));
            esp_err_t e = cat_tx(mm, n, 200);
            ESP_LOGW(TAG, "PA voltage -> %u.%u V (%s)", (unsigned)(pav / 10),
                     (unsigned)(pav % 10), e == ESP_OK ? "ok" : "fail");
            /* ⭐ AND NOW MAKE THE RADIO ACTUALLY USE IT.
             *
             * The QMX has an "MM Effect" setting (System config | CAT config).
             * On "On demand" - which is what this bench radio is set to, asked
             * and answered over CAT - an MM Set is STORED BUT NOT APPLIED until
             * the operator enters/exits a menu or the host sends MU;.
             *
             * Measured 2026-08-29, and it is why the guard was decorative: the
             * write succeeded, the read-back said 7.5 V, the radio's own
             * Protection menu said 7.5 V, and PC; measured 5.4 W - full power.
             * After MU; the same setting measured 2.4 W, which is what (7.5/12)^2
             * predicts. Every indicator we had agreed with each other and all of
             * them were describing stored state, not running state.
             *
             * ⛔ MU; DROPS IQ MODE. Q9 is session state and a config reload
             * discards it, which flattens the panadapter until re-asserted -
             * CLAUDE.md records that being learned the expensive way. So the
             * handshake follows immediately, in this same task, which owns the
             * pipe. Cheap here because the guard runs twice a SESSION. */
            if (e == ESP_OK) {
                vTaskDelay(pdMS_TO_TICKS(120));
                const char *mu = "MU;";
                if (cat_tx(mu, 3, 200) == ESP_OK) {
                    ESP_LOGW(TAG, "PA voltage: MU; sent - config reloaded so the "
                                  "new limit takes effect (MM Effect may be 'On demand')");
                    vTaskDelay(pdMS_TO_TICKS(250));
                    iq_mode_handshake(2);     /* MU; discards Q9 - put it back */
                }
            }
            /* An MM *write* makes the radio redraw its menu and sprays ANSI
             * cursor-positioning bytes onto the CAT port (measured, CLAUDE.md).
             * Give them somewhere to land before the poll resumes. */
            vTaskDelay(pdMS_TO_TICKS(120));
            if (e == ESP_OK) s_pa_query_pending = true;   /* confirm by reading back */
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        uint32_t bw = s_pending_ssb_bw;
        if (bw != 0) {
            s_pending_ssb_bw = 0;
            char mm[32];
            // Two QMX SSB-filter items must agree or the live filter reverts:
            //  - "Filter RX": the committed/stored value (persists, shows in
            //    the QMX menu, but on its own doesn't reload the live filter).
            //  - "Bandwidth": the live/active filter (applies immediately, but
            //    on its own the QMX reverts it to the committed Filter RX).
            // Write both to the same value: live applies AND there's nothing
            // for the FW; poll to revert to. Result sticks and persists.
            int n = snprintf(mm, sizeof(mm), "MMSSB|Filter RX=%lu;", (unsigned long)bw);
            esp_err_t e1 = cat_tx(mm, n, 200);
            vTaskDelay(pdMS_TO_TICKS(40));
            n = snprintf(mm, sizeof(mm), "MMSSB|Bandwidth=%lu;", (unsigned long)bw);
            esp_err_t e2 = cat_tx(mm, n, 200);
            ESP_LOGI(TAG, "SSB filter -> %lu Hz (RX=%s, BW=%s)", (unsigned long)bw,
                     e1 == ESP_OK ? "ok" : "fail", e2 == ESP_OK ? "ok" : "fail");
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        /* T139 sidetone read-back, ahead of its own write for the same reason
         * the AF gain query is: a surface has just opened and is showing
         * "reading...". Discovery runs once per link, lazily - it is one extra
         * round trip and only the first open pays it. */
        if (s_sidetone_query_pending) {
            s_sidetone_query_pending = false;
            if (s_sidetone_vol_max == 0) sidetone_discover();
            if (s_sidetone_vol_max != 0) sidetone_read();
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        /* The write, which ends in MU; + the IQ handshake - so like the CW
         * profile it goes ahead of the routine maintainers and nothing else
         * should be half-done around it. */
        if (sidetone_apply_pending()) {
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        /* T144: same lazy-once-per-open discovery as sidetone above - no
         * range to discover first (the list is fixed), so just read both
         * halves straight away. */
        if (s_qsk_query_pending) {
            s_qsk_query_pending = false;
            qsk_read();
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        if (qsk_apply_pending()) {
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        uint32_t cwbw = s_pending_cw_passband;
        if (cwbw != 0) {
            s_pending_cw_passband = 0;
            char mm[32];
            int n = snprintf(mm, sizeof(mm), "MMCW|CW passband=%lu;", (unsigned long)cwbw);
            esp_err_t e = cat_tx(mm, n, 200);
            ESP_LOGI(TAG, "CW passband -> %lu Hz (%s)", (unsigned long)cwbw,
                     e == ESP_OK ? "ok" : "fail");
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        /* An operator-requested CW profile (#359). Ahead of the routine
         * maintainers because it is a deliberate action that was asked for and
         * is waiting, and it ends with MU; + the IQ handshake - so nothing else
         * should be half-done around it. */
        if (cw_profile_apply_pending()) {
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        /* F36: the send speed goes to the radio BEFORE the chunk, and the
         * paddle speed goes back after the last character. */
        {
            int64_t now = esp_timer_get_time();
            portENTER_CRITICAL(&s_cw_send_mux);
            bool waiting = cw_txq_queued(&s_cw_txq) > 0 && !s_cw_txq.in_flight;
            bool busy    = cw_txq_busy(&s_cw_txq);
            portEXIT_CRITICAL(&s_cw_send_mux);
            if (s_cw_tx_remaining > 0 && now - s_tb_rx_us < 3000000) busy = true;
            bool was_over = s_cw_speed.over;
            int ks = waiting
                ? cw_speed_before_send(&s_cw_speed, s_keyer_wpm, settings_get_cw_send_wpm())
                : cw_speed_poll(&s_cw_speed, busy, now);
            if (ks >= 0) {
                /* Saved before the radio is changed, so a restart in between
                 * still knows the paddle speed. */
                if (s_cw_speed.over && !was_over)
                    settings_set_cw_ks_restore((uint8_t)(s_cw_speed.key_wpm + 1));
                char cmd[16];
                int n = snprintf(cmd, sizeof cmd, "KS%03u;", (unsigned)ks);
                esp_err_t err = cat_tx(cmd, (size_t)n, 200);
                ESP_LOGI(TAG, "Keyer speed for send -> %s (%s)", cmd, err == ESP_OK ? "ok" : "fail");
                if (!s_cw_speed.over) {                 /* that was the restore */
                    if (err == ESP_OK) {
                        s_keyer_wpm = ks;
                        settings_set_cw_ks_restore(0);
                        s_keyer_query_pending = true;
                    } else {
                        s_cw_speed.over = true;         /* try again */
                        s_cw_speed.idle_us = 0;
                    }
                } else if (err != ESP_OK && !was_over) {
                    s_cw_speed.over = false;            /* nothing changed */
                    settings_set_cw_ks_restore(0);
                }
                vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
                if (err == ESP_OK) continue;
            }
        }
        // CW page: drain a staged KY message ("KY <text>;" - the radio does the
        // keying), a keyer-speed set/query, and, while the page is visible,
        // poll TB; at ~1 Hz for the QMX's decoded-CW buffer + KY TX progress.
        {
            char msg[CW_TXQ_MAX_CHUNK + 1];
            msg[0] = '\0';
            portENTER_CRITICAL(&s_cw_send_mux);
            int took = cw_txq_take(&s_cw_txq, esp_timer_get_time(), msg, sizeof(msg));
            portEXIT_CRITICAL(&s_cw_send_mux);
            if (took < 0) {
                /* No TB answer for the whole stall window after a send: the
                 * poll or the link is gone. The queue was DROPPED - sending more
                 * into a radio we cannot see is the wrong way to fail. */
                ESP_LOGW(TAG, "CW queue dropped - no TB reply after the last send");
                ui_toast("CW: radio stopped answering - queued text dropped");
                msg[0] = '\0';
            }
            /* ⛔ THE BAND GUARD, BEFORE EITHER KY FORM BELOW (T48).
             *
             * KY keys the radio's own keyer: RF on the TX frequency for as long
             * as the text takes. tools/check_tx_guard.py said "this firmware
             * never keys CW", which was true when it was written and false from
             * the day the CW page shipped - so the one internal path that keys
             * CW had no band check, while the raw-CAT door (cat_keying_cmds.c)
             * had guarded KY since 2026-10-22. Found 2026-11-10 while adding
             * type-ahead. The tune clamp keeps the CW page's DIAL in the CW
             * segment, but the dial can be moved on the radio's own knob, and a
             * clamp on tuning is not a check on transmitting.
             *
             * The emitted RF is the dial, or dial + the CW TX offset when
             * cw_split_maintain() has engaged split. Both ends are checked, so
             * the answer does not depend on whether split has landed yet. An
             * unknown dial refuses, as the raw door does. */
            if (msg[0]) {
                uint32_t dial = s_last_freq_hz;
                int32_t  off  = (int32_t)settings_get_cw_tx_offset_hz();
                uint32_t a = dial, b = (uint32_t)((int32_t)dial + off);
                uint32_t lo = a < b ? a : b, hi = a < b ? b : a;
                char why[96];
                bool ok = dial != 0;
                if (!ok) snprintf(why, sizeof why, "the dial is not known yet");
                else     ok = tx_band_guard_allows(lo, hi, "CW send", why, sizeof why);
                if (!ok) {
                    int dropped = cat_cw_send_cancel();
                    portENTER_CRITICAL(&s_cw_send_mux);
                    cw_txq_abort_flight(&s_cw_txq);
                    portEXIT_CRITICAL(&s_cw_send_mux);
                    ESP_LOGW(TAG, "CW send REFUSED at %lu-%lu Hz: %s ('%s' + %d queued dropped)",
                             (unsigned long)lo, (unsigned long)hi, why, msg, dropped);
                    char t[128];
                    snprintf(t, sizeof t, "CW not sent: %s", why);
                    ui_toast(t);
                    msg[0] = '\0';
                }
            }
            char ky[112];
            ky[0] = '\0';
            if (msg[0]) {
                if (s_ky_ts480_compat) {
                    // TS480-compat FORMAT PROBE (2026-08-04). The manual says
                    // "KY followed by a space, followed by the message" AND
                    // "a fixed 24-character length" - ambiguous about whether
                    // that space is part of the 24. Sending it as EXTRA (25
                    // chars after KY) is rejected with ?; even on a
                    // freshly-power-cycled radio with a guaranteed-empty
                    // buffer, so try the two remaining readings back to back
                    // and let the radio pick: whichever does NOT answer ?; is
                    // the right frame. Safe to fire both - practice mode puts
                    // nothing on air, and a rejected command is "canceled" by
                    // the radio so it cannot pollute the buffer.
                    //   V2: space IS the first of the 24  -> "KY" + " " + 23
                    //   V3: no leading space at all       -> "KY" + 24
                    // Only the first 23/24 chars are probed; chunking for
                    // longer messages comes back once the frame is known.
                    struct { const char *tag; bool lead_space; } variants[] = {
                        { "V2 space-in-24", true },
                        { "V3 no-space",    false },
                    };
                    for (int v = 0; v < 2; v++) {
                        char field[CAT_KY_TS480_LEN + 1];
                        memset(field, ' ', CAT_KY_TS480_LEN);
                        field[CAT_KY_TS480_LEN] = '\0';
                        size_t lead = variants[v].lead_space ? 1 : 0;
                        size_t room = CAT_KY_TS480_LEN - lead;
                        size_t n = strlen(msg);
                        if (n > room) n = room;
                        memcpy(field + lead, msg, n);
                        snprintf(ky, sizeof(ky), "KY%s;", field);
                        tx_hist_note(ky, strlen(ky));
                        esp_err_t e = cdc_acm_host_data_tx_blocking(
                            s_cdc_dev, (const uint8_t *)ky, strlen(ky), 200);
                        ESP_LOGI(TAG, "CW send [TS480 %s len=%u] -> '%s' (%s)",
                                 variants[v].tag, (unsigned)strlen(ky), ky,
                                 e == ESP_OK ? "ok" : "fail");
                        vTaskDelay(pdMS_TO_TICKS(800));
                    }
                    tx_hist_note("KY;", 3);
                    cdc_acm_host_data_tx_blocking(s_cdc_dev, (const uint8_t *)"KY;", 3, 200);
                    vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
                    continue;
                }
                snprintf(ky, sizeof(ky), "KY %s;", msg);
            }
            if (ky[0]) {
                tx_hist_note(ky, strlen(ky));
                esp_err_t e = cdc_acm_host_data_tx_blocking(s_cdc_dev, (const uint8_t *)ky,
                                                            strlen(ky), 200);
                ESP_LOGI(TAG, "CW send -> %s (%s)", ky, e == ESP_OK ? "ok" : "fail");
                if (e != ESP_OK) {
                    /* Never reached the radio: there is nothing in flight to
                     * wait for, and the rest of the queue is dropped rather than
                     * sent with a hole in it. */
                    int dropped = cat_cw_send_cancel();
                    portENTER_CRITICAL(&s_cw_send_mux);
                    cw_txq_abort_flight(&s_cw_txq);
                    portEXIT_CRITICAL(&s_cw_send_mux);
                    if (dropped) ui_toast("CW send failed - queued text dropped");
                }
                // One KY; readback 300 ms after the send. Deliberately NOT a
                // drain probe any more: the 2026-08-04 baseline experiment
                // (poll KY; on an IDLE radio) showed an idle QMX answers
                // KY0 - so KY0 is the IDLE state on this firmware, NOT
                // "sending in progress" as the non-compat manual text
                // implies. The only informative reading is the KY1 that the
                // SET itself returns (the buffer accepted the characters).
                // Keeping one cheap query documents that in the diag log;
                // polling it repeatedly proved nothing and blocked the
                // FA/MD/FW poll for its duration.
                if (e == ESP_OK) {
                    vTaskDelay(pdMS_TO_TICKS(300));
                    tx_hist_note("KY;", 3);
                    cdc_acm_host_data_tx_blocking(s_cdc_dev, (const uint8_t *)"KY;", 3, 200);
                }
                vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
                continue;
            }
        }
        /* ⛔ THE BRANCH'S SECOND KS PIPELINE IS DELETED HERE - MERGE 2026-10-19.
         * feat/cw-page had its own keyer-speed state, setter and sender; main
         * landed one for everyone (s_pending_keyer_p1, served earlier in this
         * loop). Both survived the merge, so the speed would have been sent
         * down two paths. Main's is kept - it is the one with the no-clamp
         * reasoning - and this block, its two state variables and its three
         * duplicate definitions are gone. Same rule as the TB; poll note
         * below: when a merge moves logic, the original goes with it. */
        /* ⛔ THE CW PAGE'S OWN 1 Hz TB; POLL IS DELETED HERE - MERGE, 2026-09-10.
         *
         * feat/cw-page polled TB; itself whenever the page was visible. v1.11.1
         * then landed decoded CW for everyone, with its own TB; poll in the
         * round-robin below at 2/s (TB_POLL_MIN_US), always on. Merging the two
         * branches put BOTH on the link - and that is not merely redundant, it
         * is wrong: CLAUDE.md records that the radio's decode buffer is 40
         * characters and NOT circular ("simply discards any new incoming
         * characters"), and a TB; read DRAINS it. Two independent readers
         * therefore split the stream between them and neither sees whole text,
         * with the loss silent.
         *
         * The round-robin poll is the superset - faster, unconditional, and it
         * feeds cw_decode.c's single wrap-around line model that the Tab5 page
         * and the browser both render. s_cw_poll_active is left in place: it
         * still gates the page's other CW traffic, and nothing reads TB through
         * it any more. */
        // Keep the CW transmit offset in step with wherever we are listening.
        // Cheap when there is nothing to do: it only writes when the frequency
        // moved, the mode changed, or the 30 s re-assert is due.
        if (cw_split_maintain()) {
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        // Keep the CW offset we compensate the display by in step with the radio.
        // Lazy (5 s) and CW-only, so it costs nothing in any other mode. #165.
        if (cw_offset_refresh()) {
            vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
            continue;
        }
        // Phase 5.10G: 3-way rotation FA / MD / FW (passband width). A 4th
        // phase (PC;SW;) is added while cat_tune_poll_set_active(true) - live
        // power/SWR readout during QMX SWR Tune mode (1_04+, see
        // docs/qmx-1_04-cat-comparison.md). MD; stays in rotation during Tune
        // only to keep the mode label fresh - it does NOT detect an exit: the
        // QMX answers MD; with the PRE-Tune digit for the whole time it is
        // tuning (observed here 2026-07-03, confirmed by Stan KC7XE 2026-08-09),
        // so digit 8 never comes back and tune_modal.c owns the session state.
        // While an SSB filter is pinned and we're in USB/LSB, skip FW; - the
        // QMX reverts the live filter whenever the filter is read back.
        bool in_ssb = (s_last_mode_digit == '1' || s_last_mode_digit == '2');
        bool skip_fw = (s_ssb_bw_pinned != 0 && in_ssb);
        bool tune_poll = s_tune_poll_active;
        // TB; - decoded CW straight out of the radio's own decoder (Uwe DL8UG).
        //
        // CW/CW-R only, so it costs nothing in any other mode, and NOT while
        // Tune is running (that rotation is already carrying PC;SW; against a
        // transmitting radio, and there is no CW to decode mid-tune).
        //
        // ⛔ This has to keep a STEADY cadence, not be read on demand: the
        // radio's decode buffer is 40 characters and is NOT circular - the CAT
        // manual says it "simply discards any new incoming characters" once
        // full. At 20 WPM that is about 24 seconds, and anything lost there is
        // lost silently. A 4th phase at CAT_POLL_INTERVAL_MS reads it several
        // times a second, which is far inside that.
        //
        // No firmware gate: TB is in the 1_03 CAT manual as well as 1_04.
        bool in_cw = (s_last_mode_digit == '3' || s_last_mode_digit == '7');
        bool cw_poll = (in_cw && !tune_poll);
        int n_phases = tune_poll ? 4 : (cw_poll ? 4 : 3);
        const char *cmd;
        size_t cmd_len;
        switch (phase) {
            case 0:  cmd = "FA;"; cmd_len = 3; break;
            case 1:  cmd = "MD;"; cmd_len = 3; break;
            case 2:  cmd = skip_fw ? NULL : "FW;"; cmd_len = 3; break;
            default: if (tune_poll) { cmd = "PC;SW;"; cmd_len = 6; }
                     else {
                         // Rate-limited to TB_POLL_MIN_US rather than running at
                         // the phase rate. The radio's 40-character buffer takes
                         // about 24 s to fill at 20 WPM, so twice a second has a
                         // ~48x margin - asking five times a second bought
                         // nothing and put needless traffic on the CAT link.
                         int64_t now_tb = esp_timer_get_time();
                         if (now_tb - s_last_tb_us >= TB_POLL_MIN_US) {
                             s_last_tb_us = now_tb; cmd = "TB;"; cmd_len = 3;
                         } else if (now_tb - s_last_txpoll_us >= CAT_TX_POLL_US) {
                             /* T129: who is transmitting - see tx_sense_note().
                              * Only reachable in CW (this phase exists only
                              * when cw_poll), where KD; is understood. */
                             s_last_txpoll_us = now_tb; cmd = "KD;SW;"; cmd_len = 6;
                         } else {
                             cmd = NULL;
                         }
                     }
                     break;
        }
        if (cmd != NULL) {
            // Diagnostic: don't log every poll TX (FA/MD/FW every ~50ms swamps
            // the ring). Emit a heartbeat every 10s so the log shows polling is
            // alive; the de-duplicated RX side (diag_log_rx) shows actual value
            // changes, and one-off writes (Sent:/SSB filter->/raw cmd) log fully.
            if (diag_log_enabled()) {
                uint64_t hb = esp_timer_get_time();
                if (hb - s_diag_poll_hb_us > 60000000ULL) {   // 60 s, was 10 s (log audit 2026-09-13)
                    s_diag_poll_hb_us = hb;
                    ESP_LOGI(TAG, "poll heartbeat: FA/MD/FW cycling @ %dms (freq=%luHz mode=%s)",
                             CAT_POLL_INTERVAL_MS, (unsigned long)s_last_freq_hz, cat_get_mode_str());
                }
            }
            esp_err_t err = cat_tx(cmd, cmd_len, 200);
            if (err != ESP_OK) {
                // A CDC TX failure burst must NEVER permanently kill the poll
                // task. Root-caused 2026-07-10 (serial-log proven): opening any
                // full-screen modal reliably injures the CDC link ~150-250ms
                // later (every USB timeout in a capture followed a modal open,
                // 4/4). Usually one transfer fails and the next recovers; but
                // the old "20 consecutive fails -> break" heuristic could fire
                // on a longer burst and EXIT the poll for the whole session -
                // which froze cat_get_frequency() AND, once the poll stopped
                // draining the link, cascaded into a full USB-host wedge
                // (CAT + audio dead, frozen screen, power-cycle only).
                //
                // A REAL disconnect is signalled independently: the EVT_DEV_GONE
                // handler NULLs s_cdc_dev, which ends this loop via its while
                // condition. So we no longer self-exit on a failure count at
                // all - we just keep retrying this phase until either the link
                // recovers (next TX succeeds, poll_fail resets) or a genuine
                // disconnect tears us down. After a sustained run we back the
                // retry cadence off from 50ms to 500ms so a truly-gone radio
                // (QMX power-cycle often fires NO disconnect event on this
                // board - see audio.c) doesn't spin the CPU or flood the log.
                poll_fail++;
                if (poll_fail == 1 || (poll_fail % 20) == 0) {
                    ESP_LOGW(TAG, "%s send fail: 0x%x (%d consecutive) — retrying, waiting for link to recover",
                             cmd, err, poll_fail);
                }
                int backoff_ms = (poll_fail > 20) ? 500 : CAT_POLL_INTERVAL_MS;
                vTaskDelay(pdMS_TO_TICKS(backoff_ms));
                continue;  // retry this phase; never break on failure count
            }
            if (poll_fail > 0) {
                ESP_LOGI(TAG, "CAT link recovered after %d consecutive failures", poll_fail);
                poll_fail = 0;
            }

            // ⛔ #146: THE RADIO MAY STILL BE KEYED. A stop command was lost
            // during a burst, so re-assert RX; now - this send just succeeded,
            // which is the proof the pipe works again.
            //
            // Roy KI0ER's log, 2026-08-19, is exactly this and shows why a
            // retry inside the burst is not enough on its own:
            //     2126834  send failed (0x10c): TA0;
            //     2126866  send failed (0x10c): RX;
            //     2126879  TX burst complete          <- radio still keyed
            //     2128963  CAT link recovered after 22 consecutive failures
            // The link came back about TWO SECONDS after the burst gave up, and
            // nothing ever re-sent RX;. His QMX transmitted until he power-
            // cycled it. The burst-local retry covers a brief hiccup; this
            // covers the case where the pipe is dead for longer than the burst
            // is willing to wait, which is the one that actually bit.
            if (s_force_rx_pending) {
                if (cat_send_raw_cmd("RX;") == ESP_OK) {
                    s_force_rx_pending = false;
                    ESP_LOGW(TAG, "RX; re-asserted after a lost stop command - "
                                  "radio is back in receive");
                } else {
                    ESP_LOGW(TAG, "RX; re-assert still failing - radio may be transmitting");
                }
            }
        }
        phase = (phase + 1) % n_phases;
        vTaskDelay(pdMS_TO_TICKS(CAT_POLL_INTERVAL_MS));
    }
    ESP_LOGI(TAG, "Poll task exiting");
    s_poll_task = NULL;
    vTaskDelete(NULL);
}

/* ⭐ PUT THE RADIO BACK WHERE THE BAND SCAN FOUND IT. Same contract as
 * qmx_term.c's restore, and written the same way round: only act if it actually
 * moved, so a radio the menus left alone is never written to.
 *
 * Sent directly rather than via cat_set_frequency_forced() / cat_request_mode():
 * both of those route through poll_task, which does not exist yet at this point
 * in link-up. The blocking write is the same one the scan itself uses, so if the
 * scan could talk to the radio, so can this.
 *
 * ⛔ THE DECISION IS IN util/cat_restore.c, NOT HERE, because this branch cannot
 * be reached on the bench: the band menus do not move this QMX's dial, so
 * frequency and mode read identical before and after and nothing is ever
 * restored. The save half is proven on hardware; this half is proven by
 * test/cat_restore_harness.c and by the deliberate entry point below.
 *
 * ⚠ The WRITES have still never gone out after a real scan. */
static void band_scan_restore(uint32_t pre_freq, char pre_mode_digit)
{
    const cat_restore_plan_t plan =
        cat_restore_plan(pre_freq, pre_mode_digit, s_last_freq_hz, s_last_mode_digit);

    if (plan.send_freq) {
        char fa[20];
        snprintf(fa, sizeof(fa), "FA%011lu;", (unsigned long)plan.freq_hz);
        ESP_LOGW(TAG, "the band scan left the radio on %lu Hz - restoring %lu Hz",
                 (unsigned long)s_last_freq_hz, (unsigned long)plan.freq_hz);
        if (cat_tx(fa, strlen(fa), 200) == ESP_OK) {
            s_last_freq_hz = plan.freq_hz;
            ui_update_frequency(plan.freq_hz);
        } else {
            ESP_LOGW(TAG, "restore of %lu Hz could not be sent", (unsigned long)plan.freq_hz);
        }
    }

    if (plan.send_mode) {
        char md[8];
        snprintf(md, sizeof(md), "MD%c;", plan.mode_digit);
        ESP_LOGW(TAG, "the band scan left the radio in mode '%c' - restoring '%c'",
                 s_last_mode_digit ? s_last_mode_digit : '?', plan.mode_digit);
        if (cat_tx(md, strlen(md), 200) != ESP_OK)
            ESP_LOGW(TAG, "restore of mode '%c' could not be sent", plan.mode_digit);
    }
}

/* ⛔ DELIBERATE TEST ENTRY POINT - the only way this restore has ever run.
 *
 * The bench QMX's band menus leave the dial where it was, so the restore branch
 * is unreachable here no matter how many link-ups are watched. This runs the
 * REAL function with a "where it was" the caller supplies, so a known-wrong
 * value makes the radio move and the FA;/MD; writes can be seen on the dial and
 * in the log. It does not simulate the restore - it IS the restore.
 *
 * POST /api/cmd {"action":"band_scan_restore_test","hz":<Hz>,"mode":"<digit>"}
 *
 * Nothing calls it in normal operation. It sends no TX and touches only VFO A
 * and the mode. */
void cat_band_scan_restore_test(uint32_t pre_freq, char pre_mode_digit)
{
    if (!s_cdc_dev) {
        ESP_LOGW(TAG, "restore test: no CAT link");
        return;
    }
    ESP_LOGW(TAG, "restore test: pretending the scan found %lu Hz mode '%c' "
                  "(radio now reads %lu Hz mode '%c')",
             (unsigned long)pre_freq,
             (pre_mode_digit >= '1' && pre_mode_digit <= '9') ? pre_mode_digit : '?',
             (unsigned long)s_last_freq_hz,
             s_last_mode_digit ? s_last_mode_digit : '?');
    band_scan_restore(pre_freq, pre_mode_digit);
}

static void link_task(void *arg)
{
    while (1) {
        esp_err_t err = try_open_qmx();
        if (err == ESP_OK) {
            s_rx_len = 0;
            s_last_freq_hz = 0;
            s_last_mode_digit = 0;
            // Phase 5.10J: enable QMX IQ mode for this session. Q9 1; is
            // session-only (not written to EEPROM), so the user's normal
            // QMX state is restored automatically on disconnect/power-cycle.
            //
            // Retried up to IQ_MODE_MAX_ATTEMPTS times: a field report (Dirk
            // DK7CVD, 2026-06-30) showed the single-shot handshake silently
            // leaving IQ mode off on a real connect (Q9; readback timed out -
            // "(no response)"), which is indistinguishable from a transient
            // USB/CDC hiccup right after enumeration. Without IQ mode the QMX
            // streams plain (non-IQ) audio: the panadapter shows the signal
            // shifted/mirrored, tunable across the whole 48 kHz window with
            // the VFO knob, audio only present once retuned back into range -
            // exactly Dirk's symptom. Previously this only logged a warning
            // and gave up, silently degrading the session until a manual QMX
            // power-cycle. If all attempts fail, s_iq_mode_confirmed stays
            // false and ui_set_iq_mode_warning() raises a persistent on-screen
            // banner so the user isn't left guessing why the spectrum looks
            // wrong.
            /* ⛔ USED TO DROP THE OWED PA-VOLTAGE RECORD HERE, UNCONFIRMED, on
             * the theory that "an MM Set does not survive a QMX power cycle
             * (measured 2026-08-29 - set 11.5, power cycle, reads 15.0)" - so
             * the radio must have already restored itself and the record was
             * stale. That measurement is now directly contradicted:
             * hardware-confirmed 2026-09-14 (Steffen OZ1LAV), three separate
             * times in one session, a value set over raw CAT (12.0 V) SURVIVED
             * a genuine QMX power cycle every time, confirmed by CAT read-back
             * afterwards. Whatever the 2026-08-29 test actually measured, this
             * blanket assumption does not hold now, on this firmware.
             *
             * And even if it sometimes does hold, guessing here was never
             * necessary - wspr_pa_guard_reclaim_on_link() (poll_task, moments
             * after this runs) already does the verified version: it asks the
             * radio what it currently reads and only acts on the answer,
             * never assumes one. This line ran FIRST (link_task starts before
             * poll_task exists) and cleared the record before that verified
             * check ever got a chance to see it - silently defeating it every
             * single time, which is why an earlier fix to
             * wspr_pa_guard_reclaim_on_link() alone could never have been
             * enough on its own. Dropped rather than fixed in place: there is
             * nothing this line needs to decide that the reclaim function
             * does not already decide correctly a few lines of execution
             * later. */
            s_pa_voltage_x10 = -1;          /* re-read; do not trust the old one */

            /* ⛔ PUT THE RADIO IN RECEIVE BEFORE ANYTHING ELSE.
             *
             * cat_usb_shutdown() sends exactly this on the way OUT, and until
             * 2026-10-14 nothing sent it on the way IN. That asymmetry is a
             * real exposure: if the Tab5 restarts while the radio is keyed -
             * a watchdog reset mid-burst, a power blip, the operator pulling
             * the plug on a wedged unit - the panadapter reconnects to a
             * TRANSMITTING radio and leaves it transmitting. Nothing in the
             * poll loop ever un-keys a radio it did not key itself, because
             * s_force_rx_pending lives in RAM and a reset clears it.
             *
             * Bryan N0LUF, 2026-10-14: a watchdog reset 45.8 s into a 110.6 s
             * WSPR burst. RX; was never sent and his QMX transmitted until he
             * found it hours later.
             *
             * ⚠ THIS DOES NOT FIX THAT CASE AND MUST NOT BE SOLD AS DOING SO.
             * His radio's USB had wedged (#74), so link-up never happened and
             * this line would never have run. It closes the window where the
             * link DOES come back - a reset the radio survives, or a replug -
             * and nothing more. Nothing on the Tab5 can guarantee the radio
             * stops when the Tab5 itself is the thing that died.
             *
             * Safe unconditionally: TA0; sets the transmit-audio tone to zero
             * and RX; is the state the radio is already in on a normal link-up,
             * so this is a no-op on every healthy connection. Best-effort - a
             * failure here is reported and the poll task's own force-RX path
             * remains for the in-session case. */
            {
                const char *rxcmd = "TA0;RX;";
                esp_err_t rxerr = cat_tx(rxcmd, strlen(rxcmd), 200);
                if (rxerr == ESP_OK)
                    ESP_LOGI(TAG, "link-up: asserted receive (TA0;RX;) - a radio left "
                                  "keyed by a Tab5 restart is now in receive");
                else
                    ESP_LOGW(TAG, "link-up: could not assert receive (0x%x) - if the radio "
                                  "was left transmitting it may still be", rxerr);
            }

            s_iq_recheck_at_us = 0;      /* a new link: re-checks owed to the old one are void */
            s_iq_rechecks_done = 0;
            iq_mode_handshake(4);
            /* The radio's own CW filter set, once, here (Uwe DL8UG - #350).
             * Link-up rather than polled: eight round trips is a lot to repeat,
             * and the CAT link is the last thing on this board that wants extra
             * work. It runs on link_task, which owns the pipe before the poll
             * task starts, so it cannot interleave with FA/MD/FW. */
            cw_filters_read();
            /* T139: the sidetone pair, same reasoning and the same task, but
             * reset FIRST. These three describe THIS radio, and a reconnect
             * can be a different one - leaving a discovered range or a last
             * known level behind would have the drawer describing a radio that
             * is no longer on the bus. */
            s_sidetone_vol_max = 0;
            s_sidetone_vol     = -1;
            s_sidetone_abs     = -1;
            sidetone_discover();
            if (s_sidetone_vol_max != 0) sidetone_read();
            // Disable QMX VOX for this session (Q3 0;). The panadapter keys the
            // radio purely over CAT (TX;/TA;/RX;), never with transmit audio, so
            // VOX serves no purpose here. It is disabled defensively: with VOX on
            // AND the QMX's SSB TX input set to the USB sound card, stray audio on
            // the USB-audio OUT endpoint could key the radio - we never open that
            // endpoint, but disabling VOX removes the hazard entirely. Users
            // coming from audio-VOX FT8 apps (e.g. iFTX on iOS) typically have VOX
            // ON, so this flips the setting they'd otherwise have to change by
            // hand. Like Q9, Q3 is session-only (not written to EEPROM), so their
            // saved VOX preference is restored on the next QMX power-cycle.
            //
            // Best-effort, unlike the IQ-mode handshake: a failure to disable VOX
            // is non-critical (VOX-on can't misfire while we never feed TX audio),
            // so there is no on-screen warning - just a couple of retries and a
            // log line recording the state seen.
            {
                s_vox_disabled = false;
                const int VOX_MAX_ATTEMPTS = 3;
                for (int attempt = 1; attempt <= VOX_MAX_ATTEMPTS; attempt++) {
                    const char *vox_off = "Q3 0;";
                    esp_err_t terr = cat_tx(vox_off, 5, 200);
                    if (terr != ESP_OK) {
                        ESP_LOGW(TAG, "Failed to send VOX-off (Q3 0;) attempt %d/%d: 0x%x",
                                 attempt, VOX_MAX_ATTEMPTS, terr);
                    }
                    // Same asynchronous write-echo hazard as Q9: the QMX echoes
                    // the write back ("Q30;"), which would otherwise be misread as
                    // the Q3; query response. Wait for the echo, then flush and
                    // send the real query.
                    vTaskDelay(pdMS_TO_TICKS(150));
                    s_q3_resp_len = 0;
                    const char *vox_q = "Q3;";
                    esp_err_t qerr = cat_tx(vox_q, strlen(vox_q), 200);
                    if (qerr == ESP_OK) {
                        for (int w = 0; w < 20 && s_q3_resp_len == 0; w++) {
                            vTaskDelay(pdMS_TO_TICKS(20));
                        }
                        if (s_q3_resp_len >= 3 && s_q3_resp[2] == '0') {
                            ESP_LOGI(TAG, "QMX VOX confirmed OFF (%s) on attempt %d/%d",
                                     s_q3_resp, attempt, VOX_MAX_ATTEMPTS);
                            s_vox_disabled = true;
                            break;
                        } else {
                            ESP_LOGW(TAG, "QMX VOX not yet OFF (attempt %d/%d, raw='%s')",
                                     attempt, VOX_MAX_ATTEMPTS,
                                     s_q3_resp_len ? s_q3_resp : "(no response)");
                        }
                    } else {
                        ESP_LOGW(TAG, "Failed to query QMX VOX state (attempt %d/%d): 0x%x",
                                 attempt, VOX_MAX_ATTEMPTS, qerr);
                    }
                    if (attempt < VOX_MAX_ATTEMPTS) {
                        vTaskDelay(pdMS_TO_TICKS(200));
                    }
                }
                if (!s_vox_disabled) {
                    ESP_LOGW(TAG, "QMX VOX not confirmed OFF after %d attempts — "
                             "harmless for panadapter use (we key via CAT, not audio), "
                             "but disable VOX on the QMX if it keys unexpectedly",
                             VOX_MAX_ATTEMPTS);
                }
            }
            // One-shot inline FA/MD/FW round-trip right after link-up, so
            // the top-bar Band/Mode/BW labels populate immediately instead
            // of waiting for the CW-offset query + band-table scan below
            // (7-10+ seconds) to finish before poll_task gets a chance to
            // run. process_cat_message() (called via handle_rx) updates the
            // UI directly as each response arrives.
            {
                static const char *const warmup_cmds[] = { "FA;", "MD;", "FW;" };
                for (size_t wi = 0; wi < sizeof(warmup_cmds) / sizeof(warmup_cmds[0]); wi++) {
                    const char *cmd = warmup_cmds[wi];
                    esp_err_t werr = cat_tx(cmd, strlen(cmd), 200);
                    if (werr != ESP_OK) {
                        ESP_LOGW(TAG, "Warmup %s send failed: 0x%x", cmd, werr);
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
            }

            // Query QMX firmware version once (VN; -> "VN<ver>QMX;"). Useful
            // for diagnostics and bug reports — different QMX firmware behaves
            // differently (IQ output, TA TX, MMSSB filter tokens).
            {
                const char *vn_q = "VN;";
                uint32_t vn_before = s_vn_answers;
                esp_err_t verr = cat_tx(vn_q, strlen(vn_q), 200);
                if (verr == ESP_OK) {
                    /* Wait for the ANSWER, not a fixed 100 ms: the UI; gate
                     * below reads the version this reply sets. Randy N4OPI,
                     * 11-29: his 1_04_015 answered VN; after ~500 ms, the gate
                     * saw no version and logged "predates UI;", so his radio
                     * was never identified. Up to 1.5 s, then carry on. */
                    for (int wi = 0; wi < 75 && s_vn_answers == vn_before; wi++)
                        vTaskDelay(pdMS_TO_TICKS(20));
                    if (s_vn_answers == vn_before)
                        ESP_LOGW(TAG, "VN; not answered in 1.5 s - firmware version unknown for now");
                } else {
                    ESP_LOGW(TAG, "Failed to query firmware version (VN): 0x%x", verr);
                }
            }

            /* WHICH radio is this? UI; (1_04_003+) returns the STM32's unique
             * id, and settings_radio_identity_changed() uses it to park this
             * radio's power calibration and check out the attached one's - see
             * settings.h. Sent right after VN; because the gate depends on the
             * version that reply just established.
             *
             * ⚠ Gated, not merely attempted: on 1_03 an unknown command is
             * answered "?;" and this file already records that a stray reply
             * can be read as another command's. Nothing is lost by not asking
             * - an unidentifiable radio keeps today's behaviour. */
            if (cat_qmx_fw_at_least(1, 4, 3)) {
                const char *ui_q = "UI;";
                esp_err_t uerr = cat_tx(ui_q, strlen(ui_q), 200);
                if (uerr == ESP_OK) vTaskDelay(pdMS_TO_TICKS(100));  /* handled in process_cat_message */
                else ESP_LOGW(TAG, "Failed to query unique id (UI): 0x%x", uerr);
            } else {
                ESP_LOGI(TAG, "QMX firmware predates UI; - cannot tell one radio "
                              "from another, power calibration stays per-band only");
            }

            // Read CW offset from QMX menu (session value, EEPROM-persisted on QMX side)
            {
                const char *cw_q = "MMCW|CW offset;";
                /* Clear, then wait for THIS answer (up to 1.5 s). A fixed 100 ms
                 * read whatever MM reply was last - Randy N4OPI 11-29: "CW
                 * offset out of range (4)" from an older reply, and the real
                 * MM700; arrived 0.4 s later and became the GPS source answer. */
                s_mm_resp_len = 0;
                esp_err_t cerr = cat_tx(cw_q, strlen(cw_q), 200);
                if (cerr == ESP_OK) {
                    for (int wi = 0; wi < 75 && s_mm_resp_len == 0; wi++)
                        vTaskDelay(pdMS_TO_TICKS(20));
                    // Response is in s_mm_resp — parse MMnnn;
                    if (s_mm_resp_len >= 4 && strncmp(s_mm_resp, "MM", 2) == 0) {
                        int val = atoi(s_mm_resp + 2);
                        // 500-950, the radio's real range - this used to be 600-800,
                        // which would have thrown away a QMX genuinely set to 550 or
                        // 900 and silently substituted 700.
                        if (val >= CW_CENTER_MIN_HZ && val <= CW_CENTER_MAX_HZ) {
                            s_cw_offset_hz = val;
                            ESP_LOGI(TAG, "QMX CW offset: %d Hz", s_cw_offset_hz);
                            // THE RADIO'S VALUE WINS. Our stored one was pushed at
                            // ~4.5 s of boot, ~13 s before this link exists, so that
                            // write never reached anything - the two numbers have
                            // been free to disagree for the whole session, which is
                            // what Roy KI0ER reported as the Tab5 "resetting to 700".
                            // With the QMX's default Auto-offset/tone=YES, CW offset
                            // and CW centre track each other, so this is the centre.
                            ui_seed_cw_pitch_hz((uint16_t)val);
                        } else {
                            ESP_LOGW(TAG, "CW offset out of range (%d), using 700", val);
                        }
                    } else {
                        ESP_LOGW(TAG, "No valid MM response for CW offset, using 700");
                    }
                    s_rx_len = 0;
                } else {
                    ESP_LOGW(TAG, "Failed to query CW offset: 0x%x", cerr);
                }
            }

            /* ⭐ MAKE SURE THE RADIO RECEIVES ON VFO A, because everything this
             * firmware does assumes it. We poll "FA;" and write "FA<freq>;", both of
             * which are VFO A only.
             *
             * Markus DL8MBY, first day with a Tab5 and a QMX+: his radio was on
             * VFO B, and the failure is a nasty one because it is PARTIAL. Band
             * select still worked and the Tab5's display looked right, so CAT was
             * plainly connected - but the frequency never changed on the radio and
             * the receive frequency did not move, because we were writing a VFO he
             * was not listening to. He worked it out himself and then had to ask
             * whether it was his own misconfiguration. It was not.
             *
             * "As the VFO indicator is very small in the QMX+ display this could be
             * easy overseen especially with my old eyes." Quite - and nothing in the
             * Tab5 said a word about it.
             *
             * FR selects the radio's three-state VFO Mode (its CAT manual: "0, 1, 2
             * correspond to VFO A, VFO B or Split respectively"). We ASK first so we
             * can tell the operator what it was, then set A only if it needs it.
             *
             * ⚠ FR only - deliberately NOT FT or SP. An operator running their own
             * split receives on A and transmits on B, which works perfectly well
             * with the panadapter; clearing FT/SP would break that for no reason.
             * The same restraint the CW-offset maintainer already observes: do not
             * undo a split we did not engage. */
            {
                s_rx_vfo_mode = -1;
                cat_tx("FR;", 3, 200);
                /* 1.5 s, not 200 ms: Randy's radio answered FR0; ~0.4 s late. */
                for (int wi = 0; wi < 75 && s_rx_vfo_mode < 0; wi++) {
                    vTaskDelay(pdMS_TO_TICKS(20));
                }
                if (s_rx_vfo_mode < 0) {
                    ESP_LOGW(TAG, "VFO mode: no answer to FR; - leaving the radio alone");
                } else if (s_rx_vfo_mode == 0) {
                    ESP_LOGI(TAG, "VFO mode: receiving on VFO A, as this firmware assumes");
                } else {
                    const char *was = (s_rx_vfo_mode == 1) ? "VFO B" : "Split";
                    ESP_LOGW(TAG, "VFO mode: radio was receiving on %s - the Tab5 only "
                                  "reads and writes VFO A, so nothing it did would have "
                                  "been audible. Switching to VFO A.", was);
                    cat_tx("FR0;", 4, 200);
                    vTaskDelay(pdMS_TO_TICKS(60));
                    s_rx_vfo_mode = -1;
                    cat_tx("FR;", 3, 200);
                    for (int wi = 0; wi < 10 && s_rx_vfo_mode < 0; wi++) {
                        vTaskDelay(pdMS_TO_TICKS(20));
                    }
                    /* Read back rather than trust the write - the Q9/IQ-mode lesson:
                     * a successful CDC write only proves the bytes arrived. */
                    if (s_rx_vfo_mode == 0) {
                        ESP_LOGI(TAG, "VFO mode: confirmed on VFO A now");
                    } else {
                        ESP_LOGW(TAG, "VFO mode: still reads %d after FR0; - the radio "
                                      "is not taking it", s_rx_vfo_mode);
                    }
                    ui_set_vfo_switched_notice(was);
                }
            }

            /* ⭐ ASK THE RADIO whether it has a permanently fitted GPS, instead of
             * inferring it from whether its clock agrees with ours (#174).
             *
             * The inference was wrong in a way that mattered: the Tab5 also SETS
             * that clock on a radio without GPS, so a close agreement could be our
             * own doing - see the false-UTC(GPS) quirk in CLAUDE.md. #173 stopped
             * that being believed, at the cost of a real QMX+ not re-confirming
             * until its clock is next seen unset. This closes that hole.
             *
             * "GPS source" is Paddle port (default; the only value that works on a
             * plain QMX, which must NOT have a GPS left connected - it forces
             * practice mode) or QMX+ Internal (a QLG3 fitted inside a QMX+, i.e. a
             * GPS that is always there). Verified on hardware that MM Get answers
             * bare values: MMSystem config|Real time clock; -> MMSoftware;.
             *
             * ⚠ Do NOT use "Real time clock" for this. It selects software vs
             * CR2032-backed hardware RTC, NOT GPS - checked against the 1_04_001
             * operation manual, because it looks like the obvious answer. */
            {
                /* ⚠ The FULL nested path is required, and both halves of that
                 * matter - measured, not guessed. "MMGPS & Ser. ports|GPS source;"
                 * answers "?;" because MM wants the path from the TOP-LEVEL menu,
                 * and the manual spells the submenu "Ser. Ports" while the radio
                 * itself spells it "Ser. ports". Verified on 1_04_004:
                 *   MMSystem config|GPS & Ser. ports|GPS source;  -> MMPaddle port;
                 * A useful discovery aid: appending "?" to a name resolves it, and
                 * a submenu answers with a 0|0 address (MMSystem config|GPS & Ser.
                 * ports?; -> MM0|0|...), which is how a container is told from a
                 * value. */
                const char *gq = "MMSystem config|GPS & Ser. ports|GPS source;";
                s_mm_resp_len = 0;
                esp_err_t gerr = cat_tx(gq, strlen(gq), 200);
                if (gerr == ESP_OK) {
                    /* 1.5 s, not 300 ms: Randy N4OPI 11-29 got the late CW-offset
                     * reply here ("GPS source: 700;") and his "QMX+ Internal"
                     * came 26 ms after the wait - his QLG3 went unrecognised. */
                    for (int wi = 0; wi < 75 && s_mm_resp_len == 0; wi++) {
                        vTaskDelay(pdMS_TO_TICKS(20));
                    }
                    if (s_mm_resp_len >= 3 && strncmp(s_mm_resp, "MM", 2) == 0 &&
                        strncmp(s_mm_resp, "MM?", 3) != 0) {
                        /* Match on "Internal" rather than the whole string: the
                         * exact wording is the radio's, and a menu label is a
                         * weaker thing to depend on than the word that carries the
                         * meaning. Anything else (Paddle port) means no permanent
                         * GPS, which is the safe default. */
                        s_qmx_gps_source_internal = (strstr(s_mm_resp, "Internal") != NULL);
                        s_qmx_gps_source_known    = true;
                        ESP_LOGI(TAG, "QMX GPS source: %s%s", s_mm_resp + 2,
                                 s_qmx_gps_source_internal ? "  (permanent GPS)" : "");
                    } else {
                        /* Older firmware may not have the item at all. Not an
                         * error, and not a reason to claim anything either way -
                         * but it IS an answer: this radio will never tell us, so
                         * stop deferring the time push on its account. */
                        s_qmx_gps_source_internal = false;
                        s_qmx_gps_source_known    = true;
                        ESP_LOGI(TAG, "GPS source not reported by this firmware - "
                                      "falling back to clock-agreement detection");
                    }
                    s_rx_len = 0;
                } else {
                    ESP_LOGW(TAG, "Failed to query GPS source: 0x%x", gerr);
                }
            }
            /* RADIO MENUS NEED THE SECOND USB SERIAL PORT - SET IT HERE.
             *
             * The radio menus (qmx_term.c) run on the QMX's second CDC port,
             * which exists only with "USB serial ports" = 2, and the radio
             * ships with 1. The operator (2026-12-06): the panadapter must set
             * it, not ask the user to. One EEPROM write per radio, ever: it is
             * written only when the radio answers 1.
             *
             * Measured on the operator's QMX 2026-12-06: the write is stored
             * (read back MM2;) but USB does NOT change - Windows still listed
             * one port 20 s later. The radio offers the new port only after a
             * power cycle, so the menus views say that, by this value.
             *
             * No MU; after it: the setting matters only at the next USB
             * enumeration, and MU; drops IQ mode (see the PA-voltage write). */
            {
                const char *uq = "MMSystem config|GPS & Ser. ports|USB serial ports;";
                s_qmx_usb_ports = -1;
                s_mm_resp_len = 0;
                if (cat_tx(uq, strlen(uq), 200) == ESP_OK && mm_answer_wait(150)) {
                    s_qmx_usb_ports = atoi(s_mm_resp + 2);
                    if (s_qmx_usb_ports == 1) {
                        const char *uw = "MMSystem config|GPS & Ser. ports|USB serial ports=2;";
                        cat_tx(uw, strlen(uw), 200);
                        vTaskDelay(pdMS_TO_TICKS(150));
                        s_mm_resp_len = 0;
                        if (cat_tx(uq, strlen(uq), 200) == ESP_OK && mm_answer_wait(150))
                            s_qmx_usb_ports = atoi(s_mm_resp + 2);
                        ESP_LOGW(TAG, "USB serial ports was 1 - set to 2 for the radio menus "
                                      "(read back %d); the radio offers the port after its next "
                                      "power cycle", s_qmx_usb_ports);
                    } else {
                        ESP_LOGI(TAG, "QMX USB serial ports: %d", s_qmx_usb_ports);
                    }
                } else {
                    ESP_LOGI(TAG, "USB serial ports not reported by this firmware");
                }
                s_rx_len = 0;
            }
            // Query band list from QMX band config (up to 16 slots).
            // Right after CAT link-up (especially after a cold QMX power-on)
            // the menu system can take a while to fully populate, so any
            // individual MM query can come back empty/zero even for a slot
            // that's genuinely configured. Give it time, then retry each
            // slot before treating it as a real gap.
            // This scan runs before poll_task starts, so the Band/Mode/BW
            // top-bar labels stay "---" until it finishes. Diagnostic
            // captures showed valid slots (0-5) always respond on the
            // first try once the menu is ready; keep some margin but don't
            // make the user stare at "---" for 10+ seconds.
            vTaskDelay(pdMS_TO_TICKS(2000));

            /* ⛔ REMEMBER WHERE THE RADIO WAS - THE SCAN BELOW MOVES IT.
             *
             * The band scan walks the QMX's own "Band config." menus, and
             * qmx_term.c's header already records what that costs: "leave the
             * menus, and the radio is on 160 m whatever band it started on."
             * qmx_term.c saves and restores frequency and mode around a menu
             * visit for exactly this reason. This scan drives the same menus
             * and restored nothing, so every CAT link-up quietly dumped the
             * operator on 160 m in whatever mode the menus left behind.
             *
             * John W5JSS, 2026-10-01: his WSPR page was set to 20 m and his
             * radio kept turning up on 1.837700 MHz in CW. His capture shows
             * the menu pages streaming past - 80m/3573000, 60m/5358500,
             * 40m/7074000, 30m/10136000, his own configured band centres -
             * and his radio on 160 m afterwards. It was blamed on a CAT
             * fault, then on his QMX's Virtual U3S beacon; it was neither,
             * and he disabled a beacon that was innocent.
             *
             * Asked directly rather than read from cat_get_frequency(): this
             * runs BEFORE poll_task starts, so the cached values are stale or
             * empty. process_cat_message() fills them from the RX callback,
             * which does not need the poll task. */
            uint32_t pre_freq = 0;
            char     pre_mode_digit = 0;
            {
                const char *q = "FA;MD;";
                if (cat_tx(q, strlen(q), 200) == ESP_OK) {
                    for (int wi = 0; wi < 25 && !s_last_freq_hz; wi++)
                        vTaskDelay(pdMS_TO_TICKS(20));
                    vTaskDelay(pdMS_TO_TICKS(60));   /* let MD land too */
                }
                pre_freq       = s_last_freq_hz;
                pre_mode_digit = s_last_mode_digit;
                ESP_LOGI(TAG, "band scan: radio is on %lu Hz mode '%c' - will restore after",
                         (unsigned long)pre_freq,
                         (pre_mode_digit >= '1' && pre_mode_digit <= '9') ? pre_mode_digit : '?');
            }

            {
                s_band_count = 0;
                int consecutive_empty = 0;
                // Two diagnostic captures confirmed this QMX's band table has
                // exactly 6 entries (60/40/30/20/17/15m, slots 0-5) and slots
                // 6-15 are consistently empty. Stop after 2 consecutive empty
                // slots instead of grinding through all 16 (was costing ~24s
                // of scan time for nothing and delaying s_band_count's final
                // value during which the dropdown could be opened mid-scan).
                const int MAX_CONSECUTIVE_EMPTY = 2;
                const int MAX_RETRIES = 8;
                for (int bi = 0; bi < CAT_MAX_BANDS; bi++) {
                    bool got_band = false;
                    char bname[8] = {0};
                    uint32_t cf = 0;
                    bool transport_error = false;

                    for (int retry = 0; retry < MAX_RETRIES && !got_band; retry++) {
                        if (retry > 0) vTaskDelay(pdMS_TO_TICKS(300));

                        // Query band name
                        char qname[48];
                        snprintf(qname, sizeof(qname), "MMBand config.|Band name (m)[%d];", bi);
                        s_rx_len = 0;
                        s_mm_resp_len = 0;
                        esp_err_t be = cat_tx(qname, strlen(qname), 200);
                        if (be != ESP_OK) { transport_error = true; break; }
                        for (int wi = 0; wi < 20 && s_mm_resp_len == 0; wi++) {
                            vTaskDelay(pdMS_TO_TICKS(20));
                        }
                        if (s_mm_resp_len == 0) {
                            ESP_LOGI(TAG, "Band[%d] name query: no response (retry %d)", bi, retry);
                            continue;
                        }
                        if (s_mm_resp_len < 3 || strncmp(s_mm_resp, "MM", 2) != 0 ||
                            strncmp(s_mm_resp, "MM?", 3) == 0) {
                            ESP_LOGI(TAG, "Band[%d] name query: empty slot (len=%u, retry %d)", bi, (unsigned)s_mm_resp_len, retry);
                            continue;
                        }
                        // Parse: MMxx; where xx is band name
                        int nlen = (int)s_mm_resp_len - 3;  // strip "MM" prefix and ";"
                        if (nlen <= 0 || nlen >= (int)sizeof(bname)) continue;
                        snprintf(bname, sizeof(bname), "%.*s", nlen, s_mm_resp + 2);
                        s_mm_resp_len = 0;

                        // Query center frequency
                        char qfreq[56];
                        snprintf(qfreq, sizeof(qfreq), "MMBand config.|Frequency center[%d];", bi);
                        be = cat_tx(qfreq, strlen(qfreq), 200);
                        if (be != ESP_OK) { transport_error = true; break; }
                        for (int wi = 0; wi < 20 && s_mm_resp_len == 0; wi++) {
                            vTaskDelay(pdMS_TO_TICKS(20));
                        }
                        if (s_mm_resp_len == 0) {
                            ESP_LOGI(TAG, "Band[%d] freq query: no response (retry %d)", bi, retry);
                            continue;
                        }
                        if (s_mm_resp_len < 3 || strncmp(s_mm_resp, "MM", 2) != 0) {
                            ESP_LOGI(TAG, "Band[%d] freq query: bad response (len=%u, retry %d)", bi, (unsigned)s_mm_resp_len, retry);
                            continue;
                        }
                        cf = (uint32_t)atoi(s_mm_resp + 2);
                        s_mm_resp_len = 0;
                        if (cf == 0) {
                            ESP_LOGI(TAG, "Band[%d] freq query: zero (retry %d)", bi, retry);
                            continue;
                        }
                        got_band = true;
                    }

                    if (transport_error) break;

                    if (!got_band) {
                        consecutive_empty++;
                        ESP_LOGI(TAG, "Band[%d]: no valid data after %d retries (%d consecutive)", bi, MAX_RETRIES, consecutive_empty);
                        if (consecutive_empty >= MAX_CONSECUTIVE_EMPTY) break;
                        continue;
                    }

                    // 11m (CB): the QMX+ exposes this when configured with no
                    // band limits, and the operator wants to use it — so include
                    // whatever band the firmware reports, including "11". (An
                    // earlier build filtered "11" out on the assumption it was a
                    // spurious slot; that was a mistake — reverted 2026-07-09.)
                    snprintf(s_band_list[s_band_count].name, sizeof(s_band_list[0].name), "%s", bname);
                    s_band_list[s_band_count].center_hz = cf;
                    ESP_LOGI(TAG, "Band[%d]: %sm @ %lu Hz", bi, bname, (unsigned long)cf);
                    s_band_count++;
                    consecutive_empty = 0;
                }
                ESP_LOGI(TAG, "Band list: %d bands found", s_band_count);
            }

            band_scan_restore(pre_freq, pre_mode_digit);
            xTaskCreatePinnedToCore(
                poll_task, "cat_poll", CAT_POLL_STACK, NULL, 5, &s_poll_task, 1);

            xEventGroupWaitBits(s_evt_group, EVT_DEV_GONE,
                                pdTRUE, pdFALSE, portMAX_DELAY);
            ESP_LOGW(TAG, "QMX gone, cleaning up");
            if (s_cdc_dev) {
                cdc_acm_dev_hdl_t dev = s_cdc_dev;
                // Clear the handle FIRST so poll_task's "while (s_cdc_dev !=
                // NULL)" check exits at its next iteration, then WAIT for it
                // to actually exit before calling cdc_acm_host_close(). The
                // v0.18.6 "tolerate 20 consecutive transient failures" poll
                // retry can otherwise still be mid cdc_acm_host_data_tx_blocking()
                // on this exact handle when we close it here — that race hit
                // cdc_acm_host_close()'s usb_host_interface_release(), which
                // returned ESP_ERR_INVALID_STATE into an ESP_ERROR_CHECK and
                // aborted (Dirk DK7CVD, 2026-06-29 serial capture). 200 ms
                // poll interval x 20 retries = up to ~4s worst case; the TX
                // itself is bounded to 200ms, so poll_task notices the NULL
                // and exits well before that in practice.
                s_cdc_dev = NULL;
                s_cat_ready = false;
                int wait_ms = 0;
                while (s_poll_task != NULL && wait_ms < 4000) {
                    vTaskDelay(pdMS_TO_TICKS(20));
                    wait_ms += 20;
                }
                if (s_poll_task != NULL) {
                    ESP_LOGW(TAG, "poll_task did not exit within %dms, closing anyway", wait_ms);
                }
                cdc_acm_host_close(dev);
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
    }
}




/* The frequency the radio will actually hold for any value you ask for. The
 * QMX's encoder steps 10 Hz, so every dial write is rounded to that grid - see
 * the long note in cat_set_frequency(). Call this before comparing a readback
 * against a target you computed, and before withdrawing a deferred write. */
uint32_t cat_quantise_dial_hz(uint32_t freq_hz)
{
    return ((freq_hz + 5) / 10) * 10;
}

/* R022: every FA write names its caller. A boot sent FA 14085000 with no
 * other line saying why, and seven callers write the dial without logging
 * (Tab5 band popup, strip, web set_freq/set_band/view_center ...). The log
 * could not tell them apart, so each `Sent:` line now carries the return
 * address of the public entry point. Decode with
 *   riscv32-esp-elf-addr2line -pfiaC -e build/qmx_panadapter.elf <pc>
 * noinline on both entry points, or the address is inside cat.c. */
static esp_err_t set_frequency_from(uint32_t freq_hz, const void *caller);

__attribute__((noinline)) esp_err_t cat_set_frequency(uint32_t freq_hz)
{
    return set_frequency_from(freq_hz, __builtin_return_address(0));
}

static esp_err_t set_frequency_from(uint32_t freq_hz, const void *caller)
{
    if (s_cdc_dev == NULL) {
        return ESP_ERR_INVALID_STATE;  // QMX not connected
    }

    /* ⛔⛔ EVERY DIAL WRITE IS QUANTISED TO 10 Hz, AND IT IS DONE HERE BECAUSE
     * THERE ARE TWELVE CALLERS IN ui.c ALONE.
     *
     * The QMX accepts an arbitrary Hz over CAT but its own encoder steps 10 Hz,
     * so a write of 7020003 leaves a units digit the operator CANNOT CLEAR from
     * the radio - turning the knob moves in tens and carries the 3 along for
     * ever. Samuel W7STF, 2026-10-26: "You seem to have done something to force
     * the VFO to have some non-zero Hz component that can't be tuned out,
     * unless one goes back to direct frequency entry ... Please quantize all
     * tuning to the 10Hz capability of the QMX/+."
     *
     * The grid at the UI end was fixed in the same change (tune snap Off meant
     * a 1 Hz grid, not 10), but a per-site fix cannot hold: twelve sites today,
     * and the two that deliberately wrote un-rounded values - CW-Tune's
     * interpolated peak and the mouse wheel - each had their own comment saying
     * why rounding was wrong. It is not wrong, it is free: the radio rounds
     * anyway, so the only thing an un-rounded write changes is that the dial
     * keeps a digit nobody asked for. At most 5 Hz of the estimate is lost,
     * which no ear resolves on a CW note.
     *
     * ⚠ RIT is NOT affected: it is its own command with its own resolution, and
     * tap-to-RIT depends on that - see the note at the tap handler in ui.c.
     *
     * ⛔⛔ THE ROUNDING IS A SHARED FUNCTION, NOT AN EXPRESSION HERE, BECAUSE A
     * CALLER THAT CANNOT NAME THE VALUE THE RADIO WILL HOLD IS BROKEN BY IT.
     * It was one line here, and that silently broke every caller that writes a
     * computed target and then waits for the readback to match: the write is
     * rounded, the comparison is not, and the two can never agree.
     *
     * Steve KX7R on v1.22.0, 2026-10-29: "the frequency changes automatically
     * by +0.03 Hz every ~3 seconds ... I reflashed V1.20.5 and there is no
     * drift." Reproduced on the bench the same day with spur suppression on:
     * spur_map's 25 Hz dither went out as +30, tune_and_confirm() waited the
     * full 3 s for a frequency the radio could never report, and the restore
     * then refused the dial as "someone else's tune" - so the radio WALKED UP
     * THE BAND 30 Hz every ~7 s and never came back. Three sites in that one
     * file compared against the un-rounded value; cat_cancel_pending_freq_if()
     * was a fourth, because s_pending_freq_hz is stored rounded below. */
    freq_hz = cat_quantise_dial_hz(freq_hz);

    /* ⛔ SOMETHING ELSE MAY OWN THE PIPE, AND THIS USED TO WRITE ANYWAY.
     *
     * Randy N4OPI, 2026-09-08: "I use the pull-down to change bands and the
     * pull down box changes, but the actual operating frequency doesn't" - with
     * a screenshot showing 7.074.000 Hz on the readout, "20 m 14.074" in the
     * dropdown, and a QSO in progress reading TX IN ~29s.
     *
     * That is the whole explanation. An FT8 burst owns the CDC link for its
     * ~12.7 s, sending 79 TA<freq>; commands on a 160 ms cadence, and
     * s_poll_paused exists to keep everything else off the pipe for exactly
     * that reason. This function never checked it, so a band change landed in
     * the middle of the tone sequence: the radio got a garble, answered ?;, and
     * the frequency write was simply lost. The UI had already moved
     * optimistically, so the two disagreed until the next poll.
     *
     * It is now DEFERRED rather than dropped, which is the pattern this file
     * already uses for mode (s_pending_mode_digit) and the SSB filter. The poll
     * task sends it the moment it owns the pipe again - a second or so later at
     * worst, and the operator's band change is not silently thrown away.
     *
     * ⚠ LAST ONE WINS on purpose: a single slot, not a queue. Someone spinning
     * a band dropdown during a burst means the last choice, not a stack of
     * retunes to replay afterwards. */
    if (s_poll_paused) {
        s_pending_freq_hz = freq_hz;
        ESP_LOGI(TAG, "freq %lu Hz deferred - a TX burst owns the pipe; the "
                      "poll task will send it when the burst ends",
                 (unsigned long)freq_hz);
        return ESP_OK;
    }
    /* The operator pause is NOT deferred, it is refused. That one is unbounded
     * - it lasts until they press Resume - and a retune arriving minutes later,
     * into a radio whose band they have since changed by hand in the very menu
     * they paused us to use, is the exact hazard cat_user_pause_set() drops its
     * other queued writes for. Refusing also fixes a smaller bug in passing:
     * this used to write anyway, straight into the QMX's own menu. */
    if (s_user_paused) {
        ESP_LOGW(TAG, "freq %lu Hz refused - the radio is released to the operator",
                 (unsigned long)freq_hz);
        return ESP_ERR_INVALID_STATE;
    }
    // Rate-limit: drop calls that arrive within 200 ms of previous TX
    uint64_t now = esp_timer_get_time();
    if (now - s_last_tx_us < 200000) {
        return ESP_ERR_TIMEOUT;
    }
    s_last_tx_us = now;

    // Format: "FA" + 11 digits zero-padded + ";"
    char cmd[16];
    int n = snprintf(cmd, sizeof(cmd), "FA%011lu;", (unsigned long)freq_hz);
    if (n != 14) {
        ESP_LOGW(TAG, "cat_set_frequency: snprintf produced %d chars (expected 14)", n);
        return ESP_FAIL;
    }
    esp_err_t err = cat_tx(cmd, 14, 200);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "FA TX failed: 0x%x", err);
        return err;
    }
    ESP_LOGI(TAG, "Sent: %s (target %lu Hz) from %p", cmd, (unsigned long)freq_hz, caller);

    // RETUNING CLEARS RIT. It is per-caller by nature (Roy KI0ER engages it for
    // one station and drops it for the next), and RIT left set across a retune is
    // a classic way to end up listening somewhere you did not intend - the
    // display would be offset from the dial for a reason nobody remembers. Every
    // way the frequency can move comes through here: a panadapter tap, a spot, a
    // memory recall, a band change, the web UI.
    //
    // Queued rather than sent inline: this function is called from the LVGL and
    // HTTP threads, and only the poll task may write to the pipe.
    if (s_rit_hz != 0 || s_rit_pending) {
        ESP_LOGI(TAG, "retune -> clearing RIT (was %+d Hz)", s_rit_hz);
        cat_request_rit_hz(0);   // only worth a CAT write if it is actually set
    }
    // ⚠ UNCONDITIONAL, and it used to be inside the branch above. A PARKED
    // offset (long-press: remembered while RIT is switched off) has s_rit_hz == 0,
    // so the whole block was skipped and the park SURVIVED the retune - then a
    // long press on the next band restored an offset belonging to the previous
    // one, from a number the operator could no longer see. Roy KI0ER reported it
    // as "a band change does not clear it out either, but should", and he is
    // right: a fresh frequency is a fresh start. The armed tap-to-RIT mode
    // stands down here too, or the next tap on the spectrum would silently set
    // an offset instead of tuning.
    ui_rit_notify_retune();
    return ESP_OK;
}

bool cat_poll_is_paused(void)
{
    return s_poll_paused;
}

/* Withdraw a parked frequency write, but ONLY if it is still the one the
 * caller asked for - see the note in cat.h. Anything else in that slot belongs
 * to someone else and must go out. */
bool cat_cancel_pending_freq_if(uint32_t freq_hz)
{
    if (s_pending_freq_hz != freq_hz) return false;
    s_pending_freq_hz = 0;
    ESP_LOGW(TAG, "deferred freq %lu Hz withdrawn by its caller - it never went out",
             (unsigned long)freq_hz);
    return true;
}

__attribute__((noinline)) esp_err_t cat_set_frequency_forced(uint32_t freq_hz)
{
    s_last_tx_us = 0;  // bypass the 200 ms rate-limiter for deliberate user writes
    return set_frequency_from(freq_hz, __builtin_return_address(0));
}

uint32_t cat_get_frequency(void)
{
    return s_last_freq_hz;
}

const char *cat_get_mode_str(void)
{
    char d = s_last_mode_digit;
    if (d < '1' || d > '9') return "";
    // Keep in sync with the identical table in process_cat_message()'s MD
    // response handler above.
    static const char *kw_modes[] = {
        "?", "LSB", "USB", "CW", "FM", "AM", "DiGi", "CW-R", "TUNE", "DiGi-R"
    };
    return kw_modes[d - '0'];
}

// ---- Phase 9 (v0.9.6): setters used by rigctld_server -------------------

// Map a Hamlib mode string (case-insensitive) to a Kenwood mode digit.
// Returns 0 for unknown.
static char hamlib_mode_to_digit(const char *mode)
{
    if (!mode) return 0;
    // Uppercase comparison
    char buf[16];
    size_t n = 0;
    while (mode[n] && n < sizeof(buf) - 1) {
        char c = mode[n];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        buf[n++] = c;
    }
    buf[n] = 0;
    // Reverse variants come first so "USB" does not match "CW-R" etc.
    if (strcmp(buf, "CW-R")   == 0 || strcmp(buf, "CWR") == 0)   return '7';
    if (strcmp(buf, "FSK-R")  == 0 || strcmp(buf, "RTTYR") == 0 ||
        strcmp(buf, "DIGI-R") == 0 || strcmp(buf, "PKTLSB") == 0) return '9';
    if (strcmp(buf, "LSB")    == 0) return '1';
    if (strcmp(buf, "USB")    == 0) return '2';
    if (strcmp(buf, "CW")     == 0) return '3';
    if (strcmp(buf, "FM")     == 0) return '4';
    if (strcmp(buf, "AM")     == 0) return '5';
    // SWR Tune mode (1_04+ only, MD8;) - see docs/qmx-1_04-cat-comparison.md.
    // Exit is via cat_request_mode() with the mode string that was active
    // before Tune was entered, NOT a bare "MD0;" - the CAT manual's Set list
    // for MD never lists 0 as a valid value.
    if (strcmp(buf, "TUNE")   == 0) return '8';
    // Digital soundcard family all map to mode 6 (DiGi/FSK)
    if (strcmp(buf, "FSK")    == 0 ||
        strcmp(buf, "DIGI")   == 0 ||
        strcmp(buf, "PKTUSB") == 0 ||
        strcmp(buf, "RTTY")   == 0 ||
        strcmp(buf, "FT8")    == 0 ||
        strcmp(buf, "FT4")    == 0 ||
        strcmp(buf, "JS8")    == 0) return '6';
    return 0;
}

esp_err_t cat_set_mode(const char *mode)
{
    char digit = hamlib_mode_to_digit(mode);
    if (digit == 0) {
        ESP_LOGW(TAG, "cat_set_mode: unknown mode '%s'", mode ? mode : "(null)");
        return ESP_ERR_INVALID_ARG;
    }
    if (s_cdc_dev == NULL) return ESP_ERR_INVALID_STATE;
    // ⛔ WAS THE ONE BLOCKING CDC WRITER IN THIS FILE WITH NO s_poll_paused
    // GUARD (found 2026-09-16, chasing Randy N4OPI's "web Apply hangs and
    // loses the QMX, only during an active QSO/CQ exchange, needs a power
    // cycle" report). Every other blocking write here refuses cleanly while
    // a burst owns the pipe (cat_gps_tick_sync() just above is the model this
    // copies) - this one did not, and it is called from ft8_tx_arm()'s Digi
    // pre-flight (ft8_tx.c) and wspr_tx.c's own pre-TX mode set, both of
    // which run OUTSIDE ft8_tx's internal lock and can therefore race a
    // DIFFERENT burst that is already ACTIVE and already owns the pipe -
    // exactly the shape "only happens mid-exchange, ~50% of the time" points
    // at. The caller already has a clean-refusal path for a failed pre-flight
    // (see ft8_tx.c's own comment on aborting before TX; rather than sending
    // a corrective cat_set_mode() mid-burst); this makes that path reachable
    // instead of two tasks writing the CDC pipe at once.
    if (s_poll_paused) return ESP_ERR_INVALID_STATE;  // FT8/WSPR TX owns the pipe

    uint64_t now = esp_timer_get_time();
    if (now - s_last_tx_us < 200000) return ESP_ERR_TIMEOUT;
    s_last_tx_us = now;

    char cmd[8];
    cmd[0] = 'M'; cmd[1] = 'D'; cmd[2] = digit; cmd[3] = ';'; cmd[4] = 0;
    esp_err_t err = cat_tx(cmd, 4, 200);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "MD TX failed: 0x%x", err);
        return err;
    }
    ESP_LOGI(TAG, "Sent: %s (mode '%s')", cmd, mode);
    return ESP_OK;
}

esp_err_t cat_set_passband_hz(uint32_t hz)
{
    if (hz < 50 || hz > 9999) return ESP_ERR_INVALID_ARG;
    if (s_cdc_dev == NULL) return ESP_ERR_INVALID_STATE;

    uint64_t now = esp_timer_get_time();
    if (now - s_last_tx_us < 200000) return ESP_ERR_TIMEOUT;
    s_last_tx_us = now;

    // Format: "FW" + 4 digits zero-padded + ";"
    char cmd[10];
    int n = snprintf(cmd, sizeof(cmd), "FW%04lu;", (unsigned long)hz);
    if (n != 7) {
        ESP_LOGW(TAG, "cat_set_passband_hz: snprintf produced %d chars (expected 7)", n);
        return ESP_FAIL;
    }
    esp_err_t err = cat_tx(cmd, 7, 200);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "FW TX failed: 0x%x", err);
        return err;
    }
    ESP_LOGI(TAG, "Sent: %s (passband %lu Hz)", cmd, (unsigned long)hz);
    return ESP_OK;
}

esp_err_t cat_set_qmx_time(int hour, int min, int sec)
{
    if (hour < 0 || hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 59) {
        return ESP_ERR_INVALID_ARG;
    }
    return cat_send_raw_cmd("TM%02d%02d%02d;", hour, min, sec);
}

esp_err_t cat_query_qmx_time(int *out_hour, int *out_min, int *out_sec)
{
    if (!s_cdc_dev || !s_cat_ready) return ESP_ERR_INVALID_STATE;

    /* ⛔ NOT WHILE A BURST IS KEYED. This was missing, and it is what let the
     * RTC read clear a WSPR burst's hold 30 s into a 110.6 s transmission -
     * see cat.h. cat_gps_tick_sync() has always had this check; this one
     * never did, and the two run back to back. */
    if (cat_poll_held_by_other(CAT_HOLD_TIME_SYNC)) {
        /* ⛔ SAY SO. A silent refusal reads exactly like a periodic pass that
         * never ran, and "no lines during the burst" would then be evidence of
         * nothing at all. This is the line that proves the guard was reached
         * and did its job. */
        ESP_LOGI(TAG, "QMX RTC read skipped - %s holds the link", hold_name(s_poll_holds));
        return ESP_ERR_INVALID_STATE;
    }

    cat_poll_hold(CAT_HOLD_TIME_SYNC);
    s_tm_resp_len = 0;
    esp_err_t err = cat_tx("TM;", 3, 200);
    if (err == ESP_OK) {
        for (int i = 0; i < 10 && s_tm_resp_len == 0; i++) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    cat_poll_release(CAT_HOLD_TIME_SYNC);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TM; query TX failed: 0x%x", err);
        return err;
    }
    if (s_tm_resp_len != 9 || strncmp(s_tm_resp, "TM", 2) != 0) {
        ESP_LOGW(TAG, "No valid TM response (len=%u)", (unsigned)s_tm_resp_len);
        return ESP_FAIL;
    }
    for (int i = 2; i < 8; i++) {
        if (s_tm_resp[i] < '0' || s_tm_resp[i] > '9') return ESP_FAIL;
    }
    *out_hour = (s_tm_resp[2] - '0') * 10 + (s_tm_resp[3] - '0');
    *out_min  = (s_tm_resp[4] - '0') * 10 + (s_tm_resp[5] - '0');
    *out_sec  = (s_tm_resp[6] - '0') * 10 + (s_tm_resp[7] - '0');
    if (*out_hour > 23 || *out_min > 59 || *out_sec > 59) return ESP_FAIL;
    ESP_LOGI(TAG, "QMX RTC time: %02d:%02d:%02d", *out_hour, *out_min, *out_sec);
    return ESP_OK;
}

// Parse the current TM response buffer into h/m/s. Returns false if not a valid
// "TMhhmmss;" (9 chars, all digits, in range).
static bool parse_tm_resp(int *h, int *m, int *s)
{
    if (s_tm_resp_len != 9 || strncmp(s_tm_resp, "TM", 2) != 0) return false;
    for (int i = 2; i < 8; i++) if (s_tm_resp[i] < '0' || s_tm_resp[i] > '9') return false;
    *h = (s_tm_resp[2]-'0')*10 + (s_tm_resp[3]-'0');
    *m = (s_tm_resp[4]-'0')*10 + (s_tm_resp[5]-'0');
    *s = (s_tm_resp[6]-'0')*10 + (s_tm_resp[7]-'0');
    return (*h <= 23 && *m <= 59 && *s <= 59);
}

// GPS second-tick sync. Rapidly polls TM; and catches the instant the seconds
// field ticks over (N -> N+1) - that flip is the true GPS second boundary. On
// success returns the h/m/s AT the flip (the NEW second) and *out_flip_us = the
// best ESTIMATE of when that flip happened: the midpoint between the poll that
// still read the old second and the poll that read the new one (see the block
// comment at the flip below - handing back the arrival time instead biased
// every reading late by a poll period plus a round trip). The caller then
// phase-locks the
// system clock to that beat instead of the naive whole-second apply, giving
// roughly +/-(one TM round-trip) accuracy - drift-free and WiFi-independent.
/* ⭐ PARSE ONLY WHAT WE CAME FOR.
 *
 * Documented format (CAT manual 1.04_004 p3):
 *     GP+DD.DDDDDD+DDD.DDDDDD+YYYYMMDDHHMMSS;
 * The coordinate fields are deliberately NOT parsed here. The manual states
 * that longitude EAST is negative, QRP Labs later fixed that sign as a bug,
 * and the bench radio is on 1_04_010 - so the sign convention of those fields
 * is version-dependent and nothing should depend on it until it is measured on
 * a real radio. The date and time are unambiguous: the last 14 characters
 * before the semicolon, YYYYMMDDHHMMSS.
 *
 * WITH NO FIX THE RADIO ANSWERS `GP;` - the bare command, no data. Measured
 * 2026-10-07 with the antenna off the bench QMX+: 40 polls, 40 empty replies,
 * nothing parsed. At 3 characters it does not even pass the length gate in the
 * RX handler, so it never reaches s_gp_resp; cat_gps_gp_sync() times out after
 * 1.3 s and the caller falls back to TM;. The manual does not say this.
 *
 * So the range checks below are not what stands between us and a bad time on a
 * fix-less radio - nothing arrives to check. They are there for a reply that
 * DOES arrive and is wrong, which has been seen once (see the exactly-one-
 * second guard in cat_gps_gp_sync()).
 */
bool cat_gps_gp_parse(const char *resp, size_t len,
                      int *y, int *mo, int *d, int *h, int *mi, int *s)
{
    if (!resp || len < 16) return false;
    if (resp[0] != 'G' || resp[1] != 'P') return false;

    /* Drop the terminator if the caller kept it. */
    if (resp[len - 1] == ';') len--;
    if (len < 16) return false;

    const char *dt = resp + len - 14;           /* YYYYMMDDHHMMSS */
    for (int i = 0; i < 14; i++) {
        if (dt[i] < '0' || dt[i] > '9') return false;
    }
    #define D2(p) ((dt[p] - '0') * 10 + (dt[(p) + 1] - '0'))
    *y  = D2(0) * 100 + D2(2);
    *mo = D2(4);
    *d  = D2(6);
    *h  = D2(8);
    *mi = D2(10);
    *s  = D2(12);
    #undef D2

    /* A GPS that has no fix can still answer with zeros or garbage. Range-check
     * rather than trust: a wrong date from here would be worse than none, since
     * the whole reason for using GP is that it is the TRUSTWORTHY source. */
    if (*y < 2024 || *y > 2099) return false;
    if (*mo < 1 || *mo > 12 || *d < 1 || *d > 31) return false;
    if (*h > 23 || *mi > 59 || *s > 60) return false;

    /* ⭐ The reply carries the POSITION too, and nothing read it until the GPS
     * page needed it (2026-10-08). Format: "GP+DD.DDDDDD+DDD.DDDDDD+YYYY..." -
     * DECIMAL DEGREES with an explicit sign, NOT the degrees-and-minutes that
     * NMEA uses. The two are only distinguishable by where they came from, so
     * this is converted nowhere: it is stored exactly as the radio sent it and
     * the page formats it.
     *
     * Stashed rather than returned, because every existing caller wants the
     * clock and changing six call sites to carry two doubles they ignore is
     * how a parser grows a signature nobody can read. */
    {
        const char *p1 = resp + 2;
        char *end1 = NULL, *end2 = NULL;
        double la = strtod(p1, &end1);
        double lo = (end1 && *end1) ? strtod(end1, &end2) : 0.0;
        /* Both signs must have been consumed and the remainder must be the
         * 14-digit timestamp with its own sign - otherwise this is a reply
         * shape we do not understand and the position is not claimed. */
        if (end1 && end2 && end2 != end1 &&
            la >= -90.0 && la <= 90.0 && lo >= -180.0 && lo <= 180.0 &&
            !(la == 0.0 && lo == 0.0)) {
            s_qmx_gps_lat = la;
            s_qmx_gps_lon = lo;
            s_qmx_gps_pos_valid = true;
        }
    }
    return true;
}

bool cat_qmx_gps_position(double *lat, double *lon)
{
    if (!s_qmx_gps_pos_valid) return false;
    if (lat) *lat = s_qmx_gps_lat;
    if (lon) *lon = s_qmx_gps_lon;
    return true;
}

/* ⭐ THE SAME BRACKETING TRICK AS cat_gps_tick_sync(), BUT ON GP INSTEAD OF TM.
 *
 * 2026-10-07, measured on Steffen's QMX+: its GPS viewer showed a 3D fix on 14
 * satellites and the correct UT time, while TM; walked away from UTC at a
 * steady 445 ppm - 134 ms per 5-minute tick, over five consecutive ticks. The
 * radio sets its internal clock from GPS at power-on and then free-runs, and
 * TM; reports that internal clock. GP reports the RECEIVER, and carries the
 * DATE, which TM; never did.
 *
 * ⛔ BUT GP IS NOT THE BETTER CLOCK, WHICH IS WHAT THIS COMMENT FIRST CLAIMED.
 * Measured the same evening against the PC clock, three runs: GP's second
 * boundary is 863-998 ms LATE while TM;'s is within ~100 ms. The receiver
 * reports the PREVIOUS second - ordinary NMEA behaviour. Applying GP as a
 * boundary left the bench Tab5 1.25 s slow. So the 445 ppm free-run above is
 * real and is still the reason GP exists, but it is paid for in the 5-minute
 * re-lock, not by replacing the phase source. apply_qmx_gp() in time_sync.c
 * holds the measurement and uses this for the DATE and the GPS verdict only.
 *
 * The bracketing below is unchanged and still correct for what it measures:
 * the instant GP's SS field CHANGES, taken at the midpoint of the two replies
 * that straddle it. That instant is simply ~1 s behind the UTC second.
 */
esp_err_t cat_gps_gp_sync(int *out_y, int *out_mo, int *out_d,
                          int *out_h, int *out_mi, int *out_s, int64_t *out_flip_us)
{
    if (!s_cdc_dev || !s_cat_ready) return ESP_ERR_INVALID_STATE;
    /* GP arrived in 1.04_004. Older radios answer with an error, and asking
     * them repeatedly in a 1.3 s loop is not free. */
    if (!cat_qmx_fw_at_least(1, 4, 4)) return ESP_ERR_NOT_SUPPORTED;
    if (cat_poll_held_by_other(CAT_HOLD_TIME_SYNC)) {
        ESP_LOGI(TAG, "GP tick skipped - %s holds the link", hold_name(s_poll_holds));
        return ESP_ERR_INVALID_STATE;
    }

    cat_poll_hold(CAT_HOLD_TIME_SYNC);
    int       prev_tod     = -1;        /* seconds of day, not just SS */
    int64_t   prev_resp_us = 0;
    int64_t   bracket_us   = 0;
    int64_t   last_seen    = 0;
    int       polls = 0, parses = 0, rejected = 0;
    esp_err_t result       = ESP_ERR_TIMEOUT;
    int64_t   start        = esp_timer_get_time();

    while (esp_timer_get_time() - start < 1300000) {
        s_gp_resp_len = 0;
        if (cat_tx("GP;", 3, 100) != ESP_OK)
            break;
        polls++;
        for (int i = 0; i < 25 && s_gp_resp_len == 0; i++) vTaskDelay(pdMS_TO_TICKS(2));
        int y, mo, d, h, mi, s;
        if (!cat_gps_gp_parse(s_gp_resp, s_gp_resp_len, &y, &mo, &d, &h, &mi, &s)) continue;
        /* One arrival read twice would give a false 1-2 ms bracket - see the
         * same guard in cat_gps_tick_sync(). */
        if (s_gp_resp_us == last_seen) continue;
        last_seen = s_gp_resp_us;
        parses++;

        /* ⭐ A FLIP IS AN ADVANCE OF EXACTLY ONE SECOND. ANYTHING ELSE IS A
         * CORRUPT REPLY, AND THIS IS THE ONLY PLACE THAT CAN TELL.
         *
         * Measured 2026-10-07: one GP reply carried a second NINE seconds out
         * of place, between two correct replies 6 ms apart. The field passed
         * cat_gps_gp_parse() because 00-60 is a valid second - a range check
         * cannot see it. Landing on a flip, it would have set the clock 9 s
         * wrong, which for FT8 is worse than no sync at all.
         *
         * The sequence is the discriminator: replies here are 6-20 ms apart,
         * so a genuine boundary always advances the time-of-day by exactly +1.
         * Comparing SECONDS OF DAY rather than the SS field also catches
         * corruption in the hour and minute, which SS alone never would.
         *
         * A rejected reply resets the bracket rather than just being skipped:
         * its arrival stamp cannot be used as the "before" side of a boundary
         * when the reading itself is not trusted. The cost is a missed tick,
         * retried 5 minutes later. The cost of the alternative is a wrong
         * clock that nothing downstream questions. */
        int tod = h * 3600 + mi * 60 + s;
        if (prev_tod >= 0) {
            int step = tod - prev_tod;
            if (step < 0) step += 86400;          /* midnight */
            if (step == 1) {
                *out_y = y; *out_mo = mo; *out_d = d;
                *out_h = h; *out_mi = mi; *out_s = s;
                bracket_us   = s_gp_resp_us - prev_resp_us;
                *out_flip_us = prev_resp_us + bracket_us / 2;
                result = ESP_OK;
                break;
            }
            if (step != 0) {
                rejected++;
                ESP_LOGW(TAG, "GP reply rejected: %02d:%02d:%02d jumps %d s from "
                              "%02d:%02d:%02d in %lld ms - corrupt, not a boundary",
                         h, mi, s, step, prev_tod / 3600, (prev_tod / 60) % 60,
                         prev_tod % 60, (long long)((s_gp_resp_us - prev_resp_us) / 1000));
                prev_tod     = -1;                /* distrust the bracket too */
                prev_resp_us = 0;
                continue;
            }
        }
        prev_tod     = tod;
        prev_resp_us = s_gp_resp_us;
    }

    cat_poll_release(CAT_HOLD_TIME_SYNC);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "GP tick: %04d-%02d-%02d %02d:%02d:%02d boundary caught "
                      "(bracket %lld ms, polls %d/%d, %d rejected)",
                 *out_y, *out_mo, *out_d, *out_h, *out_mi, *out_s,
                 (long long)(bracket_us / 1000), parses, polls, rejected);
    } else {
        ESP_LOGW(TAG, "GP tick: no second flip in 1.3 s (polls %d, parsed %d, "
                      "%d rejected) - no fix, or this radio answers GP differently",
                 polls, parses, rejected);
    }
    return result;
}

/* ⭐ CHARACTERISE GP; ON DEMAND - the instrument, not another 5-minute wait.
 *
 * cat_gps_gp_sync() answers "what time is it" and stops at the first boundary.
 * This answers the two questions that one cannot:
 *
 *   1. DOES GP ADVANCE AT 1 Hz? Measured 2026-10-07 on the bench QMX+: one
 *      sync attempt made 78 polls, parsed 60 replies, and saw NO second change
 *      in 1.3 s. Sixty distinct arrivals reporting the same second is not a
 *      clock being read - it is a value being held. So the "flip" we catch may
 *      be the radio refreshing its copy, not the true UTC boundary.
 *   2. HOW LATE IS THE FLIP? The same boot applied a GP time 399 ms behind
 *      SNTP - the same order as the TM; bias the midpoint fix removed. A fixed
 *      lag can be compensated; a random one means the phase claim must go.
 *
 * It polls as fast as the link allows for `secs` seconds and hands back every
 * distinct arrival, so the step pattern is visible rather than averaged. No
 * clock is set and nothing is written - it only reads.
 *
 * delta_ms, per flip: the system clock (SNTP) minus the instant GP says the
 * second began. POSITIVE means GP's boundary arrived LATE.
 */
esp_err_t cat_gps_gp_probe(int secs, int gap_ms, bool use_tm, cat_gp_probe_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    out->n = 0; out->polls = 0; out->nflip = 0;
    if (!s_cdc_dev || !s_cat_ready) return ESP_ERR_INVALID_STATE;
    if (!use_tm && !cat_qmx_fw_at_least(1, 4, 4)) return ESP_ERR_NOT_SUPPORTED;
    if (cat_poll_held_by_other(CAT_HOLD_TIME_SYNC)) return ESP_ERR_INVALID_STATE;
    if (secs < 1) secs = 1;
    if (secs > 10) secs = 10;   /* it holds the CAT poll for the whole burst */
    if (gap_ms < 0)   gap_ms = 0;
    if (gap_ms > 500) gap_ms = 500;

    cat_poll_hold(CAT_HOLD_TIME_SYNC);
    const int64_t start     = esp_timer_get_time();
    int64_t       last_seen = 0;
    int           prev_ss   = -1;
    int64_t       prev_us   = 0;

    while (esp_timer_get_time() - start < (int64_t)secs * 1000000LL) {
        if (gap_ms > 0) vTaskDelay(pdMS_TO_TICKS(gap_ms));
        if (use_tm) s_tm_resp_len = 0; else s_gp_resp_len = 0;
        if (cat_tx((use_tm ? "TM;" : "GP;"), 3, 100) != ESP_OK)
            break;
        out->polls++;
        for (int i = 0; i < 25 && (use_tm ? s_tm_resp_len : s_gp_resp_len) == 0; i++)
            vTaskDelay(pdMS_TO_TICKS(2));
        int y, mo, d, h, mi, s;
        int64_t arrival_us;
        if (use_tm) {
            if (!parse_tm_resp(&h, &mi, &s)) continue;
            arrival_us = s_tm_resp_us;
        } else {
            if (!cat_gps_gp_parse(s_gp_resp, s_gp_resp_len, &y, &mo, &d, &h, &mi, &s)) continue;
            arrival_us = s_gp_resp_us;
        }
        if (arrival_us == last_seen) continue;        /* one arrival, one reading */
        last_seen = arrival_us;

        if (out->n < CAT_GP_PROBE_MAX) {
            out->t_ms[out->n] = (int16_t)((arrival_us - start) / 1000);
            out->ss[out->n]   = (uint8_t)s;
            out->n++;
        }

        /* ⚠ NO +1 GUARD HERE, DELIBERATELY. cat_gps_gp_sync() rejects any step
         * that is not exactly one second; this is the instrument that FOUND
         * that defect, and an instrument that filters cannot show it again.
         * A step_ms far from 1000 in the output is the symptom to look for. */
        if (prev_ss >= 0 && s != prev_ss && out->nflip < CAT_GP_PROBE_FLIPS) {
            int64_t mid_us = prev_us + (arrival_us - prev_us) / 2;
            /* Where the system clock was at that same instant. */
            struct timeval tv;
            gettimeofday(&tv, NULL);
            int64_t sys_at_mid_us = (int64_t)tv.tv_sec * 1000000LL + tv.tv_usec
                                    - (esp_timer_get_time() - mid_us);
            int  sys_ss   = (int)((sys_at_mid_us / 1000000LL) % 60);
            int  frac_ms  = (int)((sys_at_mid_us % 1000000LL) / 1000);
            int  dsec     = sys_ss - s;
            if (dsec >  30) dsec -= 60;
            if (dsec < -30) dsec += 60;
            int k = out->nflip++;
            out->flip_t_ms[k]   = (int16_t)((mid_us - start) / 1000);
            out->flip_ss[k]     = (uint8_t)s;
            out->bracket_ms[k]  = (int16_t)((arrival_us - prev_us) / 1000);
            out->delta_ms[k]    = (int16_t)(dsec * 1000 + frac_ms);
            /* Gap since the PREVIOUS flip - 1000 ms if GP really ticks at 1 Hz. */
            out->step_ms[k]     = (k > 0) ? (int16_t)(out->flip_t_ms[k] - out->flip_t_ms[k - 1]) : 0;
        }
        prev_ss = s;
        prev_us = arrival_us;
    }

    cat_poll_release(CAT_HOLD_TIME_SYNC);
    ESP_LOGI(TAG, "%s probe: %d s, gap %d ms, %d polls, %d readings, %d flips",
             use_tm ? "TM" : "GP", secs, gap_ms, out->polls, out->n, out->nflip);
    for (int k = 0; k < out->nflip; k++) {
        ESP_LOGI(TAG, "probe flip %d: ss=%02u at %d ms (bracket %d ms, step %d ms, "
                      "SNTP-GP %+d ms)",
                 k, out->flip_ss[k], out->flip_t_ms[k],
                 out->bracket_ms[k], out->step_ms[k], out->delta_ms[k]);
    }
    return (out->n > 0) ? ESP_OK : ESP_ERR_TIMEOUT;
}

/* ---------------------------------------------------------------------------
 * M2 - the TA; write latency distribution. See cat.h for why, and for the
 * safety argument (no TX;, so the radio is never keyed by this).
 * ---------------------------------------------------------------------------
 * Deliberately shaped like the real symbol loop in ft8_tx.c: the same poll
 * hold, the same sleep-to-an-absolute-instant cadence, the same 200 ms write
 * bound, the same "TA%.2f;" string length. A probe that wrote differently
 * from the transmitter would answer a different question.
 *
 * The tone sweeps across a realistic JS8 range rather than repeating one
 * value, so nothing downstream can short-circuit on an unchanged register.
 */
static int cmp_i32(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;
    return (x > y) - (x < y);
}

/* p in 0..100. Nearest-rank on a sorted copy. */
static int32_t pct_i32(const int32_t *sorted, int n, int p)
{
    if (n <= 0) return 0;
    int idx = (p * n) / 100;
    if (idx >= n) idx = n - 1;
    if (idx < 0)  idx = 0;
    return sorted[idx];
}

esp_err_t cat_ta_latency_probe(int count, int interval_ms, bool logged,
                               cat_ta_probe_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    out->n = 0; out->fails = 0;
    if (!s_cdc_dev || !s_cat_ready) return ESP_ERR_INVALID_STATE;
    /* A burst owns the pipe, or WSPR is mid-cycle: refuse rather than
     * interleave TA writes with somebody else's keyed transmission. */
    if (cat_poll_held_by_other(CAT_HOLD_TX_BURST)) {
        ESP_LOGW(TAG, "TA probe refused - %s holds the link", hold_name(s_poll_holds));
        return ESP_ERR_INVALID_STATE;
    }
    if (wspr_rx_running()) {
        ESP_LOGW(TAG, "TA probe refused - WSPR is running");
        return ESP_ERR_INVALID_STATE;
    }
    if (count < 20)  count = 20;
    if (count > CAT_TA_PROBE_MAX) count = CAT_TA_PROBE_MAX;
    if (interval_ms < 10)  interval_ms = 10;
    if (interval_ms > 500) interval_ms = 500;
    out->interval_ms = interval_ms;
    out->logged      = logged;

    cat_poll_hold(CAT_HOLD_TX_BURST);
    ESP_LOGI(TAG, "TA probe: %d writes at %d ms, %s - RADIO IS NOT KEYED (no TX;)",
             count, interval_ms, logged ? "via cat_send_raw_cmd (logged)" : "bare CDC write");

    const int64_t period_us = (int64_t)interval_ms * 1000;
    const int64_t t0 = esp_timer_get_time();

    for (int i = 0; i < count; i++) {
        /* Sleep to the absolute instant, never a relative delay - the same
         * rule the symbol loop follows, so error cannot accumulate from the
         * sleep itself and slip_us measures only what the write path costs. */
        int64_t target = t0 + (int64_t)i * period_us;
        int64_t now    = esp_timer_get_time();
        if (target > now) vTaskDelay(pdMS_TO_TICKS((uint32_t)((target - now) / 1000)));

        /* 1200..1900 Hz in 6.25 Hz steps - JS8's own tone spacing and range. */
        double tone = 1200.0 + (double)(i % 112) * 6.25;
        char   buf[24];
        snprintf(buf, sizeof(buf), "TA%.2f;", tone);

        int64_t a = esp_timer_get_time();
        esp_err_t err;
        if (logged) {
            err = cat_send_raw_cmd("%s", buf);
        } else {
            err = cat_tx(buf, strlen(buf), 200);
        }
        int64_t b = esp_timer_get_time();

        if (err != ESP_OK) out->fails++;
        out->w_us[i]    = (int32_t)(b - a);
        out->slip_us[i] = (int32_t)(a - target);
        out->n++;
    }

    /* Back to the idle the rest of this file treats as "not transmitting".
     * Nothing was keyed, so this restores a register, not a state - but it
     * leaves the radio in the condition every other TA writer leaves it in. */
    cat_send_raw_cmd("TA0;");
    cat_poll_release(CAT_HOLD_TX_BURST);

    /* Summary in the capture, so the measurement survives without the JSON. */
    int32_t *sw = malloc(sizeof(int32_t) * (size_t)out->n);
    int32_t *ss = malloc(sizeof(int32_t) * (size_t)out->n);
    if (sw && ss) {
        memcpy(sw, out->w_us,    sizeof(int32_t) * (size_t)out->n);
        memcpy(ss, out->slip_us, sizeof(int32_t) * (size_t)out->n);
        qsort(sw, (size_t)out->n, sizeof(int32_t), cmp_i32);
        qsort(ss, (size_t)out->n, sizeof(int32_t), cmp_i32);
        ESP_LOGI(TAG, "TA probe write us: min %ld p50 %ld p90 %ld p99 %ld max %ld (n=%d, fails=%d)",
                 (long)sw[0], (long)pct_i32(sw, out->n, 50), (long)pct_i32(sw, out->n, 90),
                 (long)pct_i32(sw, out->n, 99), (long)sw[out->n - 1], out->n, out->fails);
        ESP_LOGI(TAG, "TA probe slip  us: min %ld p50 %ld p90 %ld p99 %ld max %ld",
                 (long)ss[0], (long)pct_i32(ss, out->n, 50), (long)pct_i32(ss, out->n, 90),
                 (long)pct_i32(ss, out->n, 99), (long)ss[out->n - 1]);
    }
    free(sw);
    free(ss);
    return ESP_OK;
}

// Pauses the poll for the whole burst and blocks up to ~1.3 s (enough to span
// one second boundary). ESP_OK only if a flip was caught. Bails if another op
// already owns the CDC pipe (FT8 TX pauses the same poll flag).
esp_err_t cat_gps_tick_sync(int *out_hour, int *out_min, int *out_sec, int64_t *out_flip_us)
{
    if (!s_cdc_dev || !s_cat_ready) return ESP_ERR_INVALID_STATE;
    if (cat_poll_held_by_other(CAT_HOLD_TIME_SYNC)) {
        ESP_LOGI(TAG, "GPS tick skipped - %s holds the link", hold_name(s_poll_holds));
        return ESP_ERR_INVALID_STATE;   // a burst owns the pipe
    }

    cat_poll_hold(CAT_HOLD_TIME_SYNC);
    int       prev_tod      = -1;       /* seconds of day - see the GP version */
    int64_t   prev_resp_us  = 0;
    int64_t   bracket_us    = 0;
    int       rejected      = 0;
    esp_err_t result        = ESP_ERR_TIMEOUT;
    int64_t   start         = esp_timer_get_time();

    /* ⭐ ONE ARRIVAL MUST NOT BE READ TWICE. s_tm_resp_len is zeroed below, the
     * async RX handler refills it AND stamps s_tm_resp_us, and a reply landing
     * after this pass's 50 ms wait is still sitting there when the next pass
     * looks. Taken as a second reading it yields a 1-2 ms "bracket", which two
     * CAT round trips cannot be, and the midpoint is then a whole poll interval
     * wrong. Instrumented 2026-10-07 after the tick was accepted on exactly 1
     * poll in 5; the sawtooth itself turned out to be our own clock push
     * (676031f), but the reuse is real, so the stamp is checked rather than
     * assumed. The same guard is in cat_gps_gp_sync(). */
    int64_t last_seen  = 0;

    while (esp_timer_get_time() - start < 1300000) {   // ~1.3 s cap: spans any 1 s boundary
        s_tm_resp_len = 0;
        if (cat_tx("TM;", 3, 100) != ESP_OK)
            break;
        // Wait briefly for the async RX handler to stamp + fill the response.
        for (int i = 0; i < 25 && s_tm_resp_len == 0; i++) vTaskDelay(pdMS_TO_TICKS(2));
        int h, m, s;
        if (!parse_tm_resp(&h, &m, &s)) continue;
        if (s_tm_resp_us == last_seen) continue;   // same arrival, not a new reading
        last_seen = s_tm_resp_us;
        /* ⭐ EXACTLY +1 SECOND, OR IT IS NOT A BOUNDARY. The corrupt reply was
         * caught on GP (nine seconds out of place between two correct ones
         * 6 ms apart), but nothing makes TM; immune: it is the same radio, the
         * same link, and parse_tm_resp() range-checks the same way. Swept here
         * rather than waiting to be bitten. See cat_gps_gp_sync() for the
         * measurement and for why a rejected reply drops the bracket. */
        int tod  = h * 3600 + m * 60 + s;
        int step = (prev_tod >= 0) ? (tod - prev_tod) : 0;
        if (step < 0) step += 86400;                  // midnight
        if (prev_tod >= 0 && step != 0 && step != 1) {
            rejected++;
            ESP_LOGW(TAG, "TM reply rejected: %02d:%02d:%02d jumps %d s from "
                          "%02d:%02d:%02d - corrupt, not a boundary",
                     h, m, s, step, prev_tod / 3600, (prev_tod / 60) % 60, prev_tod % 60);
            prev_tod     = -1;
            prev_resp_us = 0;
            continue;
        }
        if (prev_tod >= 0 && step == 1) {             // the tick
            /* ⭐ MIDPOINT, NOT THE ARRIVAL - 2026-09-23.
             *
             * This used to hand back s_tm_resp_us, the arrival of the reading
             * that FIRST showed the new second, and apply_gps_tick() treats
             * what it is given as the instant the second flipped (h:m:s.000).
             * Those are not the same thing and the difference is one-directional:
             * the flip happens, then we only learn about it on the NEXT poll,
             * and only after a CAT round trip. Both terms are positive, so the
             * reported flip was always LATE, never early - a systematic bias,
             * not noise.
             *
             * Measured on bench dev with a QMX+ whose GPS was genuinely locked:
             * a rock-steady 445-478 ms disagreement with SNTP across eight
             * consecutive 5-minute checks, drifting only ~16 ppm (the Tab5's
             * own crystal against GPS) - far too stable to be jitter, and it
             * held the unit below the 300 ms confirm threshold for ever, so a
             * good GPS never got recognised. Steffen OZ1LAV and John Schindler
             * (W5JSS) both sat at "no GPS" on real GPS-equipped radios.
             *
             * What we actually know is a BRACKET: the second changed somewhere
             * between the poll that still read s-1 and the poll that read s.
             * Both readings carry the same round trip, so it cancels in the
             * midpoint, which is an unbiased estimate of the true flip with an
             * error of at most half the bracket. bracket_us is logged so the
             * remaining uncertainty is visible rather than assumed. */
            *out_hour = h; *out_min = m; *out_sec = s;
            bracket_us   = s_tm_resp_us - prev_resp_us;
            *out_flip_us = prev_resp_us + bracket_us / 2;
            result = ESP_OK;
            break;
        }
        prev_tod     = tod;
        prev_resp_us = s_tm_resp_us;
    }

    cat_poll_release(CAT_HOLD_TIME_SYNC);
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "GPS tick: %02d:%02d:%02d boundary caught (bracket %lld ms, "
                      "+/-%lld ms, %d rejected)",
                 *out_hour, *out_min, *out_sec,
                 (long long)(bracket_us / 1000), (long long)(bracket_us / 2000), rejected);
    }
    else
        ESP_LOGW(TAG, "GPS tick: no second flip caught in 1.3 s (err=%d)", result);
    return result;
}

// Orderly CAT shutdown, for when the host is about to stop existing (a reflash)
// rather than the radio going away. See util/usb_shutdown.h for why.
//
// Reuses the EXACT close discipline the EVT_DEV_GONE path uses, and for the same
// reason: poll_task can be mid-retry on this handle, and two tasks touching one
// cdc_acm_dev_hdl_t corrupted the host driver's state badly enough to abort the
// device (Dirk DK7CVD, 2026-06-29). Clear the handle first so poll_task's own
// `while (s_cdc_dev != NULL)` lets it exit, wait for it, and only then close.
void cat_usb_shutdown(void)
{
    cdc_acm_dev_hdl_t dev = s_cdc_dev;
    if (!dev) {
        ESP_LOGI(TAG, "shutdown: no CAT device open");
        return;
    }

    // Put the radio back in receive before dropping the link. If a TX burst is
    // in flight the QMX is keyed, and a host that vanishes mid-burst leaves it
    // that way - the one outcome worse than a wedged USB port.
    ESP_LOGI(TAG, "shutdown: returning the radio to RX");
    const char *rx = "TA0;RX;";
    /* ⛔ NOT cat_tx(). `dev` is this function's own copy, and the ordering
     * below - write, THEN clear s_cdc_dev, THEN wait for poll_task - is the
     * discipline the comment above describes. cat_tx() reads the global, so
     * routing this would make the last RX command depend on the very handle
     * this function is in the middle of retiring. */
    tx_hist_note(rx, strlen(rx));
    cdc_acm_host_data_tx_blocking(dev, (const uint8_t *)rx, strlen(rx), 200);

    s_cdc_dev = NULL;
    s_cat_ready = false;
    int wait_ms = 0;
    while (s_poll_task != NULL && wait_ms < 1500) {
        vTaskDelay(pdMS_TO_TICKS(20));
        wait_ms += 20;
    }
    if (s_poll_task != NULL)
        ESP_LOGW(TAG, "shutdown: poll_task still running after %dms, closing anyway", wait_ms);

    cdc_acm_host_close(dev);
    ESP_LOGI(TAG, "shutdown: CAT closed cleanly");
}

// #146: called by ft8_tx when a burst could not deliver TA0; or RX;. The poll
// task owns the pipe, so it - not the TX path - is what keeps trying, on every
// cycle that succeeds, until the radio is demonstrably back in receive.
void cat_request_force_rx(void)
{
    s_force_rx_pending = true;
    ESP_LOGE(TAG, "⚠ a TX stop command was lost - the radio may still be "
                  "transmitting; will re-assert RX; as soon as CAT recovers");
}

bool cat_force_rx_pending(void) { return s_force_rx_pending; }
