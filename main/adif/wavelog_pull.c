// Roster confirmations pulled from Wavelog - see wavelog_pull.h.
#include "wavelog_pull.h"
#include "wavelog_parse.h"
#include "award.h"
#include "cloudlog_upload.h"   // cloudlog_address_ok, cloudlog_api_url

#include "wifi.h"
#include "net/net_quiet.h"
#include "storage/settings.h"
#include "util/psram_task.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "wavelog";

#define REFRESH_MS (6 * 3600 * 1000)
#define RETRY_MS   (15 * 60 * 1000)
#define CHUNK      4096

static SemaphoreHandle_t s_mutex;
static wavelog_pull_status_t s_st;
static volatile bool s_request;

typedef struct {
    award_import_t *im;
    bool too_long;           // 32 KB without <EOR>: not ADIF
} sink_ctx_t;

static void sink(void *ctx, const char *text, size_t n)
{
    sink_ctx_t *s = ctx;
    if (s->too_long) return;
    if (!award_import_feed(s->im, text, n)) s->too_long = true;
}

static void finish(bool ok, int rows, const char *msg)
{
    award_summary_t sm = {0};
    if (ok) award_summary(AWARD_BAND_ANY, &sm);
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_st.busy = false;
    s_st.ok = ok;
    time_t now = time(NULL);
    s_st.when = now > 1700000000 ? (int64_t)now : 0;
    if (ok) {
        s_st.rows = rows;
        s_st.worked = sm.ref_worked;
        s_st.confirmed = sm.ref_confirmed_e;
    }
    snprintf(s_st.msg, sizeof s_st.msg, "%s", msg);
    xSemaphoreGive(s_mutex);
    if (ok) ESP_LOGI(TAG, "pull ok: %s", msg);
    else    ESP_LOGW(TAG, "pull failed: %s", msg);
}

// The station id field: one id as a string (every Wavelog takes that), or a
// JSON array when the operator wrote several ("1,3"). Digits and commas only:
// it goes into the request body, and Wavelog itself refuses anything else.
static bool station_json(const char *in, char *out, size_t out_sz)
{
    const char *s = in && in[0] ? in : "1";
    bool several = strchr(s, ',') != NULL;
    size_t o = 0;
    if (several && o < out_sz) out[o++] = '[';
    if (o < out_sz) out[o++] = '"';
    for (const char *p = s; *p && o + 4 < out_sz; p++) {
        if (*p >= '0' && *p <= '9') out[o++] = *p;
        else if (*p == ',' ) { out[o++] = '"'; out[o++] = ','; out[o++] = '"'; }
        else if (*p != ' ') return false;
    }
    if (o + 3 >= out_sz) return false;
    out[o++] = '"';
    if (several) out[o++] = ']';
    out[o] = '\0';
    return true;
}

