// Propagation feedback - see psk_rx.h.
//
// The response is flat XML, one self-closing <receptionReport .../> element per
// report, ~1 KB for a handful. Parsed with a plain attribute scan rather than
// an XML library: there is no nesting to track, and pulling in a parser for
// this shape would cost more internal RAM than the whole feature.
//
// Verified against the live collector before this was written (2026-08-09):
//   <receptionReport receiverCallsign="EI4HQ" receiverLocator="IO51UU"
//     senderCallsign="DL2JRM" senderLocator="JO60jx12ta" frequency="14035000"
//     flowStartSeconds="1786254898" mode="CW" isSender="1"
//     receiverDXCC="Ireland" receiverDXCCCode="EI" sNR="5" />
// A query for a callsign with no activity returns a well-formed document with
// no report elements, which is the normal quiet case and not an error.

#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "psk_rx.h"
#include "net/net_quiet.h"
#include "audio/rx_audio.h"
#include "net/bg_feed_gate.h"
#include "storage/settings.h"
#include "util/maidenhead.h"
#include "wifi/wifi.h"
#include "util/psram_task.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

static const char *TAG = "psk_rx";

// PSK Reporter asks that the same query is not repeated more often than every
// five minutes, and enforces it. This is the floor for BOTH the periodic cycle
// and any refresh request, so an operator tapping a refresh button cannot get
// us rate-limited.
#define PSK_RX_MIN_INTERVAL_S 300

// The response buffer must hold a DAY of reports, not a handful. At 16 KB it
// held roughly 40-55 <receptionReport> elements and on_data() dropped the rest
// on the floor with a bare `return ESP_OK` - no warning, no counter, nothing in
// a diag log. Randy N4OPI saw the result as "PSK Reporter direct via the web
// reports dozens of spots in the last 12 hrs ... the Panadapter reports no one
// has heard me", with recent contacts present and older ones gone.
//
// A silent cut is the real defect here, not the size: a truncated answer and a
// quiet band look identical, which is the same unverifiability trap the USB
// patch counters exist to close (#189). Both limits are now generous AND both
// say so when they bite.
//
// ⚠ 2026-11-26: "recent contacts present and older ones gone" was most likely
// the collector's ONE-HOUR answer (psk_rx.h, PSK_RX_WINDOW_S), not this cap.
// 64 KB -> 256 KB (PSRAM): a busy FT8 station returned 70 KB for 11 minutes
// with lastseqno and ~330 KB for the hour a first query gets.
#define RESP_CAP              (256 * 1024)

static psk_rx_report_t  *s_store;         // PSRAM
static int               s_count;
static bool              s_truncated;     // the set on display is not the whole answer
static SemaphoreHandle_t s_lock;
static int64_t           s_last_ok_us;
static int64_t           s_last_try_us;
static volatile bool     s_refresh_req;
/* Accumulation (2026-11-26, see PSK_RX_WINDOW_S in the header). Only the
 * psk_rx task writes these; readers take s_lock. */
static uint64_t          s_last_seq;        // lastSequenceNumber of the last complete answer
static int64_t           s_last_ok_unix;    // wall clock of the last good query
static int64_t           s_cover_from;      // see psk_rx_covered_from()

/* ⛔ WHY NO QUERY RAN. Randy N4OPI, 2026-11-26: "it never shows who has heard
 * me" on one unit. His log had no psk_rx line in 27 min, so no query ran - but
 * the modal said "Nobody has reported hearing you... it is not an error",
 * because an empty set read exactly like a quiet band. The task now records
 * what stopped it, and the web modal says so. Pointers to string literals. */
static const char * volatile s_hold;       // NULL = not held on the last pass
static volatile bool     s_task_up;
static volatile int      s_last_fail_status;   // 0 = last query OK or none yet

static bool lock_ms(int ms)
{
    return s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(ms)) == pdTRUE;
}
static void unlock(void) { if (s_lock) xSemaphoreGive(s_lock); }

// ---- parsing ---------------------------------------------------------------

