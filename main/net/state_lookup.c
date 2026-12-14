// State/province callbook lookup - see state_lookup.h.
//
// callook.info: GET https://callook.info/CALL/json. Free, no key, no stated
// rate limit; offline during its daily database update (status "UPDATING").
// HamQTH (v1 XML, https://www.hamqth.com/developers.php):
//   login   https://www.hamqth.com/xml.php?u=USER&p=PASS -> <session_id>, 1 h
//   search  https://www.hamqth.com/xml.php?id=SID&callsign=CALL&prg=NAME
//   errors  "Wrong user name or password", "Session does not exist or expired",
//           "Callsign not found"
// HamQTH asks apps to credit it ("Data provided by HamQTH.com"): the web page
// does, next to the account fields.
#include "util/country.h"
#include "state_lookup.h"
#include "state_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_crt_bundle.h"
#include "esp_attr.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "adif/adif_log.h"
#include "adif/award.h"
#include "adif/award_idx.h"
#include "adif/subdiv.h"
#include "net/net_quiet.h"
#include "storage/settings.h"
#include "util/geo_coords.h"
#include "util/psram_task.h"

static const char *TAG = "state_lu";

#define RX_SZ        4096
#define CALL_LEN     12      // a base call; compound calls are not looked up
#define CACHE_SIZE   512     // a session's worth of US/RU stations heard
#define PENDING_CAP  32
#define GAP_MS       1000    // between requests, either service
#define BACKOFF_MS   60000   // after a transport error or callook UPDATING
#define HQ_SESSION_MS (55 * 60 * 1000)   // HamQTH says 1 h; renew before it

typedef struct {
    char    call[CALL_LEN];
    int16_t sub;             // >= 0 the subdivision, -1 answered without one
    bool    used;
} cache_t;

typedef struct {
    char     call[CALL_LEN];
    uint16_t dxcc;
    bool     used;
} pending_t;

static EXT_RAM_BSS_ATTR cache_t   s_cache[CACHE_SIZE];
static EXT_RAM_BSS_ATTR pending_t s_pending[PENDING_CAP];
static int s_cache_next;
static SemaphoreHandle_t s_mx;

static char    s_hq_user[40], s_hq_pass[40], s_hq_sid[64];
static int64_t s_hq_sid_ms;
static volatile bool s_hq_rejected, s_hq_login_failed;

// The base call for a lookup: upper case, an all-letter suffix (/P, /M)
// dropped. A prefix or a digit suffix (VE3/K1ABC, K1ABC/4) can mean another
// entity or area, so those are not looked up.
static bool base_call(const char *call, char *out, size_t out_sz)
{
    size_t n = 0;
    const char *p = call;
    for (; *p && *p != '/'; p++) {
        if (n + 1 >= out_sz) return false;
        out[n++] = (char)toupper((unsigned char)*p);
    }
    out[n] = '\0';
    if (*p == '/')
        for (p++; *p; p++)
            if (!isalpha((unsigned char)*p)) return false;
    return n >= 3;
}

static int cache_find_locked(const char *call)   // -2 = not cached
{
    for (int i = 0; i < CACHE_SIZE; i++)
        if (s_cache[i].used && strcmp(s_cache[i].call, call) == 0) return s_cache[i].sub;
    return -2;
}

static void cache_put(const char *call, int sub)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    int slot = -1;
    for (int i = 0; i < CACHE_SIZE && slot < 0; i++)
        if (s_cache[i].used && strcmp(s_cache[i].call, call) == 0) slot = i;
    if (slot < 0) { slot = s_cache_next; s_cache_next = (s_cache_next + 1) % CACHE_SIZE; }
    snprintf(s_cache[slot].call, sizeof s_cache[slot].call, "%s", call);
    s_cache[slot].sub = (int16_t)sub;
    s_cache[slot].used = true;
    xSemaphoreGive(s_mx);
}

// The cached subdivision of a call, for an entity, or -1.
static int cached_sub(uint16_t dxcc, const char *call)
{
    if (!s_mx || !call) return -1;
    char b[CALL_LEN];
    if (!base_call(call, b, sizeof b)) return -1;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    int sub = cache_find_locked(b);
    xSemaphoreGive(s_mx);
    // The entity check matters for a call that moved between entities
    // (KH6 vs W): a cached Hawaii answer must not place a mainland row.
    return sub >= 0 && subdiv_group(sub) == subdiv_group_of_dxcc(dxcc) ? sub : -1;
}

// ---- hooks ------------------------------------------------------------------

static int hook_subdiv(uint16_t dxcc, const char *call) { return cached_sub(dxcc, call); }

