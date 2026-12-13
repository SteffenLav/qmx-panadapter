// Live spots store + every HTTP fetcher that feeds it: POTA (api.pota.app)
// directly, and SOTA, RBN and the DX cluster all via spothole.app - see
// spots.h's 2026-11-06 comment for why the latter two moved here from their
// own telnet clients (net/rbn.c, net/dxcluster.c, both now deleted).
//
// Sizing, measured against the live API 2026-08-04: 94 spots in 39.6 KB, mixed
// SSB/CW/FT8. So one fetch is a ~40 KB body - trivial to parse, but far too
// big for internal RAM, hence the PSRAM response buffer (and CLAUDE.md's rule
// that anything under 16 KB silently lands in internal RAM cuts the other way
// here: this is deliberately a big allocation so it goes where we want).
//
// WiFi discipline: this board's esp_hosted link is fragile under concurrent
// load, which is why the LoTW import and the QRZ/eQSL uploads all quiet the
// spectrum WebSocket for their duration. A 40 KB fetch once a minute is far
// lighter than those, but it follows the same rule for the same reason.

#include "spots.h"
#include "feat/spot_alert.h"
#include "util/mem_ledger.h"   // DMA-pool bracket, 2026-10-04
#include "net/net_quiet.h"
#include "net/bg_feed_gate.h"
#include "spot_sig.h"         // spot_sig_for() - the ADIF SIG for a reference
#include "wifi.h"             // wifi_is_connected
#include "storage/settings.h"
#include "util/psram_task.h"
#include "ui/ui.h"            // ui_get_band_str() - RBN/cluster band filter
#include "net/qrz_coords.h"   // self-spot position fallback when spothole has none
#include "util/geo_coords.h"  // self-spot position fallback, country centroid

#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_app_desc.h"     // esp_app_get_description() - for the User-Agent
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "cJSON.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include <string.h>
#include <stdlib.h>
#include <time.h>

static const char *TAG = "spots";

#define POTA_URL       "https://api.pota.app/spot/activator"
// Sized for the LARGER of the two bodies. POTA measured ~40 KB; a SOTA response
// runs ~1.25 KB per record (spothole records carry flags, lat/long, zones, DXCC
// and a nested sig_refs array), so the 60-record cap below is ~75 KB. This has
// to hold it WHOLE: on_data() truncates safely at the cap, but a truncated body
// fails cJSON_Parse, which would cost every SOTA spot rather than the last few.
// PSRAM, allocated per fetch and freed straight after.
#define RESP_CAP       (160 * 1024)
#define FETCH_PERIOD_S 60              // POTA spots carry an ~expire of minutes
#define RETRY_PERIOD_S 20              // after a failure

// spothole.app - Ian Renton M0TRT's aggregator, use granted 2026-08-10. ONE
// constant on purpose: v2 endpoints exist and v1 keeps working, so moving is a
// literal v1->v2 swap here and nowhere else.
#define SPOTHOLE_BASE  "https://spothole.app/api/v1"

// What we ask spothole for, and why each parameter is there. The unfiltered
// /spots body is 862 KB (measured), so filtering server-side is not an
// optimisation, it is the difference between usable and not.
//
//   sig=SOTA       the PROGRAMME, not the feed: this also catches a SOTA
//                  activation posted to a DX cluster, which source=SOTA misses.
//   band=...       HF plus 6 m only. SOTA is largely a VHF/UHF game (the first
//                  probe came back full of 2 m FM), and the QMX cannot tune it.
//   allow_qrt=false spothole DEFAULTS THIS TO TRUE. A station that has packed up
//                  and gone down the hill is worse than no spot at all.
//   dedupe=true    latest spot per callsign; the store's own merge then keeps
//                  one entry per call+frequency.
//   max_age=600    SPOT_MAX_AGE_S (spots.h), the age every source and both
//                  lanes use. Was 3600 until 2026-11-29.
//   limit=60       the response-buffer budget above. Newest first, so a busy
//                  weekend loses the oldest rather than the nearest.
#define SOTA_QUERY \
    "sig=SOTA" \
    "&band=160m,80m,60m,40m,30m,20m,17m,15m,12m,11m,10m,6m" \
    "&allow_qrt=false&dedupe=true&max_age=600&limit=60"   /* = SPOT_MAX_AGE_S; was 3600 */

// SOTA moves slower than POTA (a summit activation is a walk up and an hour on
// the air), so once every two minutes is plenty - and it halves what we cost a
// server we were lent.
#define SOTA_PERIOD_S     120
// On failure this backs OFF, doubling to a quarter of an hour, where POTA
// retries SOONER (20 s). That asymmetry is the whole point: spothole is a hobby
// box its owner says he occasionally breaks, so its being down has to be an
// ordinary state we ride out quietly - not something we hammer. Held spots stay
// on screen and age out on their own; nothing is shown to the operator.
#define SOTA_BACKOFF_MAX_S 900

// RBN + DX cluster, moved here 2026-11-06 from their own telnet clients
// (net/rbn.c, net/dxcluster.c - both deleted).
//
// ⛔ THE WRONG TURN, and it cost from 2026-11-06 to 2026-11-19: this said
// "spothole already splits a spot's `source` field into RBN or Cluster for us,
// so ONE query serves both". It does not. `source` holds the PROVIDER's name -
// "RBN FT8" and "RBN CW/RTTY", never the bare "RBN" we asked for and compared
// against. Both the URL filter and collect_spothole_source() matched it
// exactly, so the RBN half collected NOTHING for thirteen days. It went
// unnoticed because Ian had RBN disabled on his server for most of that time,
// which made an empty result look like the expected one.
//
// ⛔ AND ONE QUERY CANNOT SERVE BOTH ANYWAY. Measured 2026-11-19 with the
// source names corrected, at this file's own limit of 80 on one band:
//
//     20m   RBN FT8 65 | RBN CW/RTTY 15 | Cluster  0
//     40m   RBN FT8 67 | RBN CW/RTTY 12 | Cluster  1
//
// RBN FT8 is a firehose and takes the whole budget, so a shared query silently
// starves the DX cluster - the half that works today and carries the spots the
// operator actually uses. Hence TWO fetches, each with its own limit. Ian ships
// both RBN providers with enabled_by_default_in_web_ui:false for the same
// reason.
//
//   band=<current band only>  RBN especially is a global firehose - the old
//                             telnet client kept only the currently-tuned
//                             band for the same reason (its refresh_band()).
//                             Omitted when the band is unknown ("---"),
//                             failing open exactly as that code did.
//   dedupe=true               latest report per callsign - the old client's
//                             "keep the strongest SNR" tie-break is gone with
//                             the SNR field itself (see spots.h).
//   max_age=900               RBN's old RBN_TTL_S was 600 (10 min); widened
//                             slightly since this is now a periodic poll, not
//                             a continuous feed re-spotting every couple of
//                             minutes on its own.
#define RBN_CLUSTER_PERIOD_S      60
#define RBN_CLUSTER_BACKOFF_MAX_S 900
#define RBN_CLUSTER_MAX_AGE_S     SPOT_MAX_AGE_S   /* was 900; one age for every source (spots.h) */
// ⭐ 40, and CW/RTTY ONLY. The operator, 2026-11-19, looking at the lane with
// the RBN finally working: *"but why would we need all those spots anyways -
// there is too many....."* He is right, and the measurement says which half to
// cut. On one poll, 20 m and 40 m:
//
//     both RBN providers, limit 80    CW 13  FT4 12  FT8 55     10.8 KB
//     RBN CW/RTTY only,   limit 40    CW 39  RTTY 1              5.4 KB
//
// RBN FT8 is 55-62 of every 80 and is the wrong thing on a panadapter:
//   - FT8 lives in ONE 3 kHz slice, so the spots stack on a single frequency
//     and say nothing about where to tune;
//   - this firmware already DECODES FT8 and lists those stations on the FT8
//     page, so the skimmer reports duplicate what the operator has;
//   - they are what filled the 200-entry store, drove the lane's off-screen
//     counter to 109, and put 87 spots behind one tap target.
// What is left is 40 CW skimmer spots spread across the CW segment, which is
// what the RBN was for in the first place and what a panadapter can use.
//
// ⚠ This does NOT fix the waterfall re-blit latch (one tap still triggers it,
// measured). It removes most of the reasons to tap. The two are separate -
// see memory/project_bench1_panadapter_latches_at_08fps.md.
#define RBN_LIMIT                 40
#define CLUSTER_LIMIT             30   // its own budget, no longer starved

// ⛔ The RBN providers by their EXACT names. `source=RBN` returns [] (2 bytes,
// measured): the server matches the provider name, not a category. Listed in
// full rather than guessed at, and the client-side match below is a PREFIX so
// an "RBN PSK" added tomorrow arrives without a firmware change.
// ⛔ "+" FOR THE SPACE, NOT "%20". This string is concatenated INTO a
// snprintf format, where "%20F" is a conversion (width 20, 'F') and the build
// correctly refused it. Both encodings were measured to work on the server;
// "+" is the one that is also safe here. For the same reason the "/" in
// CW/RTTY is left raw rather than written "%2F".
#define RBN_SOURCES    "RBN+CW/RTTY"
// ⛔ NOT the bare "RBN" prefix any more. With RBN_SOURCES narrowed to
// CW/RTTY, a prefix match would still accept an "RBN FT8" record if one ever
// arrived in a response, quietly undoing the cut above. Matched in full.
#define RBN_PREFIX     "RBN CW/RTTY"