// Copies the value of name="..." out of a single element. Returns false when
// the attribute is absent, which is normal - receiverLocator and sNR are both
// optional in practice.
static bool attr(const char *elem, const char *name, char *out, size_t out_sz)
{
    if (out && out_sz) out[0] = '\0';
    char pat[32];
    int n = snprintf(pat, sizeof(pat), "%s=\"", name);
    if (n <= 0 || (size_t)n >= sizeof(pat)) return false;
    const char *p = strstr(elem, pat);
    if (!p) return false;
    p += n;
    const char *e = strchr(p, '"');
    if (!e) return false;
    size_t len = (size_t)(e - p);
    if (!out || out_sz == 0) return true;
    if (len > out_sz - 1) len = out_sz - 1;
    memcpy(out, p, len);
    out[len] = '\0';
    return true;
}

bool psk_rx_parse_report(const char *elem, psk_rx_report_t *out)
{
    if (!elem || !out) return false;
    memset(out, 0, sizeof(*out));
    out->distance_km = -1;
    out->bearing_deg = -1;

    if (!attr(elem, "receiverCallsign", out->rx_call, sizeof(out->rx_call))) return false;
    if (!out->rx_call[0]) return false;

    attr(elem, "receiverLocator", out->rx_grid, sizeof(out->rx_grid));
    attr(elem, "receiverDXCC",    out->rx_dxcc, sizeof(out->rx_dxcc));
    attr(elem, "mode",            out->mode,    sizeof(out->mode));

    char buf[24];
    if (attr(elem, "frequency", buf, sizeof(buf)))        out->freq_hz    = (uint32_t)strtoul(buf, NULL, 10);
    if (attr(elem, "flowStartSeconds", buf, sizeof(buf))) out->heard_unix = (int64_t)strtoll(buf, NULL, 10);
    // sNR is genuinely optional and legitimately negative - "no value" and
    // "-13 dB" must not collapse to the same thing, so absence is recorded as
    // a sentinel rather than 0, which is a perfectly ordinary report.
    out->snr_db = attr(elem, "sNR", buf, sizeof(buf)) ? (int16_t)atoi(buf) : (int16_t)-32768;
    return true;
}

// Fills in distance/bearing from our own grid. Separate from parsing so the
// parser stays pure string work and can be self-tested with no settings.
static void add_geometry(psk_rx_report_t *r, bool have_me, double my_lat, double my_lon)
{
    if (!have_me || !r->rx_grid[0]) return;
    double la, lo;
    if (!maidenhead_to_latlon(r->rx_grid, &la, &lo)) return;
    r->distance_km = (int32_t)(haversine_km(my_lat, my_lon, la, lo) + 0.5);
    r->bearing_deg = (int16_t)(bearing_deg(my_lat, my_lon, la, lo) + 0.5);
}

// ---- accessors -------------------------------------------------------------

int psk_rx_get(psk_rx_report_t *out, int max)
{
    if (!out || max <= 0 || !lock_ms(50)) return 0;
    int n = s_count < max ? s_count : max;
    memcpy(out, s_store, (size_t)n * sizeof(psk_rx_report_t));
    unlock();
    return n;
}

int psk_rx_count(void)
{
    if (!lock_ms(50)) return 0;
    int n = s_count;
    unlock();
    return n;
}

int psk_rx_unique_receivers(void)
{
    if (!lock_ms(50)) return 0;
    int uniq = 0;
    for (int i = 0; i < s_count; i++) {
        bool seen = false;
        for (int j = 0; j < i && !seen; j++)
            if (strcasecmp(s_store[i].rx_call, s_store[j].rx_call) == 0) seen = true;
        if (!seen) uniq++;
    }
    unlock();
    return uniq;
}

bool psk_rx_is_truncated(void)
{
    if (!lock_ms(50)) return false;
    bool t = s_truncated;
    unlock();
    return t;
}

int psk_rx_max_distance_km(void)
{
    if (!lock_ms(50)) return -1;
    int best = -1;
    for (int i = 0; i < s_count; i++)
        if (s_store[i].distance_km > best) best = s_store[i].distance_km;
    unlock();
    return best;
}

const char *psk_rx_hold_reason(void) { return s_task_up ? s_hold : "receiver task not running"; }
int  psk_rx_last_fail_status(void)    { return s_last_fail_status; }

int64_t psk_rx_covered_from(void)
{
    if (!lock_ms(50)) return 0;
    int64_t v = s_cover_from;
    unlock();
    return v;
}