static bool hook_state(const char *call, char *out, size_t out_sz)
{
    int sub = cached_sub(country_dxcc_for_call(call), call);
    if (sub < 0) return false;
    snprintf(out, out_sz, "%s", subdiv_code(sub));
    return true;
}

static bool hamqth_configured(void) { return s_hq_user[0] && s_hq_pass[0] && !s_hq_rejected; }

static void hook_want(uint16_t dxcc, const char *call)
{
    int g = subdiv_group_of_dxcc(dxcc);
    // A source exists only for these two groups (see the header).
    if (g != 0 && !(g == 4 && hamqth_configured())) return;
    char b[CALL_LEN];
    if (!s_mx || !base_call(call, b, sizeof b)) return;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (cache_find_locked(b) == -2) {
        int free_slot = -1;
        bool queued = false;
        for (int i = 0; i < PENDING_CAP; i++) {
            if (s_pending[i].used && strcmp(s_pending[i].call, b) == 0) { queued = true; break; }
            if (!s_pending[i].used && free_slot < 0) free_slot = i;
        }
        // A full queue drops the call; the roster asks again on its next redraw.
        if (!queued && free_slot >= 0) {
            snprintf(s_pending[free_slot].call, CALL_LEN, "%s", b);
            s_pending[free_slot].dxcc = dxcc;
            s_pending[free_slot].used = true;
        }
    }
    xSemaphoreGive(s_mx);
}

static bool pop_pending(pending_t *out)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    for (int i = 0; i < PENDING_CAP; i++) {
        if (s_pending[i].used) {
            *out = s_pending[i];
            s_pending[i].used = false;
            xSemaphoreGive(s_mx);
            return true;
        }
    }
    xSemaphoreGive(s_mx);
    return false;
}

// ---- HTTP -------------------------------------------------------------------

typedef struct { char *buf; int len; } rx_t;

static esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_DATA) {
        rx_t *r = e->user_data;
        int room = RX_SZ - 1 - r->len;
        int n = e->data_len < room ? e->data_len : room;
        if (n > 0) { memcpy(r->buf + r->len, e->data, n); r->len += n; }
    }
    return ESP_OK;
}

static bool http_get(const char *url, char *rx)
{
    rx_t r = {rx, 0};
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = on_http,
        .user_data = &r,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
        .user_agent = "qmx-panadapter",
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    esp_err_t err = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    rx[r.len] = '\0';
    if (err != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "GET failed: %s, HTTP %d", esp_err_to_name(err), status);
        return false;
    }
    return true;
}

static void url_encode(const char *in, char *out, size_t out_sz)
{
    size_t o = 0;
    for (; *in && o + 4 < out_sz; in++) {
        unsigned char c = (unsigned char)*in;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = (char)c;
        else { snprintf(out + o, 4, "%%%02X", c); o += 3; }
    }
    out[o] = '\0';
}

// ---- sources ----------------------------------------------------------------

static sp_result_t callook(const char *call, char *st, size_t st_sz, char *rx)
{
    char url[64];
    snprintf(url, sizeof url, "https://callook.info/%s/json", call);
    if (!http_get(url, rx)) return SP_RETRY;
    return state_parse_callook(rx, st, st_sz);
}

static bool hq_login(char *rx)
{
    char u[124], p[124], url[300];
    url_encode(s_hq_user, u, sizeof u);
    url_encode(s_hq_pass, p, sizeof p);
    snprintf(url, sizeof url, "https://www.hamqth.com/xml.php?u=%s&p=%s", u, p);
    s_hq_sid[0] = '\0';
    if (!http_get(url, rx)) { s_hq_login_failed = true; return false; }
    char err[96];
    if (state_parse_xml_tag(rx, "session_id", s_hq_sid, sizeof s_hq_sid) && s_hq_sid[0]) {
        s_hq_sid_ms = esp_timer_get_time() / 1000;
        s_hq_login_failed = false;
        ESP_LOGI(TAG, "HamQTH: logged in");
        return true;
    }
    s_hq_login_failed = true;
    if (state_parse_xml_tag(rx, "error", err, sizeof err)) {
        // A wrong password stays wrong: stop until the account changes.
        if (strstr(err, "Wrong")) s_hq_rejected = true;
        ESP_LOGW(TAG, "HamQTH login: %s", err);
    }
    return false;
}