// ⭐ Ask for the fields we parse and nothing else. A spothole record carries 44
// fields; collect_spothole_source() reads 7 and the self-spot parser 6.
// Measured 2026-11-19 on one RBN query: 60,942 B -> 6,451 B, a 9.4x cut. That
// is what makes the split affordable - with the trim the two fetches together
// cost +7.8 KB/min over the old single one, without it +86 KB/min.
//
// ⛔ WHY THE BYTES AND NOT IAN'S REQUEST COUNT ARE THE BUDGET: http_get_json()
// below measures the shared SDIO link to the C6 at a median 32.5 KB/s and the
// spectrum stream at 10.3 KB/s - a third of it. An untrimmed 88 KB RBN poll is
// 2.7 s of that link every minute, competing with the waterfall. With the trim
// it is 0.3 s.
//
// ⚠ This is a SIZE optimisation and never a correctness one. If a future
// spothole ignores `fields` it returns whole records silently; at ~88 KB those
// still fit RESP_CAP (160 KB), so it degrades rather than breaks. Do not make
// any parse depend on a field being absent.
//
// ⚠ `rbn=true` looked like the cleaner filter and is NOT one - it returned 4
// POTA records in the same measurement. Name the sources.
#define SPOT_FIELDS    "&fields=source,freq,dx_call,qrt,mode,mode_type,time"
#define SELF_FIELDS    "&fields=dx_call,de_call,freq,de_latitude,de_longitude,time"

// Self-spotting (ui/spot_map_view.c) - "who hears my own CQ", independent of
// the band filter above (operator wants to know regardless of what the
// panadapter is currently showing - same reasoning the old rbn.c's
// handle_line() gave). A second, small query: dx_call_includes narrows
// server-side, then an EXACT strcasecmp below never trusts the substring
// match alone - the same discipline spots_activation_for_call() uses for the
// same reason (a loose match can misattribute who heard whom).
#define RBN_SELF_PERIOD_S      60
#define RBN_SELF_BACKOFF_MAX_S 900
#define RBN_SELF_MAX_AGE_S     600
#define RBN_SELF_LIMIT         20
#define RBN_SELF_MAX           100   // deduplicated skimmers held
#define RBN_SELF_TTL_S         (24 * 3600)   // matches the old rbn.c's cap

static spot_t           *s_store;              // PSRAM, SPOTS_MAX entries
static spot_t           *s_scratch;            // PSRAM, parse target (see parse_pota)
static int               s_count;
static uint32_t          s_evicted;             // oldest spots dropped for newer ones (logged)
static SemaphoreHandle_t s_lock;
static int64_t           s_last_ok_us;
static volatile bool     s_refresh_req;
static rbn_self_spot_t  *s_self;               // PSRAM, RBN_SELF_MAX entries
static int               s_self_n;
static volatile uint32_t s_version;

// ---- store -----------------------------------------------------------------

static bool lock_ms(int ms) { return s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(ms)) == pdTRUE; }
static bool lock(void)   { return lock_ms(200); }
static void unlock(void) { if (s_lock) xSemaphoreGive(s_lock); }

uint32_t spots_version(void) { return s_version; }

// How long a spot survives with no further mention: SPOT_MAX_AGE_S (spots.h),
// the same number both lanes fade on, so nothing is dropped while still being
// drawn and nothing is drawn that the store has dropped. Was 1800 s until
// 2026-11-29; the RBN notes below were written against that.
#define SPOT_STALE_S SPOT_MAX_AGE_S

// ⛔ EXCEPT RBN, which is a different kind of thing and 1800 s is wrong for it.
//
// The retention argument above - "absence from one response is not evidence a
// station has gone" - was written for POTA, where an activator sits on one
// frequency for an hour. An RBN record is a skimmer saying it heard a carrier
// once. Our own query asks for max_age=900 with dedupe, so the server hands us
// the COMPLETE current picture every 60 s: anything older than that window is
// something the server itself no longer reports. The old net/rbn.c used
// RBN_TTL_S = 600 for exactly this reason, and moving to spothole dropped it.
//
// ⭐ MEASURED 2026-11-19, what 1800 s cost, on 20 m at a 24 kHz window:
//
//     before RBN worked      lane: off L15  R17   store ~65/200
//     after,  first poll     lane: off L72  R17   store 145/200
//     after,  ~2 min         lane: off L109 R20   store 200/200
//
// The store FILLED, and spots_publish() drops silently once full - so POTA and
// SOTA spots were being thrown away. And "< spots (109)" is not a usable
// affordance: the operator tapped it, which walks the dial one spot per tap,
// each jump re-framing the whole display at 921 kpx, and the panadapter
// collapsed to 0.8 fps and stayed there. See
// memory/project_bench1_panadapter_latches_at_08fps.md - the latch itself is
// older than this and is NOT fixed here; what is fixed is handing it 109
// reasons to happen.
// ⭐ So RBN REPLACES its own set on every poll instead of merging into it.
// A shorter stale window is NOT enough and was tried first: the measured
// turnover is ~37 new callsigns per 60 s poll, so even a 600 s window unions
// ten polls and still overruns the 200-entry store. Replace bounds RBN at the
// fetch's own limit (80) by construction, on any band, at any hour.
//
// ⚠ The merge the rest of the store uses exists because the operator asked for
// it (2026-08-09, "sometimes all the spots delete/shift to a new picture"). It
// is kept for POTA, SOTA and Cluster, which is what that complaint was about.
// It does not apply to a skimmer feed: a station absent from the server's
// current view is one no skimmer is hearing now, which is exactly what the
// lane should show.
//
// A failed fetch never reaches here (fetch_rbn_cluster returns before
// publishing), so a dropped poll leaves the previous set on screen rather than
// blanking the lane.
static inline bool source_replaces(spot_source_t src)
{
    return src == SPOT_SRC_RBN;
}

void spots_publish(spot_source_t src, const spot_t *list, int n)
{
    if (!s_store || !lock()) return;

    // MERGE, not replace (operator, 2026-08-09: "sometimes all the spots
    // delete/shift to a new picture - I would think they change at a much more
    // steady and slow pace").
    //
    // This used to compact the whole source out and append whatever the fetch
    // returned, so every 60 s the entire POTA set was swapped for the API's
    // current view. A station the API happened to omit from one response
    // vanished and came back a minute later, and the ORDER changed wholesale -
    // which, since labels are placed first-come, re-shuffled which spots got a
    // label at all. The display churned far more than the band did.
    //
    // Now a fetch REFRESHES what it mentions and leaves the rest to age out on
    // their own. The spots carry heard_unix and both UIs already fade on it, so
    // ageing is the honest expiry - absence from one response is not evidence a
    // station has gone.
    int64_t now = (int64_t)time(NULL);

    // 1. Drop this source's genuinely stale entries (and keep every other source).
    int keep = 0;
    bool replace = source_replaces(src);
    for (int i = 0; i < s_count; i++) {
        bool mine  = (s_store[i].source == src);
        bool drop  = mine && (replace ||
                              (s_store[i].heard_unix > 0 &&
                               (now - s_store[i].heard_unix) > SPOT_STALE_S));
        if (!drop) s_store[keep++] = s_store[i];
    }
    s_count = keep;

    // 2. Fold the fetch in: update a spot already known on the same frequency,
    //    otherwise append. Matching on call AND frequency so the same operator
    //    active on two bands stays two spots.
    int too_old = 0, undated = 0;
    int64_t age_lo = INT64_MAX, age_hi = INT64_MIN;
    for (int i = 0; i < n && list; i++) {
        /* Not taken in at all once older than SPOT_STALE_S: the POTA feed has
         * no age filter of its own, and a spot taken in only to be dropped at
         * the next fetch would still be drawn - faded - in the meantime. */
        if (list[i].heard_unix > 0 && (now - list[i].heard_unix) > SPOT_STALE_S) { too_old++; continue; }
        if (list[i].heard_unix <= 0) undated++;
        else {
            int64_t a = now - list[i].heard_unix;
            if (a < age_lo) age_lo = a;
            if (a > age_hi) age_hi = a;
        }
        int at = -1;
        for (int j = 0; j < s_count; j++) {
            if (s_store[j].source != src) continue;
            if (s_store[j].freq_hz != list[i].freq_hz) continue;
            if (strncmp(s_store[j].call, list[i].call, sizeof(s_store[j].call)) != 0) continue;
            at = j; break;
        }
        if (at >= 0) {
            s_store[at] = list[i];                 // same station, fresher details
        } else if (s_count < SPOTS_MAX) {
            s_store[s_count++] = list[i];
        } else {
            /* ⛔ A FULL STORE USED TO REFUSE THE NEW SPOT. Measured 2026-11-29 on
             * 20 m: Tab5 and the operator's second unit both at store=200/200,
             * each holding whatever 200 it met first since boot - the Tab5 kept
             * POTA spots 23-30 min old and never took HC8M, DP1POL, CT1EXR,
             * heard 2-7 min earlier. Two units on the same feeds showed
             * different lanes. Operator: "new one should ALWAYS be allowed".
             * So the OLDEST goes (any source); the store is always the newest
             * SPOTS_MAX. An incoming spot older than everything held IS the
             * oldest, and is the one left out. heard_unix <= 0 (unknown) counts
             * as oldest. */
            int old = 0;
            for (int j = 1; j < s_count; j++)
                if (s_store[j].heard_unix < s_store[old].heard_unix) old = j;
            if (list[i].heard_unix >= s_store[old].heard_unix) {
                s_store[old] = list[i];
                s_evicted++;
            }
        }
    }

    s_version++;
    int stored = s_count;
    unlock();
    spot_alert_spots(list, n);   /* F02, outside the store lock */
    /* One line per fetch: what came in, what the age rule refused, and the age
     * range of what was kept, against the clock used. Added 2026-11-29 when the
     * lane showed RBN spots 2,300 s old that the feed itself said were 80 s old
     * - the ages could not be traced from outside the store. */
    ESP_LOGI(TAG, "publish src=%d: %d in, %d older than %d s refused, %d undated, kept age %lld..%lld s, now=%lld, store=%d",
             (int)src, n, too_old, SPOT_STALE_S, undated,
             (long long)(age_lo == INT64_MAX ? -1 : age_lo), (long long)(age_hi == INT64_MIN ? -1 : age_hi),
             (long long)now, stored);
}