int psk_rx_age_s(void)
{
    if (!s_last_ok_us) return -1;
    return (int)((esp_timer_get_time() - s_last_ok_us) / 1000000);
}

void psk_rx_request_refresh(void) { s_refresh_req = true; }

// ---- fetch -----------------------------------------------------------------

typedef struct { char *buf; size_t len, cap; size_t dropped; } resp_buf_t;

static esp_err_t on_data(esp_http_client_event_t *evt)
{
    if (evt->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
    resp_buf_t *r = (resp_buf_t *)evt->user_data;
    if (!r) return ESP_OK;
    if (r->len + 1 >= r->cap) { r->dropped += (size_t)evt->data_len; return ESP_OK; }
    size_t avail = r->cap - r->len - 1;
    size_t n = (size_t)evt->data_len < avail ? (size_t)evt->data_len : avail;
    memcpy(r->buf + r->len, evt->data, n);
    r->len += n;
    r->buf[r->len] = '\0';
    // Count what would not fit. Silently discarding the tail is how a partial
    // answer came to look like an empty band - see RESP_CAP.
    r->dropped += (size_t)evt->data_len - n;
    return ESP_OK;
}

/* Same receiver, same band (1 MHz bucket), same mode = one entry. */
static bool same_key(const psk_rx_report_t *a, const psk_rx_report_t *b)
{
    return a->freq_hz / 1000000u == b->freq_hz / 1000000u &&
           strcasecmp(a->rx_call, b->rx_call) == 0 &&
           strcasecmp(a->mode, b->mode) == 0;
}

static int64_t wall_now(void)
{
    time_t t = time(NULL);
    return (t > 1700000000) ? (int64_t)t : 0;   /* 0 = no wall clock yet */
}

/* Parses one answer and MERGES it into the store; returns the number of
 * reports in the answer, -1 on no memory. *seq_out gets the answer's
 * lastSequenceNumber (0 if absent). */
static int parse_body(const char *xml, uint64_t *seq_out)
{
    /* ⛔ NARROW, never settings_load_all(): parse_body() runs UNDER
       psk_rx_task() via fetch_once(), and that task had a qmx_settings_t of
       its own - two 3888-byte copies live at once. Same shape as the
       dxcluster overflow of 2026-09-30. */
    char my_grid[8] = {0};
    settings_get_my_grid(my_grid, sizeof(my_grid));
    double my_lat = 0, my_lon = 0;
    bool have_me = my_grid[0] && maidenhead_to_latlon(my_grid, &my_lat, &my_lon);

    // Build into a local list, then swap under one lock - a reader must never
    // see a half-replaced table (the same discipline spots.c documents).
    psk_rx_report_t *tmp = heap_caps_malloc(sizeof(psk_rx_report_t) * PSK_RX_MAX,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!tmp) return -1;

    *seq_out = 0;
    {
        const char *q = strstr(xml, "<lastSequenceNumber");
        char v[24];
        if (q) {
            const char *e = strchr(q, '>');
            size_t len = e ? (size_t)(e - q) : 0;
            static char sq[96];
            if (len && len < sizeof(sq)) {
                memcpy(sq, q, len); sq[len] = '\0';
                if (attr(sq, "value", v, sizeof(v))) *seq_out = strtoull(v, NULL, 10);
            }
        }
    }

    /* Start from what the store holds, minus what has aged out of the day. */
    const int64_t now = wall_now();
    int kept = 0;
    bool evicted = false;
    if (lock_ms(1000)) {
        for (int i = 0; i < s_count; i++)
            if (!now || s_store[i].heard_unix >= now - PSK_RX_WINDOW_S) tmp[kept++] = s_store[i];
        evicted = s_truncated;
        unlock();
    }

    // File-static, not a local: this whole path runs only on psk_rx_task (the
    // one caller of fetch_once), and 512 bytes of stack is real money here -
    // see CLAUDE.md, "Task stacks on this board are TINY".
    static EXT_RAM_BSS_ATTR char elem[512];

    /* ⛔ MERGE, NEVER REPLACE. Replacing the store with one answer is what
     * made the panel empty an hour after the operator stopped transmitting:
     * the collector serves only about the last hour (PSK_RX_WINDOW_S). */
    int n = 0;
    psk_rx_report_t r;
    const char *p = xml;
    while ((p = strstr(p, "<receptionReport")) != NULL) {
        const char *end = strchr(p, '>');
        if (!end) break;
        size_t len = (size_t)(end - p);
        if (len >= sizeof(elem)) len = sizeof(elem) - 1;
        memcpy(elem, p, len);
        elem[len] = '\0';
        p = end + 1;
        if (!psk_rx_parse_report(elem, &r)) continue;
        n++;
        int j = 0;
        while (j < kept && !same_key(&tmp[j], &r)) j++;
        if (j < kept) {                              /* known: keep the newest */
            if (r.heard_unix > tmp[j].heard_unix) {
                add_geometry(&r, have_me, my_lat, my_lon);
                tmp[j] = r;
            }
            continue;
        }
        if (kept < PSK_RX_MAX) {
            add_geometry(&r, have_me, my_lat, my_lon);
            tmp[kept++] = r;
            continue;
        }
        int old = 0;                                 /* full: the oldest makes room */
        for (int k = 1; k < kept; k++) if (tmp[k].heard_unix < tmp[old].heard_unix) old = k;
        if (r.heard_unix > tmp[old].heard_unix) {
            add_geometry(&r, have_me, my_lat, my_lon);
            tmp[old] = r;
        }
        evicted = true;
    }
    if (evicted && kept >= PSK_RX_MAX)
        ESP_LOGW(TAG, "store full (%d receiver/band/mode entries) - the oldest made room", PSK_RX_MAX);

    /* Newest first, as psk_rx_get() promises. Insertion sort: <= 384 entries. */
    for (int i = 1; i < kept; i++) {
        psk_rx_report_t x = tmp[i];
        int k = i - 1;
        while (k >= 0 && tmp[k].heard_unix < x.heard_unix) { tmp[k + 1] = tmp[k]; k--; }
        tmp[k + 1] = x;
    }

    if (lock_ms(1000)) {
        memcpy(s_store, tmp, sizeof(psk_rx_report_t) * (size_t)kept);
        s_count = kept;
        s_truncated = evicted && kept >= PSK_RX_MAX;
        unlock();
    }
    heap_caps_free(tmp);
    return n;
}

static void fetch_once(const char *mycall)
{
    char *buf = heap_caps_malloc(RESP_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) { ESP_LOGW(TAG, "no PSRAM for the response buffer"); return; }
    buf[0] = '\0';
    resp_buf_t ctx = { buf, 0, RESP_CAP, 0 };

    /* lastseqno: only records newer than the previous answer (tested 2026-11-26:
     * 219 reports, all newer, instead of the whole hour).
     * Smaller answers for us and less work for a free service. A record we
     * already hold is merged as a no-op, so an overlap costs nothing. */
    char url[224];
    int ul = snprintf(url, sizeof(url),
             "https://retrieve.pskreporter.info/query?senderCallsign=%s"
             "&flowStartSeconds=-%d&rronly=1", mycall, PSK_RX_WINDOW_S);
    if (s_last_seq && ul > 0 && ul < (int)sizeof(url))
        snprintf(url + ul, sizeof(url) - (size_t)ul, "&lastseqno=%llu",
                 (unsigned long long)(s_last_seq + 1));

    esp_http_client_config_t cfg = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = 20000,
        .event_handler     = on_data,
        .user_data         = &ctx,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) { heap_caps_free(buf); return; }
    // Identify ourselves. The collector is a free service run by one person and
    // asks that clients be attributable.
    esp_http_client_set_header(client, "User-Agent", "qmx-panadapter (github.com/SteffenLav/qmx-panadapter)");

    /* No webserver_ws_set_paused() - periodic background fetch, same reason as
     * net/spots.c, where the measurement is. The pause is for user-initiated
     * transfers only. */
    esp_err_t err = esp_http_client_perform(client);
    int status = (err == ESP_OK) ? esp_http_client_get_status_code(client) : -1;
    esp_http_client_cleanup(client);

    if (status == 200) {
        uint64_t seq = 0;
        int n = parse_body(buf, &seq);
        if (n >= 0) {
            s_last_ok_us = esp_timer_get_time();
            s_last_fail_status = 0;
            if (ctx.dropped) {
                // Say it out loud. This is the failure that used to be
                // indistinguishable from "nobody heard you".
                ESP_LOGW(TAG, "response did not fit: kept %u B, dropped %u B - "
                              "reports beyond the cut were never parsed",
                         (unsigned)ctx.len, (unsigned)ctx.dropped);
                if (lock_ms(200)) { s_truncated = true; unlock(); }
            }
            /* Advance lastseqno even past a cut answer. The collector lists
             * newest first (measured 2026-11-26), so a cut loses the OLDEST
             * records; not advancing would re-read the same over-full hour on
             * every query and never catch up. */
            if (seq) s_last_seq = seq;
            /* Coverage: continuous since the first good query of this run,
             * minus the hour that query returned. A gap longer than that hour
             * is a hole, so coverage restarts after it. */
            const int64_t now = wall_now();
            if (now) {
                int64_t from;
                if (lock_ms(200)) {
                    if (!s_last_ok_unix || now - s_last_ok_unix > PSK_RX_API_WINDOW_S || !s_cover_from)
                        s_cover_from = now - PSK_RX_API_WINDOW_S;
                    if (s_cover_from < now - PSK_RX_WINDOW_S) s_cover_from = now - PSK_RX_WINDOW_S;
                    from = s_cover_from;
                    unlock();
                } else from = 0;
                s_last_ok_unix = now;
                ESP_LOGI(TAG, "%d new report(s) of %s; holding %d entries from %d receiver(s), "
                              "furthest %d km, complete for the last %lld min%s",
                         n, mycall, psk_rx_count(), psk_rx_unique_receivers(), psk_rx_max_distance_km(),
                         from ? (long long)((now - from) / 60) : -1LL,
                         psk_rx_is_truncated() ? " [PARTIAL - see warning above]" : "");
            }
        }
    } else {
        // A 4xx here usually means we queried too often. Backing off is the
        // only correct response - retrying harder is how a client gets banned.
        ESP_LOGW(TAG, "query failed (status=%d err=0x%x)", status, err);
        s_last_fail_status = status;   // -1 = no HTTP answer at all
    }
    heap_caps_free(buf);
}