// tag = "us_state" or "oblast". The value is mapped by subdiv_index() only:
// a value that is not an ADIF code is logged and answers nothing.
static sp_result_t hamqth(const char *call, const char *tag, char *val, size_t val_sz, char *rx)
{
    val[0] = '\0';
    if (!hamqth_configured()) return SP_NONE;
    for (int attempt = 0; attempt < 2; attempt++) {
        int64_t now = esp_timer_get_time() / 1000;
        if ((!s_hq_sid[0] || now - s_hq_sid_ms > HQ_SESSION_MS) && !hq_login(rx)) return SP_RETRY;
        char url[160];
        snprintf(url, sizeof url, "https://www.hamqth.com/xml.php?id=%s&callsign=%s&prg=qmx-panadapter",
                 s_hq_sid, call);
        if (!http_get(url, rx)) return SP_RETRY;
        char err[96];
        if (state_parse_xml_tag(rx, "error", err, sizeof err)) {
            if (strstr(err, "ession")) { s_hq_sid[0] = '\0'; continue; }   // expired: log in again
            return SP_NONE;   // "Callsign not found"
        }
        if (!strstr(rx, "<search>")) return SP_RETRY;
        state_parse_xml_tag(rx, tag, val, val_sz);
        return val[0] ? SP_FOUND : SP_NONE;
    }
    return SP_RETRY;
}

// One lookup. Returns false on a transport-type failure (back off, nothing cached).
static bool resolve(const pending_t *pq, char *rx)
{
    int g = subdiv_group_of_dxcc(pq->dxcc);
    char v[48];
    sp_result_t r = SP_NONE;
    const char *src = "";
    if (g == 0) {
        r = callook(pq->call, v, sizeof v, rx);
        src = "callook";
        if (r == SP_RETRY) return false;
        if (r == SP_NONE && hamqth_configured()) {
            r = hamqth(pq->call, "us_state", v, sizeof v, rx);
            src = "HamQTH";
        }
    } else if (g == 4) {
        r = hamqth(pq->call, "oblast", v, sizeof v, rx);
        src = "HamQTH";
    }
    if (r == SP_RETRY) return false;
    int sub = r == SP_FOUND ? subdiv_index(pq->dxcc, v) : -1;
    if (r == SP_FOUND && sub < 0)
        // Measurement, not an error: HamQTH's oblast format is not documented.
        ESP_LOGW(TAG, "%s: %s gave \"%s\", not an ADIF code for DXCC %u", pq->call, src, v,
                 (unsigned)pq->dxcc);
    else
        ESP_LOGI(TAG, "%s -> %s (%s)", pq->call, sub >= 0 ? subdiv_code(sub) : "none", src);
    cache_put(pq->call, sub);
    return true;
}

static void refresh_creds(void)
{
    char u[40], p[40];
    settings_get_hamqth_creds(u, p);
    if (strcmp(u, s_hq_user) || strcmp(p, s_hq_pass)) {
        snprintf(s_hq_user, sizeof s_hq_user, "%s", u);
        snprintf(s_hq_pass, sizeof s_hq_pass, "%s", p);
        s_hq_sid[0] = '\0';
        s_hq_rejected = false;
        s_hq_login_failed = false;
    }
}

static void task(void *arg)
{
    (void)arg;
    // Static, so the task can never fail and end (a PSRAM-stack task must not
    // vTaskDelete itself - check_psram_tasks).
    static EXT_RAM_BSS_ATTR char rx[RX_SZ];
    int64_t next_creds = 0, next_try = 0;
    for (;;) {
        int64_t now = esp_timer_get_time() / 1000;
        if (now >= next_creds) { refresh_creds(); next_creds = now + 5000; }
        if (!settings_get_roster_sub_groups() || net_quiet_active() || now < next_try) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        pending_t pq;
        if (!pop_pending(&pq)) { vTaskDelay(pdMS_TO_TICKS(300)); continue; }
        if (!resolve(&pq, rx)) {
            next_try = esp_timer_get_time() / 1000 + BACKOFF_MS;
            ESP_LOGW(TAG, "%s: no answer, retry in %d s", pq.call, BACKOFF_MS / 1000);
        }
        vTaskDelay(pdMS_TO_TICKS(GAP_MS));
    }
}

void state_lookup_start(void)
{
    if (s_mx) return;
    s_mx = xSemaphoreCreateMutex();
    award_idx_set_subdiv_hook(hook_subdiv);
    award_set_sub_want_hook(hook_want);
    adif_log_set_state_hook(hook_state);
    psram_task_create(task, "state_lu", 6144, NULL, 3, tskNO_AFFINITY);
}

const char *state_lookup_hamqth_status(void)
{
    if (!s_mx) return "off";
    if (!s_hq_user[0] || !s_hq_pass[0]) return "no account";
    if (s_hq_rejected) return "rejected";
    if (s_hq_login_failed) return "login failed";
    return s_hq_sid[0] ? "ok" : "not used yet";
}