int spots_get(spot_t *out, int max)
{
    if (!out || max <= 0 || !lock()) return 0;
    int n = s_count < max ? s_count : max;
    memcpy(out, s_store, (size_t)n * sizeof(spot_t));
    unlock();
    return n;
}

// How far apart two spots for the same callsign may sit and still be the same
// station. The RBN reports the CW carrier a skimmer measured; a POTA/SOTA spot
// carries whatever the activator (or a chaser) typed in. They routinely differ
// by a few hundred Hz, and rounding to the nearest kHz is common by hand.
#define SPOT_DUP_TOL_HZ 2000

static inline bool spot_same_station(const spot_t *a, const spot_t *b)
{
    uint32_t d = (a->freq_hz > b->freq_hz) ? a->freq_hz - b->freq_hz
                                           : b->freq_hz - a->freq_hz;
    return d <= SPOT_DUP_TOL_HZ && strcasecmp(a->call, b->call) == 0;
}

static int get_in_range_locked(spot_t *out, int max, uint32_t lo_hz, uint32_t hi_hz)
{
    int n = 0;
    for (int i = 0; i < s_count && n < max; i++)
        if (s_store[i].freq_hz >= lo_hz && s_store[i].freq_hz <= hi_hz)
            out[n++] = s_store[i];

    // Collapse repeats of the same station into one entry. Two kinds occur, and
    // both were measured on the live feed (20 m, 2026-08-09, 79 spots in
    // window): an activator spotted on POTA AND heard by the RBN (2 of only 4
    // activation spots were doubled - which is why it stood out so badly), and
    // the RBN doubling ITSELF (5 pairs, every one exactly 100 Hz apart, i.e.
    // two skimmers rounding the same signal differently). Both put two labels
    // at almost the same x and make a busy band's lane unreadable.
    //
    // The earlier entry wins, because the store is newest-first - EXCEPT that
    // an activation spot always beats an RBN one, since it carries the park or
    // summit reference, which is the whole reason the operator is looking.
    //
    // Runs over the IN-RANGE subset (a band slice), not the whole 200-entry
    // store. The frequency test is an integer compare and rejects almost every
    // pair before the string compare, so the O(k^2) scan stays cheap enough for
    // the LVGL thread holding the store lock.
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < i; j++) {
            if (!spot_same_station(&out[i], &out[j])) continue;
            // Keep the activation spot in the surviving slot, whichever way
            // round the two happen to be.
            if (out[i].source != SPOT_SRC_RBN && out[j].source == SPOT_SRC_RBN) {
                spot_t tmp = out[j]; out[j] = out[i]; out[i] = tmp;
            }
            if (out[i].source == SPOT_SRC_RBN && out[j].source != SPOT_SRC_RBN)
                out[j].rbn_confirmed = true;
            if (out[i].rbn_confirmed) out[j].rbn_confirmed = true;
            // Take the later timestamp. A skimmer copying the station five
            // minutes ago is direct evidence it was on the air five minutes
            // ago, which beats the hour-old self-spot the activation feed is
            // still serving - and it makes the lane's age fade correct with no
            // change needed there.
            if (out[i].heard_unix > out[j].heard_unix)
                out[j].heard_unix = out[i].heard_unix;
            memmove(&out[i], &out[i + 1], (size_t)(n - i - 1) * sizeof(spot_t));
            n--;
            i--;                        // re-test the entry shifted into this slot
            break;
        }
    }
    return n;
}

int spots_get_in_range(spot_t *out, int max, uint32_t lo_hz, uint32_t hi_hz)
{
    if (!out || max <= 0 || !lock()) return 0;
    int n = get_in_range_locked(out, max, lo_hz, hi_hz);
    unlock();
    return n;
}

int spots_get_in_range_wait(spot_t *out, int max, uint32_t lo_hz, uint32_t hi_hz, int wait_ms)
{
    if (!out || max <= 0) return 0;
    if (!lock_ms(wait_ms)) return -1;      // caller keeps whatever it already drew
    int n = get_in_range_locked(out, max, lo_hz, hi_hz);
    unlock();
    return n;
}

bool spots_activation_for_call(const char *call, uint32_t freq_hz,
                               char *sig_out, size_t sig_sz,
                               char *ref_out, size_t ref_sz)
{
    if (sig_out && sig_sz) sig_out[0] = '\0';
    if (ref_out && ref_sz) ref_out[0] = '\0';
    if (!call || !call[0] || !ref_out || ref_sz == 0) return false;
    // Short, bounded wait: this runs on the QSO-completion path, which must not
    // stall behind a fetch swapping the table in. Losing the reference on a
    // contended moment is a missed chase credit; blocking the QSO machine is
    // worse.
    if (!lock_ms(50)) return false;

    bool found = false;
    for (int i = 0; i < s_count; i++) {
        if (s_store[i].source == SPOT_SRC_RBN) continue;   // never carries a reference
        if (!s_store[i].ref[0]) continue;
        // EXACT match, deliberately - do NOT add a base-callsign fallback.
        //
        // Every SOTA spot carries a portable suffix (16 of 16 in a live sample:
        // EA2GM/P, G4IPB/P, LA/SP9WLG/P...), so if a station is spotted as
        // EA2GM/P and worked as EA2GM, no reference is logged and the chase
        // credit is lost. Matching on the base call would recover those - and
        // was rejected on purpose (operator's call, 2026-08-10).
        //
        // The reason is which way the error falls. EA2GM at home and EA2GM/P on
        // a summit are the same operator in different places, so a loose match
        // can write a summit into a QSO that never was one: an unearned claim in
        // both logs, uploaded to QRZ/eQSL/LoTW as fact. The strict version only
        // ever omits something. Same principle as never inventing an RST (see
        // CLAUDE.md) - a missing field is honest, a wrong one is not.
        if (strcasecmp(s_store[i].call, call) != 0) continue;
        if (freq_hz) {
            uint32_t d = (s_store[i].freq_hz > freq_hz) ? s_store[i].freq_hz - freq_hz
                                                        : freq_hz - s_store[i].freq_hz;
            if (d > SPOT_DUP_TOL_HZ) continue;
        }
        snprintf(ref_out, ref_sz, "%s", s_store[i].ref);
        // The SIG has to agree with the reference, because that is what a chase
        // is matched on at the other end: a summit filed as SIG=POTA earns
        // nobody anything. Decided in spot_sig.c, which is dependency-free so
        // the rule is covered by test/spot_sig_harness.c.
        if (sig_out && sig_sz)
            snprintf(sig_out, sig_sz, "%s",
                     spot_sig_for(s_store[i].source, s_store[i].ref));
        found = true;
        break;
    }
    unlock();
    return found;
}

int spots_age_s(void)
{
    if (!s_last_ok_us) return -1;
    return (int)((esp_timer_get_time() - s_last_ok_us) / 1000000);
}

void spots_request_refresh(void) { s_refresh_req = true; }

// Is ANY spot source switched on? The lane is drawn on this, not on spots_en.
//
// spots_en used to gate both the POTA fetch AND the whole display, which made
// it a hidden master switch: the drawer shows three checkboxes that look like
// three equal sources, so turning off "Live spots (POTA)" and leaving RBN or
// the DX cluster on produced an empty lane with no explanation. Reported by
// the operator, who had exactly that combination. Each checkbox is now purely
// its own source.
bool spots_any_source_enabled(void)
{
    // Was settings_load_all(&s) into a local qmx_settings_t - a multi-
    // kilobyte stack allocation, and this is called from spots_lane.c's
    // repaint() on the render TASK, whose stack is only 4096 B (render.c).
    // Crashed on hardware as a "Stack protection fault" in render - see
    // CLAUDE.md's "Task stacks on this board are TINY" and the comment on
    // the narrow getters this now uses instead (storage/settings.c).
    return settings_get_spots_en() || settings_get_rbn_en() ||
           settings_get_cluster_en() || settings_get_sota_en();
}

// ---- fetch -----------------------------------------------------------------

typedef struct { char *buf; size_t len; size_t cap; } resp_buf_t;

static esp_err_t on_data(esp_http_client_event_t *evt)
{
    if (evt->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
    resp_buf_t *r = (resp_buf_t *)evt->user_data;
    if (!r || r->len + 1 >= r->cap) return ESP_OK;    // full: keep what we have
    size_t avail = r->cap - r->len - 1;
    size_t n = (size_t)evt->data_len < avail ? (size_t)evt->data_len : avail;
    memcpy(r->buf + r->len, evt->data, n);
    r->len += n;
    r->buf[r->len] = '\0';
    return ESP_OK;
}

static spot_mode_t mode_from_str(const char *m)
{
    if (!m || !m[0]) return SPOT_MODE_OTHER;
    if (strcasecmp(m, "CW") == 0)  return SPOT_MODE_CW;
    if (strcasecmp(m, "SSB") == 0 || strcasecmp(m, "USB") == 0 ||
        strcasecmp(m, "LSB") == 0 || strcasecmp(m, "PHONE") == 0) return SPOT_MODE_SSB;
    if (strncasecmp(m, "FT", 2) == 0 || strcasecmp(m, "PSK") == 0 ||
        strcasecmp(m, "RTTY") == 0 || strcasecmp(m, "DATA") == 0) return SPOT_MODE_DIGI;
    return SPOT_MODE_OTHER;
}

// "2026-08-04T16:02:24" (UTC, no zone suffix) -> unix seconds. Returns 0 when
// unparseable, which the UI treats as "age unknown" rather than "ancient".
static int64_t parse_spot_time(const char *s)
{
    if (!s) return 0;
    struct tm tmv = {0};
    int y, mo, d, h, mi, sec;
    if (sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) != 6) return 0;
    tmv.tm_year = y - 1900; tmv.tm_mon = mo - 1; tmv.tm_mday = d;
    tmv.tm_hour = h; tmv.tm_min = mi; tmv.tm_sec = sec;
    // ESP-IDF newlib runs UTC, so mktime() == timegm() here (same assumption
    // the RTC code documents and relies on).
    return (int64_t)mktime(&tmv);
}