static void psk_rx_task(void *arg)
{
    (void)arg;
    s_task_up = true;
    for (;;) {
        for (int i = 0; i < 20; i++) {          // 500 ms granularity for a prompt refresh
            vTaskDelay(pdMS_TO_TICKS(500));
            if (s_refresh_req) break;
        }
        bool asked = s_refresh_req;
        s_refresh_req = false;

        /* Narrow, same reason as parse_body() above. */
        char my_call[16] = {0};
        settings_get_my_callsign(my_call, sizeof(my_call));
        if (!settings_get_psk_rx_en()) { s_hold = "switched off"; continue; }
        if (!my_call[0])               { s_hold = "no callsign set"; continue; }
        if (!wifi_is_connected())      { s_hold = "WiFi not connected"; continue; }
        // net_quiet: this query's response cap is 64 KB and it comes over TLS -
        // by far the largest periodic allocation on the device. Not during an
        // update, where internal free has been measured at 5 KB. See net_quiet.h.
        // Also not while RX audio is on (2026-09-20) - the single largest
        // periodic allocation on the device is exactly what audio needs the
        // room back from.
        if (net_quiet_active())        { s_hold = "a firmware update is running"; continue; }
        if (bg_feed_gate_active())     { s_hold = "a full-screen page is open on the Tab5"; continue; }
        if (rx_audio_holds_off_feeds()) { s_hold = "RX audio is on (Tab5 speaker or web audio)"; continue; }
        s_hold = NULL;

        // One floor for both paths. An operator hammering a refresh button must
        // not be able to breach the collector's stated rate limit.
        int64_t now = esp_timer_get_time();
        int64_t since = (now - s_last_try_us) / 1000000;
        if (s_last_try_us && since < PSK_RX_MIN_INTERVAL_S) {
            if (asked) ESP_LOGI(TAG, "refresh ignored - %lld s since last query, minimum is %d",
                                (long long)since, PSK_RX_MIN_INTERVAL_S);
            continue;
        }
        s_last_try_us = now;
        fetch_once(my_call);
    }
}