static bool pull_once(void)
{
    qmx_settings_t *cfg = heap_caps_malloc(sizeof *cfg, MALLOC_CAP_SPIRAM);
    if (!cfg) { finish(false, 0, "no memory"); return false; }
    settings_load_all(cfg);
    char url[160], key[64], stn[32], why[80];
    snprintf(key, sizeof key, "%s", cfg->cloudlog_key);
    bool have = cfg->cloudlog_url[0] && cfg->cloudlog_key[0];
    bool addr_ok = have && cloudlog_address_ok(cfg->cloudlog_url, why, sizeof why);
    bool stn_ok = station_json(cfg->cloudlog_station, stn, sizeof stn);
    if (have) cloudlog_api_url(cfg->cloudlog_url, "get_contacts_adif", url, sizeof url);
    heap_caps_free(cfg);
    if (!have)    { finish(false, 0, "Wavelog is not set up (QSO upload: Cloudlog / Wavelog URL and key)"); return false; }
    if (!addr_ok) { finish(false, 0, why); return false; }
    if (!stn_ok)  { finish(false, 0, "the station id must be a number, or numbers with commas"); return false; }
    for (char *k = key; *k; k++)
        if (*k == '"' || *k == '\\' || (unsigned char)*k < 0x20) {
            finish(false, 0, "the API key holds a character it cannot have");
            return false;
        }

    // fetchfromid 0 + a limit no log reaches = the whole log in one reply.
    // The fields list is what lets Wavelog drop duplicate rows. STATE is the
    // roster's State/province (Wavelog fills it from its callbook); CALL and
    // GRIDSQUARE are left out on purpose: either makes nearly every QSO a row
    // of its own, and a record without STATE has nothing a call rule would add
    // for a confirmation (subdiv.h: only the STATE field confirms).
    char body[384];
    int blen = snprintf(body, sizeof body,
        "{\"key\":\"%s\",\"station_id\":%s,\"fetchfromid\":0,\"limit\":10000000,"
        "\"output_format\":\"json\",\"fields\":[\"DXCC\",\"BAND\",\"STATE\",\"LOTW_QSL_RCVD\",\"QSL_RCVD\"]}",
        key, stn);
    if (blen < 0 || blen >= (int)sizeof body) { finish(false, 0, "request too long"); return false; }

    award_import_t *im = award_import_begin(AWARD_CFM_DEFAULT | AWARD_SRC_WAVELOG);
    wavelog_parse_t *p = heap_caps_malloc(sizeof *p, MALLOC_CAP_SPIRAM);
    char *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM);
    if (!im || !p || !buf) {
        if (im) award_import_abort(im);
        heap_caps_free(p);
        heap_caps_free(buf);
        finish(false, 0, "no memory");
        return false;
    }
    sink_ctx_t sc = { .im = im };
    wavelog_parse_begin(p, sink, &sc);

    esp_http_client_config_t hc = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        // Wavelog builds the whole reply before it sends a byte; a big log on
        // a small server takes a while.
        .timeout_ms = 60000,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    char msg[96] = "";
    int status = 0;
    size_t total = 0;
    bool ok = false;
    int64_t t0 = esp_timer_get_time();
    if (!c) { snprintf(msg, sizeof msg, "no HTTP client"); goto out; }
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_header(c, "Accept", "application/json");
    if (esp_http_client_open(c, blen) != ESP_OK ||
        esp_http_client_write(c, body, blen) != blen) {
        snprintf(msg, sizeof msg, "cannot reach the Wavelog server");
        goto out;
    }
    esp_http_client_fetch_headers(c);
    status = esp_http_client_get_status_code(c);
    // The body is read on failure too: Wavelog says why in {"reason":...}.
    for (;;) {
        int r = esp_http_client_read(c, buf, CHUNK);
        if (r < 0) break;
        if (r == 0) break;
        wavelog_parse_feed(p, buf, (size_t)r);
        total += (size_t)r;
        if (p->bad || sc.too_long) break;
        taskYIELD();
    }
    bool complete = wavelog_parse_end(p);
    int rows = p->saw_qsos ? p->rows : 0;
    if (status == 404) {
        snprintf(msg, sizeof msg, "no Wavelog API at this address (404) - check the URL");
    } else if (p->status[0] && strcmp(p->status, "successful") != 0) {
        snprintf(msg, sizeof msg, "Wavelog: %.80s", p->reason[0] ? p->reason : p->status);
    } else if (status != 200) {
        snprintf(msg, sizeof msg, "the server answered HTTP %d", status);
    } else if (!complete || sc.too_long) {
        snprintf(msg, sizeof msg, p->bad || !p->status[0] ? "the reply is not Wavelog's (is the URL right?)"
                                                          : "the reply broke off - try again");
    } else if (!p->saw_qsos && !p->saw_adif) {
        snprintf(msg, sizeof msg, "Wavelog has no QSOs for station %s", stn);
    } else {
        ok = true;
    }
    if (ok) {
        award_parse_stats_t st;
        char err[96] = "";
        bool saved = award_import_end(im, &st, err, sizeof err);
        im = NULL;   // end frees it, success or not
        if (!saved) { ok = false; snprintf(msg, sizeof msg, "%s", err); }
        else {
            snprintf(msg, sizeof msg, "%d %s, %d confirmed", p->saw_qsos ? rows : st.records,
                     p->saw_qsos ? "rows" : "QSOs", st.confirmed);
            rows = p->saw_qsos ? rows : st.records;
        }
    }
    ESP_LOGI(TAG, "HTTP %d, %u bytes in %lld ms, %s reply, %d rows",
             status, (unsigned)total, (long long)((esp_timer_get_time() - t0) / 1000),
             p->saw_qsos ? "json" : p->saw_adif ? "adif" : "no", p->rows);
    if (ok) {
        heap_caps_free(p);
        heap_caps_free(buf);
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
        finish(true, rows, msg);
        return true;
    }
out:
    if (im) award_import_abort(im);
    heap_caps_free(p);
    heap_caps_free(buf);
    if (c) { esp_http_client_close(c); esp_http_client_cleanup(c); }
    finish(false, 0, msg);
    return false;
}

static void wavelog_task(void *arg)
{
    (void)arg;
    int64_t next_us = 0;
    bool was_on = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        bool on = settings_get_roster_wavelog();
        if (on && !was_on) next_us = 0;   // just turned on (or boot with it on)
        was_on = on;
        bool asked = s_request;
        if (!on && !asked) continue;
        if (!wifi_is_connected() || !wifi_time_is_valid() || net_quiet_active()) continue;
        if (!asked && esp_timer_get_time() < next_us) continue;
        s_request = false;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_st.busy = true;
        xSemaphoreGive(s_mutex);
        bool ok = pull_once();
        next_us = esp_timer_get_time() + (int64_t)(ok ? REFRESH_MS : RETRY_MS) * 1000;
    }
}

void wavelog_pull_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    psram_task_create(wavelog_task, "wavelog", 8192, NULL, 2, tskNO_AFFINITY);
}

void wavelog_pull_request(void)
{
    if (!s_mutex) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_st.busy = true;   // shows "pulling" at once, before the task wakes
    xSemaphoreGive(s_mutex);
    s_request = true;
}

void wavelog_pull_status(wavelog_pull_status_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_mutex) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *out = s_st;
    xSemaphoreGive(s_mutex);
}