// Replace the store with what the payload holds. Spots without a usable
// frequency are dropped rather than clamped - a spot you cannot tune to is
// worse than no spot.
//
// Parses into s_scratch and swaps the finished table in under ONE lock. The
// first version wrote each entry straight into s_store and only set s_count at
// the end, so for the whole duration of a parse the live table held a mix of
// new and old entries while readers still saw the previous count - the lane
// could draw a call at another station's frequency. Fixed-size entries under a
// mutex meant it could never crash, which is exactly why it would have been an
// annoying one to find later.
static int parse_pota(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    if (!root) { ESP_LOGW(TAG, "POTA: unparseable JSON"); return -1; }
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); ESP_LOGW(TAG, "POTA: not an array"); return -1; }

    int n = 0;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, root) {
        if (n >= SPOTS_MAX) break;
        const cJSON *jf = cJSON_GetObjectItem(it, "frequency");
        double khz = 0;
        if (cJSON_IsNumber(jf))       khz = jf->valuedouble;
        else if (cJSON_IsString(jf))  khz = atof(jf->valuestring);
        if (khz < 1000.0 || khz > 60000.0) continue;      // not HF/6m: skip

        spot_t sp = {0};
        sp.freq_hz = (uint32_t)(khz * 1000.0);
        sp.source  = SPOT_SRC_POTA;
        const cJSON *jc = cJSON_GetObjectItem(it, "activator");
        const cJSON *jr = cJSON_GetObjectItem(it, "reference");
        const cJSON *jm = cJSON_GetObjectItem(it, "mode");
        const cJSON *jt = cJSON_GetObjectItem(it, "spotTime");
        if (cJSON_IsString(jc)) snprintf(sp.call, sizeof(sp.call), "%s", jc->valuestring);
        if (cJSON_IsString(jr)) snprintf(sp.ref,  sizeof(sp.ref),  "%s", jr->valuestring);
        sp.mode = mode_from_str(cJSON_IsString(jm) ? jm->valuestring : NULL);
        sp.rtty = cJSON_IsString(jm) && strcasecmp(jm->valuestring, "RTTY") == 0;
        sp.heard_unix = cJSON_IsString(jt) ? parse_spot_time(jt->valuestring) : 0;
        if (!sp.call[0]) continue;

        // The park's real coordinates - already in this same feed, we just
        // hadn't read them before. No lookup, no fallback needed.
        const cJSON *jlat = cJSON_GetObjectItem(it, "latitude");
        const cJSON *jlon = cJSON_GetObjectItem(it, "longitude");
        if (cJSON_IsNumber(jlat) && cJSON_IsNumber(jlon)) {
            sp.lat = (float)jlat->valuedouble;
            sp.lon = (float)jlon->valuedouble;
            sp.has_pos = true;
        }

        s_scratch[n++] = sp;
    }
    cJSON_Delete(root);

    spots_publish(SPOT_SRC_POTA, s_scratch, n);   // replaces only the POTA slice
    return n;
}

// spothole's record shape, from the live feed rather than from the docs. Only
// the fields below are read; the rest of a ~1.25 KB record is ignored.
//
//   dx_call    "HB0/HB9BXQ/P"       the activator
//   freq       7031000.0            HERTZ, as a float. POTA sends kHz - getting
//                                  this the POTA way put spots 1000x off band.
//   mode       "CW"/"SSB"/"FM"      absent on some spots, hence mode_type
//   mode_type  "CW"/"PHONE"/"DATA"  the coarse class, used as the fallback
//   The lat/lon fields below, and the map that uses them, are Uwe DL8UG's.
//   sig_refs[] [{"id":"G/LD-049",   an ARRAY: a spot can carry more than one
//                "latitude":53.9,   reference (a summit inside a park). The
//                "longitude":-1.8}] first is the one the spot is about, and
//                                  its lat/lon is the summit's own FIXED
//                                  position - preferred over dx_latitude/
//                                  dx_longitude below for exactly that reason.
//   dx_latitude,                   the activator's reported position, used
//   dx_longitude  53.9, -1.8       only when sig_refs carries none (a small
//                                  minority of spots - see the comment at
//                                  spot_t.ref in spots.h). Gated on
//                                  dx_location_good when present, since the
//                                  API itself flags some of these as
//                                  estimates rather than measurements.
//   qrt        false                see below
//   time       1786362640.3         unix seconds, float. There is a time_iso
//                                  too; the number needs no parsing.
//
// Field names verified against a live spothole.app response, 2026-09-10.
static int parse_sota(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    if (!root) { ESP_LOGW(TAG, "SOTA: unparseable JSON"); return -1; }
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); ESP_LOGW(TAG, "SOTA: not an array"); return -1; }

    int n = 0;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, root) {
        if (n >= SPOTS_MAX) break;

        const cJSON *jf = cJSON_GetObjectItem(it, "freq");
        double hz = 0;
        if (cJSON_IsNumber(jf))      hz = jf->valuedouble;
        else if (cJSON_IsString(jf)) hz = atof(jf->valuestring);
        // HF and 6 m only. The query already asks for those bands, but a feed is
        // not a contract - and a spot we cannot tune to is worse than no spot.
        if (hz < 1000000.0 || hz > 60000000.0) continue;

        spot_t sp = {0};
        sp.freq_hz = (uint32_t)hz;
        sp.source  = SPOT_SRC_SOTA;

        const cJSON *jc = cJSON_GetObjectItem(it, "dx_call");
        if (cJSON_IsString(jc)) snprintf(sp.call, sizeof(sp.call), "%s", jc->valuestring);
        if (!sp.call[0]) continue;

        // Skip a QRT spot even though allow_qrt=false already should have. Same
        // reasoning as the frequency clamp: cheap, and it is the operator's time
        // being wasted if the server's default ever changes back.
        const cJSON *jq = cJSON_GetObjectItem(it, "qrt");
        if (cJSON_IsBool(jq) && cJSON_IsTrue(jq)) continue;

        const cJSON *jm  = cJSON_GetObjectItem(it, "mode");
        const cJSON *jmt = cJSON_GetObjectItem(it, "mode_type");
        sp.mode = mode_from_str(cJSON_IsString(jm) ? jm->valuestring : NULL);
        sp.rtty = cJSON_IsString(jm) && strcasecmp(jm->valuestring, "RTTY") == 0;
        if (sp.mode == SPOT_MODE_OTHER && cJSON_IsString(jmt))
            sp.mode = mode_from_str(jmt->valuestring);

        // A SOTA spot with NO reference at all is normal, not a broken record:
        // 2 of 16 in a live sample (LX/ON4UP/P, ON/PA9HR/P) were sig=SOTA with
        // an empty sig_refs. Keep them - the operator can still work the
        // station, and it is only the chase credit that is unavailable. Leaving
        // ref empty is what stops spots_activation_for_call() inventing one.
        const cJSON *jrefs = cJSON_GetObjectItem(it, "sig_refs");
        const cJSON *r0 = NULL;
        if (cJSON_IsArray(jrefs)) {
            r0 = cJSON_GetArrayItem(jrefs, 0);
            const cJSON *jid = r0 ? cJSON_GetObjectItem(r0, "id") : NULL;
            if (cJSON_IsString(jid)) snprintf(sp.ref, sizeof(sp.ref), "%s", jid->valuestring);
        }

        // Prefer the summit's own fixed position (sig_refs[0].latitude/
        // longitude - a known, unmoving point) over the activator's reported
        // position (dx_latitude/dx_longitude, which the API itself flags as
        // "good" or not via dx_location_good and is sometimes an estimate).
        // Fields verified against a live spothole.app response, 2026-09-10.
        const cJSON *jrlat = r0 ? cJSON_GetObjectItem(r0, "latitude")  : NULL;
        const cJSON *jrlon = r0 ? cJSON_GetObjectItem(r0, "longitude") : NULL;
        if (cJSON_IsNumber(jrlat) && cJSON_IsNumber(jrlon)) {
            sp.lat = (float)jrlat->valuedouble;
            sp.lon = (float)jrlon->valuedouble;
            sp.has_pos = true;
        } else {
            const cJSON *jdlat = cJSON_GetObjectItem(it, "dx_latitude");
            const cJSON *jdlon = cJSON_GetObjectItem(it, "dx_longitude");
            const cJSON *jgood = cJSON_GetObjectItem(it, "dx_location_good");
            if (cJSON_IsNumber(jdlat) && cJSON_IsNumber(jdlon) &&
                (!cJSON_IsBool(jgood) || cJSON_IsTrue(jgood))) {
                sp.lat = (float)jdlat->valuedouble;
                sp.lon = (float)jdlon->valuedouble;
                sp.has_pos = true;
            }
        }

        const cJSON *jt = cJSON_GetObjectItem(it, "time");
        if (cJSON_IsNumber(jt)) sp.heard_unix = (int64_t)jt->valuedouble;

        s_scratch[n++] = sp;
    }
    cJSON_Delete(root);

    spots_publish(SPOT_SRC_SOTA, s_scratch, n);   // replaces only the SOTA slice
    return n;
}