void psk_rx_init(void)
{
    if (s_store) return;
    s_store = heap_caps_calloc(PSK_RX_MAX, sizeof(psk_rx_report_t),
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_lock  = xSemaphoreCreateMutex();
    if (!s_store || !s_lock) { ESP_LOGE(TAG, "init failed"); return; }
    // 8192, not the 4096 this first shipped with: the TLS handshake inside
    // esp_http_client_perform() runs on THIS stack and overflowed it every
    // time - a "Stack protection fault ... task psk_rx" crash loop, with
    // SHA-256 round constants sitting in the register dump. spots.c does the
    // same HTTPS work on 6144; this task also carries a qmx_settings_t, so it
    // gets more. Do not trim it back.
    // 8192 -> 11264: two qmx_settings_t locals in this file, generous not
    // incremental - see sd_archive.c's comment for why.
    psram_task_create(psk_rx_task, "psk_rx", 13312, NULL, 2, tskNO_AFFINITY);
    ESP_LOGI(TAG, "propagation feedback ready (query every %d s when enabled)",
             PSK_RX_MIN_INTERVAL_S);
}

// ---- self-test -------------------------------------------------------------

bool psk_rx_selftest(void)
{
    // Captured verbatim from the live collector, 2026-08-09. If the collector
    // ever changes its attribute names this fails at boot instead of silently
    // reporting "nobody is hearing you" forever, which is indistinguishable
    // from a genuinely dead band and is the whole risk with this feature.
    static const char *ELEM =
        "<receptionReport receiverCallsign=\"EI4HQ\" receiverLocator=\"IO51UU\" "
        "senderCallsign=\"DL2JRM\" senderLocator=\"JO60jx12ta\" frequency=\"14035000\" "
        "flowStartSeconds=\"1786254898\" mode=\"CW\" isSender=\"1\" "
        "receiverDXCC=\"Ireland\" receiverDXCCCode=\"EI\" sNR=\"5\" /";
    psk_rx_report_t r;
    bool ok = true;
    if (!psk_rx_parse_report(ELEM, &r)) { ESP_LOGE(TAG, "selftest: parse failed"); return false; }
    if (strcmp(r.rx_call, "EI4HQ") != 0)   { ESP_LOGE(TAG, "selftest: rx_call '%s'", r.rx_call); ok = false; }
    if (strcmp(r.rx_grid, "IO51UU") != 0)  { ESP_LOGE(TAG, "selftest: rx_grid '%s'", r.rx_grid); ok = false; }
    if (strcmp(r.rx_dxcc, "Ireland") != 0) { ESP_LOGE(TAG, "selftest: dxcc '%s'", r.rx_dxcc); ok = false; }
    if (strcmp(r.mode, "CW") != 0)         { ESP_LOGE(TAG, "selftest: mode '%s'", r.mode); ok = false; }
    if (r.freq_hz != 14035000u)            { ESP_LOGE(TAG, "selftest: freq %lu", (unsigned long)r.freq_hz); ok = false; }
    if (r.snr_db != 5)                     { ESP_LOGE(TAG, "selftest: snr %d", r.snr_db); ok = false; }
    if (r.heard_unix != 1786254898LL)      { ESP_LOGE(TAG, "selftest: time %lld", (long long)r.heard_unix); ok = false; }

    // A negative SNR must survive, and must not be confused with "absent".
    psk_rx_report_t r2;
    if (!psk_rx_parse_report("<receptionReport receiverCallsign=\"K1ABC\" sNR=\"-13\" /", &r2) ||
        r2.snr_db != -13) { ESP_LOGE(TAG, "selftest: negative SNR"); ok = false; }

    // No sNR attribute at all -> sentinel, not 0 (0 dB is an ordinary report).
    psk_rx_report_t r3;
    if (!psk_rx_parse_report("<receptionReport receiverCallsign=\"K1ABC\" mode=\"FT8\" /", &r3) ||
        r3.snr_db != (int16_t)-32768) { ESP_LOGE(TAG, "selftest: missing SNR sentinel"); ok = false; }

    // No receiver callsign is not a report.
    psk_rx_report_t r4;
    if (psk_rx_parse_report("<receptionReport senderCallsign=\"OZ1LAV\" /", &r4)) {
        ESP_LOGE(TAG, "selftest: accepted a report with no receiver"); ok = false;
    }

    ESP_LOGI(TAG, "selftest: %s", ok ? "PASS" : "FAIL");
    return ok;
}
