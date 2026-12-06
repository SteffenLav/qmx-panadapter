// LoTW user activity: the device side - fetch, hold, look up. See lotw_act.h.
//
// Fetched only while the roster's "LoTW users" filter is on, so a station
// that never uses the roster never downloads 6.4 MB. Once when it is turned
// on (or at boot with it on), then every 24 h with If-None-Match: ARRL
// rewrites the file about weekly, so most daily checks are a 304.
//
// The list is parsed as it streams in and only the recent calls are kept;
// the old list stays live until the new one is complete, so a failed or
// half-finished download never empties the filter.
#include "lotw_act.h"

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

static const char *TAG = "lotw_act";

#define LOTW_ACT_URL   "https://lotw.arrl.org/lotw-user-activity.csv"
#define RECENT_DAYS    183            // "uploaded within 6 months"
#define REFRESH_MS     (24 * 3600 * 1000)
#define RETRY_MS       (10 * 60 * 1000)
#define CHUNK          4096

static SemaphoreHandle_t s_mutex;
static uint64_t *s_calls;            // sorted, PSRAM
static size_t    s_n;
static bool      s_loaded;
static int64_t   s_fetched;
static char      s_error[48];
static char      s_etag[64];

static void *psram_realloc(void *p, size_t n)
{
    return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM);
}

static void set_error(const char *e)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    snprintf(s_error, sizeof s_error, "%s", e);
    xSemaphoreGive(s_mutex);
}

// Returns true when the list is current (new list loaded, or 304).
static bool fetch_once(void)
{
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    int cutoff = lotw_act_days_before(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, RECENT_DAYS);

    esp_http_client_config_t cfg = {
        .url = LOTW_ACT_URL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 20000,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) { set_error("no HTTP client"); return false; }
    bool have = false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    have = s_loaded;
    xSemaphoreGive(s_mutex);
    if (have && s_etag[0]) esp_http_client_set_header(c, "If-None-Match", s_etag);

    int64_t t0 = esp_timer_get_time();
    esp_err_t err = esp_http_client_open(c, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(c);
        set_error("cannot reach lotw.arrl.org");
        ESP_LOGW(TAG, "open: %s", esp_err_to_name(err));
        return false;
    }
    esp_http_client_fetch_headers(c);
    int status = esp_http_client_get_status_code(c);
    if (status == 304) {
        esp_http_client_cleanup(c);
        ESP_LOGI(TAG, "list unchanged (304)");
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        s_fetched = (int64_t)now;
        s_error[0] = 0;
        xSemaphoreGive(s_mutex);
        return true;
    }
    if (status != 200) {
        esp_http_client_cleanup(c);
        char e[48];
        snprintf(e, sizeof e, "lotw.arrl.org answered %d", status);
        set_error(e);
        ESP_LOGW(TAG, "%s", e);
        return false;
    }
    char etag[sizeof s_etag] = "";
    char *et = NULL;
    if (esp_http_client_get_header(c, "ETag", &et) == ESP_OK && et)
        snprintf(etag, sizeof etag, "%s", et);

    char *buf = heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM);
    if (!buf) { esp_http_client_cleanup(c); set_error("no memory"); return false; }
    lotw_act_parse_t p;
    lotw_act_parse_begin(&p, cutoff, psram_realloc);
    size_t total = 0;
    bool ok = true;
    for (;;) {
        int r = esp_http_client_read(c, buf, CHUNK);
        if (r < 0) { ok = false; break; }
        if (r == 0) {
            if (esp_http_client_is_complete_data_received(c)) break;
            ok = false;   // connection closed early
            break;
        }
        lotw_act_parse_feed(&p, buf, (size_t)r);
        total += (size_t)r;
        if (p.oom) { ok = false; break; }
        taskYIELD();
    }
    heap_caps_free(buf);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    int64_t ms = (esp_timer_get_time() - t0) / 1000;

    if (!ok || !lotw_act_parse_end(&p) || p.n == 0) {
        heap_caps_free(p.calls);
        set_error(p.oom ? "no memory for the list" : "download broke off");
        ESP_LOGW(TAG, "fetch failed after %u bytes in %lld ms (oom=%d)",
                 (unsigned)total, (long long)ms, p.oom);
        return false;
    }
    // Trim to size: the array grew in 80 K-call steps.
    uint64_t *fit = heap_caps_realloc(p.calls, p.n * sizeof *fit, MALLOC_CAP_SPIRAM);
    if (fit) p.calls = fit;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint64_t *old = s_calls;
    s_calls = p.calls;
    s_n = p.n;
    s_loaded = true;
    s_fetched = (int64_t)now;
    s_error[0] = 0;
    snprintf(s_etag, sizeof s_etag, "%s", etag);
    xSemaphoreGive(s_mutex);
    heap_caps_free(old);
    ESP_LOGI(TAG, "list loaded: %u bytes in %lld ms, %d lines, %u calls since %d (%u KB), %d too long, %d bad",
             (unsigned)total, (long long)ms, p.lines, (unsigned)p.n, cutoff,
             (unsigned)(p.n * sizeof(uint64_t) / 1024), p.too_long, p.bad);
    return true;
}

static void lotw_act_task(void *arg)
{
    (void)arg;
    int64_t next_us = 0;
    bool was_on = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        bool on = settings_get_roster_lotw_only();
        if (on && !was_on) next_us = 0;   // just turned on: fetch now if not loaded
        was_on = on;
        if (!on) continue;
        if (!wifi_is_connected() || !wifi_time_is_valid() || net_quiet_active()) continue;
        if (esp_timer_get_time() < next_us) continue;
        bool ok = fetch_once();
        next_us = esp_timer_get_time() + (int64_t)(ok ? REFRESH_MS : RETRY_MS) * 1000;
    }
}

void lotw_act_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    psram_task_create(lotw_act_task, "lotw_act", 8192, NULL, 2, tskNO_AFFINITY);
}

lotw_act_t lotw_act_recent(const char *call)
{
    if (!s_mutex) return LOTW_ACT_UNKNOWN;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    lotw_act_t r = !s_loaded ? LOTW_ACT_UNKNOWN
                 : lotw_act_list_contains(s_calls, s_n, call) ? LOTW_ACT_YES : LOTW_ACT_NO;
    xSemaphoreGive(s_mutex);
    return r;
}

void lotw_act_status(lotw_act_status_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_mutex) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    out->loaded = s_loaded;
    out->calls = (int)s_n;
    out->fetched = s_fetched;
    snprintf(out->error, sizeof out->error, "%s", s_error);
    xSemaphoreGive(s_mutex);
}