// GET url into a PSRAM buffer. Returns the body length, or -1 on any failure
// (the caller must not parse). Shared by both sources so the WebSocket courtesy
// and the buffer discipline cannot drift apart between them.
static int http_get_json(const char *url, char **buf_out)
{
    *buf_out = NULL;
    char *buf = heap_caps_malloc(RESP_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) { ESP_LOGW(TAG, "no PSRAM for the response buffer"); return -1; }
    buf[0] = '\0';
    resp_buf_t ctx = { buf, 0, RESP_CAP };

    esp_http_client_config_t cfg = {
        .url               = url,
        .method            = HTTP_METHOD_GET,
        .timeout_ms        = 15000,
        .event_handler     = on_data,
        .user_data         = &ctx,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) { heap_caps_free(buf); return -1; }
    esp_http_client_set_header(client, "Accept", "application/json");
    // Identify ourselves. Ian asked for this specifically ("you're already doing
    // better than some clients I see in the log"), and a server operator who can
    // see who is calling can tell us apart from a runaway client.
    const esp_app_desc_t *app = esp_app_get_description();
    char ua[80];
    snprintf(ua, sizeof(ua), "QMX-Panadapter/%s (+https://tab5.lav.dk)",
             app ? app->version : "dev");
    esp_http_client_set_header(client, "User-Agent", ua);

    /* ⛔ NO webserver_ws_set_paused() HERE - IT WAS THE WATERFALL STALL.
     *
     * The pause exists for an OUTBOUND TLS CONNECT on a user-initiated
     * transfer (QRZ/eQSL upload, ADIF/diag download, OTA): those stall the
     * shared SDIO->C6 link both ways, they are rare, and the operator asked
     * for them, so a frozen waterfall for a second costs nothing.
     *
     * This fetch is neither rare nor asked for. It runs forever, and the
     * courtesy was copied here from the uploads - then copied onward from here
     * into psk_rx.c, wspr_self.c and update_check.c, each citing the last.
     *
     * Measured on bench dev 2026-10-05 with a browser watching
     * (ws: "spectrum stream was paused N ms"):
     *
     *     13 pauses in 6.2 min - min 562, median 874, p90 1778, max 1817 ms
     *     15509 ms dead = 4.2% of wall-clock, up to 18 frames lost in one go
     *
     * Cleanly bimodal, and the arithmetic names this function: POTA is ~48 KB
     * about every 61 s and SOTA ~26 KB behind it, which at the link's measured
     * median 32.5 KB/s is 1.5 s and 0.8 s - against 1.8 s and 0.6-0.9 s
     * observed. Reported independently by Sam W7STF ("why should audio freeze
     * the display") and Bryan N0LUF ("jittery, short pauses every 2-3 rows").
     *
     * ⭐ And the trade is bad on its own numbers. #232 measured the stream at
     * 1026 B x 10 fps against a link whose median is 32.5 KB/s - 13%. Pausing
     * buys this fetch at most 13% (~0.2 s of 1.8 s) and costs the operator
     * every frame of it, twice a minute, all day.
     *
     * ⚠ What is NOT claimed: that the pause is useless everywhere. The
     * user-initiated sites keep it, deliberately. */
    esp_err_t err = esp_http_client_perform(client);
    int status = (err == ESP_OK) ? esp_http_client_get_status_code(client) : -1;
    esp_http_client_cleanup(client);

    if (status != 200 || ctx.len == 0) {
        ESP_LOGW(TAG, "GET failed (status=%d err=0x%x) %s", status, err, url);
        heap_caps_free(buf);
        return -1;
    }
    *buf_out = buf;
    return (int)ctx.len;
}

static void fetch_pota(void)
{
    char *buf = NULL;
    int len = http_get_json(POTA_URL, &buf);
    if (len < 0) return;                               // logged by http_get_json()

    int n = parse_pota(buf);
    if (n >= 0) {
        s_last_ok_us = esp_timer_get_time();
        ESP_LOGI(TAG, "POTA: %d spots (%u bytes)", n, (unsigned)len);
    }
    heap_caps_free(buf);
    /* DMA-pool bracket (2026-10-04) - ONE-SHOT, see band_conditions.c.
     * AFTER the free deliberately: the response body is ~36.6 KB and a mark
     * taken while it is still held reads as a 36 KB loss that is about to be
     * given back. The question is what the pool settles at, not what the
     * parse peaks at. */
    { static bool once; if (!once) { once = true; MEM_LEDGER("first POTA fetch"); } }
}

// Returns true when the fetch succeeded, so the caller can reset its backoff.
static bool fetch_sota(void)
{
    char *buf = NULL;
    int len = http_get_json(SPOTHOLE_BASE "/spots?" SOTA_QUERY, &buf);
    if (len < 0) return false;

    int n = parse_sota(buf);
    heap_caps_free(buf);
    if (n < 0) return false;

    s_last_ok_us = esp_timer_get_time();
    ESP_LOGI(TAG, "SOTA: %d spots (%u bytes)", n, (unsigned)len);
    return true;
}

// Shared by the RBN/cluster lane and the self-spot query below: pull every
// record whose `source` field matches `want_source` (spothole's own
// classification - see spots.h's 2026-11-06 comment for why a cluster spot
// carrying a POTA/SOTA/WWFF reference never reaches here at all, it comes
// back tagged with THAT programme's source instead and is already covered by
// fetch_pota()/fetch_sota()). Same field shapes as parse_sota() (freq in Hz,
// mode/mode_type, dx_call, time) - kept separate from it rather than shared,
// since SOTA's own position/reference handling does not apply here and
// duplicating ~15 lines is cheaper than risking the already-verified SOTA
// path in a refactor.
// `prefix` selects a family of providers rather than one. See RBN_SOURCES:
// the RBN arrives as "RBN FT8"/"RBN CW/RTTY" and this compared it exactly to
// "RBN" until 2026-11-19, so it collected nothing. Cluster stays exact.
static int collect_spothole_source(cJSON *root, const char *want_source, bool prefix,
                                   spot_source_t src_enum, spot_t *out, int max)
{
    int n = 0;
    size_t wl = strlen(want_source);
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, root) {
        if (n >= max) break;
        const char *src = cJSON_GetStringValue(cJSON_GetObjectItem(it, "source"));
        if (!src) continue;
        if (prefix ? (strncasecmp(src, want_source, wl) != 0)
                   : (strcasecmp(src, want_source) != 0)) continue;

        const cJSON *jf = cJSON_GetObjectItem(it, "freq");
        double hz = 0;
        if (cJSON_IsNumber(jf))      hz = jf->valuedouble;
        else if (cJSON_IsString(jf)) hz = atof(jf->valuestring);
        if (hz < 1000000.0 || hz > 60000000.0) continue;   // not HF/6m

        spot_t sp = {0};
        sp.freq_hz = (uint32_t)hz;
        sp.source  = src_enum;

        const cJSON *jc = cJSON_GetObjectItem(it, "dx_call");
        if (cJSON_IsString(jc)) snprintf(sp.call, sizeof(sp.call), "%s", jc->valuestring);
        if (!sp.call[0]) continue;

        const cJSON *jq = cJSON_GetObjectItem(it, "qrt");
        if (cJSON_IsBool(jq) && cJSON_IsTrue(jq)) continue;

        const cJSON *jm  = cJSON_GetObjectItem(it, "mode");
        const cJSON *jmt = cJSON_GetObjectItem(it, "mode_type");
        sp.mode = mode_from_str(cJSON_IsString(jm) ? jm->valuestring : NULL);
        sp.rtty = cJSON_IsString(jm) && strcasecmp(jm->valuestring, "RTTY") == 0;
        if (sp.mode == SPOT_MODE_OTHER && cJSON_IsString(jmt))
            sp.mode = mode_from_str(jmt->valuestring);

        const cJSON *jt = cJSON_GetObjectItem(it, "time");
        if (cJSON_IsNumber(jt)) sp.heard_unix = (int64_t)jt->valuedouble;

        out[n++] = sp;
    }
    return n;
}

// RBN + DX cluster, one fetch, two publishes - see the constants' comment.
// want_rbn/want_cluster let the caller skip publishing a source whose
// checkbox is off without skipping the OTHER one's fetch, same as the old
// two-client setup let one run without the other.
// How full the shared store is, for the log line below. Takes the lock the
// same way spots_get() does - s_count is written by this task but read by the
// UI's, so an unlocked peek would be a data race for a diagnostic.
static int store_count(void)
{
    if (!lock()) return -1;
    int n = s_count;
    unlock();
    return n;
}

static bool fetch_rbn_cluster(bool want_rbn, bool want_cluster)
{
    // Band filter: RBN especially is a global firehose. Omitted when the band
    // is unknown ("---"), failing OPEN rather than fetching nothing - the call
    // the old rbn.c's refresh_band() made.
    const char *band = ui_get_band_str();
    char bandq[24] = "";
    if (band && band[0] && strcmp(band, "---") != 0)
        snprintf(bandq, sizeof(bandq), "&band=%s", band);

    bool all_ok = true;
    int  nr = 0, nc = 0;
    unsigned bytes = 0;

    // ⛔ TWO fetches, not one. See the constants' comment: shared, RBN FT8
    // takes the whole limit and the cluster gets nothing. Each is gated on its
    // own toggle, so a user with only one checkbox on pays for only one
    // request - which the old single query could not do either.
    //
    // s_scratch is reused between them: spots_publish() copies it into the
    // store before returning, so it is free again the instant each call comes
    // back. Same pattern the one-fetch version used, just twice.
    if (want_rbn) {
        char url[256];
        snprintf(url, sizeof(url),
                 "%s/spots?source=" RBN_SOURCES "%s&dedupe=true&max_age=%d&limit=%d" SPOT_FIELDS,
                 SPOTHOLE_BASE, bandq, RBN_CLUSTER_MAX_AGE_S, RBN_LIMIT);
        char *buf = NULL;
        int len = http_get_json(url, &buf);
        if (len < 0) {
            all_ok = false;
        } else {
            bytes += (unsigned)len;
            cJSON *root = cJSON_Parse(buf);
            heap_caps_free(buf);
            if (!cJSON_IsArray(root)) {
                if (root) cJSON_Delete(root);
                ESP_LOGW(TAG, "RBN: unparseable JSON");
                all_ok = false;
            } else {
                /* Exact, not prefix: RBN_PREFIX is the full provider name
                 * now, and a prefix match would let an "RBN FT8" record back
                 * in and silently undo the cut. */
                nr = collect_spothole_source(root, RBN_PREFIX, false,
                                             SPOT_SRC_RBN, s_scratch, SPOTS_MAX);
                spots_publish(SPOT_SRC_RBN, s_scratch, nr);
                cJSON_Delete(root);
            }
        }
    }

    if (want_cluster) {
        char url[256];
        snprintf(url, sizeof(url),
                 "%s/spots?source=Cluster%s&dedupe=true&max_age=%d&limit=%d" SPOT_FIELDS,
                 SPOTHOLE_BASE, bandq, RBN_CLUSTER_MAX_AGE_S, CLUSTER_LIMIT);
        char *buf = NULL;
        int len = http_get_json(url, &buf);
        if (len < 0) {
            all_ok = false;
        } else {
            bytes += (unsigned)len;
            cJSON *root = cJSON_Parse(buf);
            heap_caps_free(buf);
            if (!cJSON_IsArray(root)) {
                if (root) cJSON_Delete(root);
                ESP_LOGW(TAG, "cluster: unparseable JSON");
                all_ok = false;
            } else {
                nc = collect_spothole_source(root, "Cluster", false,
                                             SPOT_SRC_CLUSTER, s_scratch, SPOTS_MAX);
                spots_publish(SPOT_SRC_CLUSTER, s_scratch, nc);
                cJSON_Delete(root);
            }
        }
    }

    if (all_ok) s_last_ok_us = esp_timer_get_time();
    // store=N is here deliberately: SPOTS_MAX is 200, and once full every new
    // spot evicts the oldest - evicted=N (since boot) is how to see how much
    // a busy band pushes out. Watch it before raising any limit above.
    ESP_LOGI(TAG, "RBN/cluster: %d RBN, %d cluster (%u bytes, band=%s, store=%d/%d, evicted=%lu)",
             nr, nc, bytes, (band && band[0]) ? band : "all",
             store_count(), SPOTS_MAX, (unsigned long)s_evicted);
    return all_ok;
}

// Self-spotting: "who hears my own CQ" - see spots.h. dx_call_includes narrows
// server-side; the exact strcasecmp below is what actually decides a record
// is really us, the same two-step discipline spots_activation_for_call() uses
// (a server-side substring match is a filter, never the final word on an
// exact identity).
//
// note_self_spot() itself lives further down, beside rbn_self_spots_get()/
// _clear() (the public API it backs) - forward-declared here the same way
// fetch_sched()/sched_take_request() are below, rather than moved.
static void note_self_spot(const char *skimmer, uint32_t freq_hz,
                           float lat, float lon, bool has_pos, int64_t now);

static bool fetch_rbn_self(void)
{
    char my_call[16] = {0};
    settings_get_my_callsign(my_call, sizeof(my_call));
    if (!my_call[0]) return true;   // nothing to ask for - not a fetch failure

    // Same corrected source names as above - this carried the bare "RBN" too,
    // so "who hears my CQ" has been empty since 2026-11-06 for the same reason.
    // ⚠ UNPROVEN on content: the only test available returned 0 records because
    // the operator was not transmitting. The string is proven on the band query.
    char url[320];
    snprintf(url, sizeof(url),
             "%s/spots?source=" RBN_SOURCES "&dx_call_includes=%s&dedupe=true&max_age=%d&limit=%d" SELF_FIELDS,
             SPOTHOLE_BASE, my_call, RBN_SELF_MAX_AGE_S, RBN_SELF_LIMIT);

    char *buf = NULL;
    int len = http_get_json(url, &buf);
    if (len < 0) return false;

    cJSON *root = cJSON_Parse(buf);
    heap_caps_free(buf);
    if (!cJSON_IsArray(root)) {
        if (root) cJSON_Delete(root);
        ESP_LOGW(TAG, "RBN self-spot: unparseable JSON");
        return false;
    }

    int64_t now = (int64_t)time(NULL);
    int found = 0;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, root) {
        const cJSON *jdx = cJSON_GetObjectItem(it, "dx_call");
        const char  *dx  = cJSON_IsString(jdx) ? jdx->valuestring : NULL;
        if (!dx || strcasecmp(dx, my_call) != 0) continue;   // the exact check

        const cJSON *jde = cJSON_GetObjectItem(it, "de_call");
        const char  *de  = cJSON_IsString(jde) ? jde->valuestring : NULL;
        if (!de || !de[0]) continue;   // no skimmer identity, nothing to show

        const cJSON *jf = cJSON_GetObjectItem(it, "freq");
        double hz = cJSON_IsNumber(jf) ? jf->valuedouble : 0;
        if (hz < 1000000.0 || hz > 60000000.0) continue;

        // Prefer spothole's own de_latitude/de_longitude - it already did the
        // QRZ/HamQTH/DXCC-centroid work server-side (de_location_source), so
        // asking our own qrz_coords/geo_coords again would just repeat it.
        // Fall back to them only when spothole gives nothing, same backstop
        // order the old rbn.c used.
        const cJSON *jlat = cJSON_GetObjectItem(it, "de_latitude");
        const cJSON *jlon = cJSON_GetObjectItem(it, "de_longitude");
        float lat = 0, lon = 0;
        bool has_pos = false;
        if (cJSON_IsNumber(jlat) && cJSON_IsNumber(jlon)) {
            lat = (float)jlat->valuedouble;
            lon = (float)jlon->valuedouble;
            has_pos = true;
        } else {
            bool have_qrz = qrz_coords_lookup_cached(de, &lat, &lon);
            has_pos = have_qrz || geo_coords_for_call(de, &lat, &lon);
        }

        note_self_spot(de, (uint32_t)hz, lat, lon, has_pos, now);
        found++;
    }
    cJSON_Delete(root);
    s_last_ok_us = esp_timer_get_time();
    if (found) ESP_LOGI(TAG, "RBN self-spot: %d report(s) for %s", found, my_call);
    return true;
}

// One task, two sources, each with its own cadence: POTA every minute, SOTA
// every two with a quiet backoff. Both are due-time driven rather than "sleep
// the shorter period and count", so adding a third source is a due time and not
// a rewrite - and a slow SOTA backoff can never delay a POTA fetch.
/* Scheduled events live at the bottom of this file (they were added long
 * after), but the task that owns every outbound fetch is here. Two
 * declarations rather than moving 150 lines around. */
static void fetch_sched(void);
static bool sched_take_request(void);

static void spots_task(void *arg)
{
    (void)arg;
    int64_t next_pota_us = 0;                        // 0 = due now
    int64_t next_sota_us = 0;
    int64_t next_rbncl_us = 0;
    int64_t next_rbnself_us = 0;
    int     sota_backoff_s = 0;                      // 0 = last attempt was fine
    int     rbncl_backoff_s = 0;
    int     rbnself_backoff_s = 0;
    // Start as if all were on, so a boot with a source switched off clears its
    // (empty) slice exactly once and then leaves the store alone.
    bool    was_pota_en = true, was_sota_en = true;
    bool    was_rbn_en = true, was_cluster_en = true;

    for (;;) {
        // 500 ms granularity so a refresh request (band change, source just
        // switched on) is acted on promptly.
        vTaskDelay(pdMS_TO_TICKS(500));
        bool forced = s_refresh_req;
        if (forced) {
            s_refresh_req = false;
            next_pota_us = next_sota_us = next_rbncl_us = next_rbnself_us = 0;
            sota_backoff_s = rbncl_backoff_s = rbnself_backoff_s = 0;  // an explicit ask resets every backoff
        }

        SETTINGS_ON_HEAP(s);
        settings_load_all(s);
        int64_t now = esp_timer_get_time();

        // Clear a source's slice when it is switched off. Merely stopping the
        // fetch leaves its spots in the store to age out over SPOT_STALE_S (then
        // 30 minutes, now 10), so unticking POTA kept showing POTA spots - which looks
        // exactly like the checkbox not working.
        //
        // ON THE EDGE ONLY. spots_publish() bumps the store version, which is
        // what the lane repaints on, and this loop now ticks at 2 Hz - clearing
        // unconditionally rebuilt every label twice a second for as long as a
        // source was switched off.
        //
        // ⚠ Self-spots are DELIBERATELY NOT cleared here, same as the old
        // rbn.c: that ring buffer is a 24 h record of who has heard you, not a
        // live picture of the band, and toggling the lane off mid-session must
        // not erase it (the operator's only way to clear it is the explicit
        // Flush button, rbn_self_spots_clear()).
        if (was_pota_en    && !s->spots_en)   spots_publish(SPOT_SRC_POTA,    NULL, 0);
        if (was_sota_en    && !s->sota_en)    spots_publish(SPOT_SRC_SOTA,    NULL, 0);
        if (was_rbn_en     && !s->rbn_en)     spots_publish(SPOT_SRC_RBN,     NULL, 0);
        if (was_cluster_en && !s->cluster_en) spots_publish(SPOT_SRC_CLUSTER, NULL, 0);
        was_pota_en    = s->spots_en;
        was_sota_en    = s->sota_en;
        was_rbn_en     = s->rbn_en;
        was_cluster_en = s->cluster_en;

        if (!wifi_is_connected()) continue;

        // net_quiet: an OTA verify needs internal heap, and a POTA fetch is a
        // whole TLS session built and torn down. Skipping it costs one polling
        // interval; colliding with the verify has cost a watchdog reset.
        if (s->spots_en && now >= next_pota_us && !net_quiet_active() && !bg_feed_gate_active()) {
            fetch_pota();
            bool ok = (spots_age_s() == 0);
            next_pota_us = esp_timer_get_time() +
                           (int64_t)(ok ? FETCH_PERIOD_S : RETRY_PERIOD_S) * 1000000;
        }

        // ⚠ MISSED ON THE FIRST PASS. Only the POTA fetch was gated, so a
        // 23 KB SOTA response was still being pulled over TLS in the middle of
        // an update - measured mid-download as "spots: SOTA: 18 spots (23600
        // bytes)" while internal free was 5 KB. Closing three of four doors is
        // not closing the door.
        /* On demand only - the operator opened the pane. Same net_quiet and
         * bg_feed gates as the standing feeds: an OTA verify needs the
         * internal heap a TLS session would take, and this fetch is never
         * so urgent that it may collide with one. The request stays set,
         * so it runs on the next pass instead of being dropped. */
        if (!net_quiet_active() && !bg_feed_gate_active() && sched_take_request())
            fetch_sched();

        if (s->sota_en && now >= next_sota_us && !net_quiet_active() && !bg_feed_gate_active()) {
            bool ok = fetch_sota();
            if (ok) {
                sota_backoff_s = 0;
            } else {
                // Double, from one period up to the cap. Quietly - a failed
                // fetch is logged and nothing else: no banner, no toast, and the
                // spots already held stay on screen until they age out.
                sota_backoff_s = sota_backoff_s ? sota_backoff_s * 2 : SOTA_PERIOD_S;
                if (sota_backoff_s > SOTA_BACKOFF_MAX_S) sota_backoff_s = SOTA_BACKOFF_MAX_S;
                ESP_LOGW(TAG, "SOTA: spothole unreachable - next try in %d s", sota_backoff_s);
            }
            next_sota_us = esp_timer_get_time() +
                           (int64_t)(ok ? SOTA_PERIOD_S : sota_backoff_s) * 1000000;
        }

        // RBN + DX cluster lane (2026-11-06, replacing net/rbn.c + net/dxcluster.c).
        // One fetch serves both toggles; due whenever EITHER is on, same
        // reasoning fetch_rbn_cluster()'s want_rbn/want_cluster split gives.
        if ((s->rbn_en || s->cluster_en) && now >= next_rbncl_us &&
            !net_quiet_active() && !bg_feed_gate_active()) {
            bool ok = fetch_rbn_cluster(s->rbn_en, s->cluster_en);
            if (ok) {
                rbncl_backoff_s = 0;
            } else {
                rbncl_backoff_s = rbncl_backoff_s ? rbncl_backoff_s * 2 : RBN_CLUSTER_PERIOD_S;
                if (rbncl_backoff_s > RBN_CLUSTER_BACKOFF_MAX_S) rbncl_backoff_s = RBN_CLUSTER_BACKOFF_MAX_S;
                ESP_LOGW(TAG, "RBN/cluster: spothole unreachable - next try in %d s", rbncl_backoff_s);
            }
            next_rbncl_us = esp_timer_get_time() +
                            (int64_t)(ok ? RBN_CLUSTER_PERIOD_S : rbncl_backoff_s) * 1000000;
        }

        // Self-spotting rides on rbn_en alone, same as the old rbn.c (the
        // self-spot check only ever ran inside RBN's own live session).
        if (s->rbn_en && now >= next_rbnself_us && !net_quiet_active() && !bg_feed_gate_active()) {
            bool ok = fetch_rbn_self();
            if (ok) {
                rbnself_backoff_s = 0;
            } else {
                rbnself_backoff_s = rbnself_backoff_s ? rbnself_backoff_s * 2 : RBN_SELF_PERIOD_S;
                if (rbnself_backoff_s > RBN_SELF_BACKOFF_MAX_S) rbnself_backoff_s = RBN_SELF_BACKOFF_MAX_S;
                ESP_LOGW(TAG, "RBN self-spot: spothole unreachable - next try in %d s", rbnself_backoff_s);
            }
            next_rbnself_us = esp_timer_get_time() +
                              (int64_t)(ok ? RBN_SELF_PERIOD_S : rbnself_backoff_s) * 1000000;
        }
    }
}

void spots_init(void)
{
    if (s_store) return;
    s_store   = heap_caps_calloc(SPOTS_MAX, sizeof(spot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_scratch = heap_caps_calloc(SPOTS_MAX, sizeof(spot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_self    = heap_caps_calloc(RBN_SELF_MAX, sizeof(rbn_self_spot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_lock    = xSemaphoreCreateMutex();
    if (!s_store || !s_scratch || !s_self || !s_lock) { ESP_LOGE(TAG, "init failed"); return; }
    // 6144 -> 9216: two qmx_settings_t locals in this file, generous not
    // incremental - see sd_archive.c's comment for why.
    psram_task_create(spots_task, "spots", 11264, NULL, 2, tskNO_AFFINITY);
    ESP_LOGI(TAG, "spot fetcher started (POTA, SOTA, RBN, cluster - all via spothole.app/api except POTA)");
}

/* ---- the spot the operator last chose to work - see spots.h ----------- */
static char     s_pick_call[16];
static uint8_t  s_pick_mode;
static uint32_t s_pick_hz;
static int64_t  s_pick_at;        /* esp_timer us, 0 = nothing picked */

void spots_note_pick(const char *call, uint8_t mode, uint32_t freq_hz)
{
    if (!call || !call[0] || !freq_hz) { spots_clear_pick(); return; }
    snprintf(s_pick_call, sizeof(s_pick_call), "%s", call);
    s_pick_mode = mode;
    s_pick_hz   = freq_hz;
    s_pick_at   = esp_timer_get_time();
}

void spots_clear_pick(void)
{
    s_pick_call[0] = '\0';
    s_pick_hz = 0;
    s_pick_at = 0;
}

bool spots_last_pick(char *call_out, size_t call_sz, uint8_t *mode_out,
                     uint32_t dial_hz, uint32_t tol_hz, int max_age_s)
{
    if (call_out && call_sz) call_out[0] = '\0';
    if (!s_pick_at || !s_pick_call[0]) return false;

    if (max_age_s > 0) {
        int64_t age_s = (esp_timer_get_time() - s_pick_at) / 1000000;
        if (age_s > max_age_s) return false;
    }
    if (tol_hz > 0 && dial_hz) {
        uint32_t d = dial_hz > s_pick_hz ? dial_hz - s_pick_hz : s_pick_hz - dial_hz;
        if (d > tol_hz) return false;
    }
    if (call_out && call_sz) snprintf(call_out, call_sz, "%s", s_pick_call);
    if (mode_out) *mode_out = s_pick_mode;
    return true;
}

/* ---- RBN self-spotting - see spots.h for the contract and the 2026-11-06
 * move off net/rbn.c's telnet feed. Writer is fetch_rbn_self() below, on the
 * spots task; no mutex around s_self/s_self_n, same reasoning the old rbn.c
 * gave - there is exactly one writer, which only ever appends or evicts under
 * its own call, so a reader racing it sees at worst one stale/missing entry
 * for a tick, never torn memory (s_self is a fixed PSRAM array, s_self_n a
 * plain int). */
static void note_self_spot(const char *skimmer, uint32_t freq_hz,
                           float lat, float lon, bool has_pos, int64_t now)
{
    if (!s_self) return;
    for (int i = 0; i < s_self_n; i++) {
        if (strcmp(s_self[i].skimmer, skimmer) == 0) {
            s_self[i].heard_unix = now;
            s_self[i].freq_hz    = freq_hz;
            if (has_pos && !s_self[i].has_pos) {
                s_self[i].lat = lat; s_self[i].lon = lon; s_self[i].has_pos = true;
            }
            return;
        }
    }
    int slot;
    if (s_self_n < RBN_SELF_MAX) {
        slot = s_self_n++;
    } else {
        slot = 0;
        for (int i = 1; i < RBN_SELF_MAX; i++)
            if (s_self[i].heard_unix < s_self[slot].heard_unix) slot = i;
    }
    snprintf(s_self[slot].skimmer, sizeof(s_self[slot].skimmer), "%s", skimmer);
    s_self[slot].freq_hz    = freq_hz;
    s_self[slot].snr_db     = 0;      // spothole has no SNR field - see spots.h
    s_self[slot].heard_unix = now;
    s_self[slot].lat        = lat;
    s_self[slot].lon        = lon;
    s_self[slot].has_pos    = has_pos;
    ESP_LOGI(TAG, "self-spotted by %s on %lu Hz%s", skimmer, (unsigned long)freq_hz,
             has_pos ? "" : " [NO POSITION]");
}

static void expire_self(int64_t now)
{
    if (!s_self) return;
    int keep = 0;
    for (int i = 0; i < s_self_n; i++)
        if (now - s_self[i].heard_unix <= RBN_SELF_TTL_S) s_self[keep++] = s_self[i];
    s_self_n = keep;
}

int rbn_self_spots_get(rbn_self_spot_t *out, int max)
{
    if (!out || max <= 0 || !s_self) return 0;
    expire_self((int64_t)time(NULL));
    int n = s_self_n < max ? s_self_n : max;
    memcpy(out, s_self, (size_t)n * sizeof(rbn_self_spot_t));
    return n;
}

void rbn_self_spots_clear(void)
{
    s_self_n = 0;
}

/* ==========================================================================
   Scheduled events (T116) - see spots.h.

   Lives here rather than in a module of its own so it reuses http_get_json()
   and the spots task. A second copy of the fetch would be a second place for
   the buffer discipline, the User-Agent and the net_quiet gate to drift.
   ========================================================================== */

/* ⚠ The whole-body cap matters: /alerts records are ~1 kB each (callsign,
 * country, flag, zones, lat/long and a nested activity_refs array), and
 * on_data() truncates at RESP_CAP, which would fail cJSON_Parse and cost the
 * WHOLE list rather than the tail. 60 records is ~60 kB against a 160 kB
 * buffer, so it fits with room, and 60 upstream yields far more than
 * SCHED_MAX after the ended ones are dropped. */
/* ⛔ v3, NOT the v1 the spots feeds use, AND TWO FETCHES. Both were found by
 * looking at the bytes after the first version shipped to the bench:
 *
 * 1. v1 /alerts returns `activities: []` on EVERY record - measured, 60 of 60.
 *    The contest test below reads that array, so the Contests filter could
 *    never match anything and the pane showed an empty list. v3 populates it
 *    (`["Contest"]`, `["POTA"]`). The /spots calls stay on v1 deliberately:
 *    they work, and moving them is a separate change with its own risk.
 *
 * 2. The feed is dominated by activations. An unfiltered limit=60 came back
 *    POTA 28, NG3K 21, ParksNPeaks 4, SOTA 4, WWFF 2 and exactly ONE contest -
 *    so a single fetch cannot answer "what contest is on this weekend" however
 *    large the limit. The contest query is asked for separately and merged. */
#define SPOTHOLE_ALERTS_BASE "https://spothole.app/api/v3"
#define SCHED_Q_CONTEST      "/alerts?activity=Contest&limit=24"
#define SCHED_Q_ALL          "/alerts?limit=40"

static sched_event_t    *s_sched;             /* PSRAM, SCHED_MAX entries */
static int               s_sched_n;
static uint32_t          s_sched_ver;
static int64_t           s_sched_at;          /* esp_timer us of last success */
static volatile bool     s_sched_req;
static volatile bool     s_sched_busy;

uint32_t sched_events_version(void) { return s_sched_ver; }
bool     sched_events_busy(void)    { return s_sched_busy; }

int sched_events_age_s(void)
{
    if (!s_sched_at) return -1;
    return (int)((esp_timer_get_time() - s_sched_at) / 1000000);
}

bool sched_events_request(bool force)
{
    if (!wifi_is_connected()) return false;
    int age = sched_events_age_s();
    /* Nothing to do when what we hold is still fresh - opening the pane twice
     * in a minute must not be two fetches on someone else's server. */
    if (!force && age >= 0 && age < SCHED_TTL_S) return false;
    s_sched_req = true;
    return true;
}

/* Display only - the full name stays in the record. The feed's names are
 * sentences ("WA7BNM Contest Calendar", "RSGB HF Contests") and all three
 * ellipsised to "...Contest..." in a column, which told the reader nothing.
 * The distinguishing word is the first one.
 *
 * ⛔ LIVES HERE, NOT IN THE PANE. It was static in ui/sched_modal.c, so
 * /api/sched would have needed a second copy of the rule - and the browser and
 * the glass would then have been free to disagree about what a source is
 * called. One table, both surfaces. */
const char *sched_src_short(const char *src)
{
    if (!src || !src[0]) return "";
    if (strncasecmp(src, "WA7BNM", 6) == 0)   return "WA7BNM";
    if (strncasecmp(src, "RSGB HF", 7) == 0)  return "RSGB HF";
    if (strncasecmp(src, "RSGB VHF", 8) == 0) return "RSGB VHF";
    return src;
}

int sched_events_get(sched_event_t *out, int max)
{
    if (!out || max <= 0 || !s_sched) return 0;
    int64_t now = (int64_t)time(NULL);
    int n = 0;
    for (int i = 0; i < s_sched_n && n < max; i++) {
        /* Drop what has already finished. An alert whose end has passed is
         * history, and the feed carries plenty of them. An event with no
         * usable end time is kept - better a stale row than a missing one. */
        if (s_sched[i].end_unix && s_sched[i].end_unix < now) continue;
        out[n++] = s_sched[i];
    }
    return n;
}

/* ⭐ UPCOMING FIRST, THEN WHAT IS ALREADY RUNNING.
 *
 * A plain sort by start time put every in-progress event at the top, and 53 of
 * 60 records are in progress at any moment - so the first screenful was eight
 * rows all reading NOW and nothing you could plan around. The operator saw
 * exactly that on the bench and assumed it was the data. It was the sort.
 *
 * Within each group, soonest first: upcoming by start, running by the end time,
 * so the one about to finish is not the one you are shown first. */
static int64_t s_sort_now;      /* set once per sort - time() per compare is silly */

static int sched_cmp(const void *a, const void *b)
{
    const sched_event_t *x = a, *y = b;
    bool xr = x->start_unix && x->start_unix <= s_sort_now;
    bool yr = y->start_unix && y->start_unix <= s_sort_now;
    if (xr != yr) return xr ? 1 : -1;          /* running sinks below upcoming */
    if (xr) {
        /* Unknown end sorts last within the running group. */
        int64_t xe = x->end_unix ? x->end_unix : INT64_MAX;
        int64_t ye = y->end_unix ? y->end_unix : INT64_MAX;
        return (xe > ye) - (xe < ye);
    }
    int64_t xs = x->start_unix ? x->start_unix : INT64_MAX;
    int64_t ys = y->start_unix ? y->start_unix : INT64_MAX;
    return (xs > ys) - (xs < ys);
}

/* Clears the flag only when the caller is going to act on it, so a request
 * arriving while net_quiet is up survives to the next pass. */
static bool sched_take_request(void)
{
    if (!s_sched_req) return false;
    s_sched_req = false;
    return true;
}

/* Parse one /alerts body into s_sched starting at *n. Returns the new count.
 * Separate from the fetch so the two queries share every parsing rule - the
 * merge must not become a second place where a contest is recognised. */
static int sched_parse(const char *buf, int n)
{
    cJSON *root = cJSON_Parse(buf);
    if (!cJSON_IsArray(root)) { if (root) cJSON_Delete(root); return n; }

    int64_t now = (int64_t)time(NULL);
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, root) {
        if (n >= SCHED_MAX) break;
        sched_event_t e = {0};

        cJSON *st = cJSON_GetObjectItem(it, "start_time");
        cJSON *en = cJSON_GetObjectItem(it, "end_time");
        if (cJSON_IsNumber(st)) e.start_unix = (int64_t)st->valuedouble;
        if (cJSON_IsNumber(en)) e.end_unix   = (int64_t)en->valuedouble;
        if (e.end_unix && e.end_unix < now) continue;      /* already over */

        const char *src = cJSON_GetStringValue(cJSON_GetObjectItem(it, "source"));
        if (src) snprintf(e.src, sizeof(e.src), "%s", src);

        /* Two independent tests, because each has failed on its own: the
         * activities array is empty on v1 (which is what broke the Contests
         * filter first time), and a source string is a name that can change.
         * Either one saying "contest" is enough. */
        cJSON *acts = cJSON_GetObjectItem(it, "activities");
        cJSON *a = NULL;
        cJSON_ArrayForEach(a, acts) {
            const char *an = cJSON_GetStringValue(a);
            if (an && strcasecmp(an, "Contest") == 0) { e.is_contest = true; break; }
        }
        if (!e.is_contest && src && strcasestr(src, "Contest")) e.is_contest = true;

        const char *comment = cJSON_GetStringValue(cJSON_GetObjectItem(it, "comment"));
        cJSON *calls = cJSON_GetObjectItem(it, "dx_calls");
        const char *call = (cJSON_IsArray(calls) && cJSON_GetArraySize(calls) > 0)
                           ? cJSON_GetStringValue(cJSON_GetArrayItem(calls, 0)) : NULL;

        if (e.is_contest) {
            snprintf(e.what, sizeof(e.what), "%s",
                     (comment && comment[0]) ? comment : (call ? call : "Contest"));
        } else {
            snprintf(e.what, sizeof(e.what), "%s", call ? call : (comment ? comment : "?"));
            cJSON *refs = cJSON_GetObjectItem(it, "activity_refs");
            if (cJSON_IsArray(refs) && cJSON_GetArraySize(refs) > 0) {
                const char *id = cJSON_GetStringValue(
                    cJSON_GetObjectItem(cJSON_GetArrayItem(refs, 0), "id"));
                if (id) snprintf(e.ref, sizeof(e.ref), "%s", id);
            }
        }
        if (!e.what[0]) continue;

        /* The two queries overlap - a contest comes back in both - so drop a
         * repeat of the same thing at the same time rather than showing it
         * twice. */
        bool dup = false;
        for (int i = 0; i < n && !dup; i++)
            if (s_sched[i].start_unix == e.start_unix &&
                strcmp(s_sched[i].what, e.what) == 0) dup = true;
        if (dup) continue;

        s_sched[n++] = e;
    }
    cJSON_Delete(root);
    return n;
}

static void fetch_sched(void)
{
    s_sched_busy = true;

    if (!s_sched) {
        s_sched = heap_caps_calloc(SCHED_MAX, sizeof(*s_sched),
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_sched) { s_sched_busy = false; return; }
    }

    /* Contests FIRST, so that if SCHED_MAX fills they are the ones that
     * survive: activations arrive in bulk from the live feeds anyway, and the
     * contest calendar is the half that cannot be had any other way. */
    static const char *const kQueries[2] = { SCHED_Q_CONTEST, SCHED_Q_ALL };
    int  n = 0;
    int  total_bytes = 0;
    bool any = false;

    for (int q = 0; q < 2; q++) {
        char url[128];
        snprintf(url, sizeof(url), "%s%s", SPOTHOLE_ALERTS_BASE, kQueries[q]);
        char *buf = NULL;
        int len = http_get_json(url, &buf);
        if (len <= 0) continue;              /* the other query may still work */
        total_bytes += len;
        n = sched_parse(buf, n);
        heap_caps_free(buf);
        any = true;
    }

    if (!any) {
        /* ⛔ KEEP WHAT WE HAVE. Ian's own caveat is a design requirement here:
         * spothole being down is an ordinary state, so a failed fetch leaves
         * the last good list and says nothing. */
        s_sched_busy = false;
        return;
    }

    s_sort_now = (int64_t)time(NULL);
    qsort(s_sched, (size_t)n, sizeof(*s_sched), sched_cmp);
    s_sched_n   = n;
    s_sched_at  = esp_timer_get_time();
    s_sched_ver++;
    s_sched_busy = false;

    int contests = 0, upcoming = 0;
    for (int i = 0; i < n; i++) {
        if (s_sched[i].is_contest) contests++;
        if (!s_sched[i].start_unix || s_sched[i].start_unix > s_sort_now) upcoming++;
    }
    ESP_LOGI(TAG, "scheduled events: %d kept (%d contests, %d upcoming, %d bytes)",
             n, contests, upcoming, total_bytes);
}


