#include "spot_alert.h"
#include "spot_match.h"
#include "ui/ui.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "spot_alert";

#define NVS_PART   "user_nvs"
#define NVS_NS     "spotalert"
#define LIST_CHARS (SPOT_MATCH_MAX * SPOT_MATCH_LEN)
#define SEEN       32
#define REPEAT_US  (30LL * 60 * 1000000)   // same call, same band: once per 30 min
#define SHOW_MS    8000

typedef struct { char call[16]; uint16_t mhz; int64_t at; } seen_t;

static EXT_RAM_BSS_ATTR spot_match_list_t s_list;
static EXT_RAM_BSS_ATTR seen_t s_seen[SEEN];
static SemaphoreHandle_t s_lock;

// True the first time this call is met on this band within REPEAT_US. Locked.
static bool is_new(const char *call, uint32_t hz)
{
    uint16_t mhz = (uint16_t)(hz / 1000000);
    int64_t now = esp_timer_get_time();
    int old = 0;
    for (int i = 0; i < SEEN; i++) {
        if (s_seen[i].mhz == mhz && strncmp(s_seen[i].call, call, sizeof s_seen[i].call) == 0) {
            if (now - s_seen[i].at < REPEAT_US) return false;
            s_seen[i].at = now;
            return true;
        }
        if (s_seen[i].at < s_seen[old].at) old = i;
    }
    snprintf(s_seen[old].call, sizeof s_seen[old].call, "%s", call);
    s_seen[old].mhz = mhz;
    s_seen[old].at = now;
    return true;
}

static const char *src_name(spot_source_t s)
{
    switch (s) {
    case SPOT_SRC_POTA: return "POTA";
    case SPOT_SRC_SOTA: return "SOTA";
    case SPOT_SRC_RBN:  return "RBN";
    default:            return "cluster";
    }
}

void spot_alert_spots(const spot_t *list, int n)
{
    if (!s_lock || !s_list.n || !list) return;
    char msg[200];
    int len = 0, found = 0;
    int64_t now = (int64_t)time(NULL);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < n; i++) {
        const spot_t *p = &list[i];
        if (p->heard_unix > 0 && now - p->heard_unix > SPOT_MAX_AGE_S) continue;
        if (!spot_match_call(&s_list, p->call) || !is_new(p->call, p->freq_hz)) continue;
        ESP_LOGI(TAG, "%s %lu Hz (%s)", p->call, (unsigned long)p->freq_hz, src_name(p->source));
        if (++found <= 3) {
            len += snprintf(msg + len, sizeof msg - (size_t)len, "%sSPOT %s  %.3f MHz  %s",
                            len ? "\n" : "", p->call, p->freq_hz / 1e6, src_name(p->source));
        }
    }
    xSemaphoreGive(s_lock);

    if (found > 3) snprintf(msg + len, sizeof msg - (size_t)len, "\n+%d more", found - 3);
    if (found) ui_toast_alert_ms(msg, SHOW_MS);
}

void spot_alert_decode(const char *call, uint32_t dial_hz)
{
    if (!s_lock || !s_list.n || !call) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool hit = spot_match_call(&s_list, call) && is_new(call, dial_hz);
    xSemaphoreGive(s_lock);
    if (!hit) return;

    char msg[64];
    snprintf(msg, sizeof msg, "HEARD %s  %.3f MHz", call, dial_hz / 1e6);
    ESP_LOGI(TAG, "%s", msg);
    ui_toast_alert_ms(msg, SHOW_MS);
}

void spot_alert_get(char *out, size_t out_sz)
{
    if (!out || !out_sz) return;
    out[0] = '\0';
    if (!s_lock) return;
    size_t len = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < s_list.n && len < out_sz; i++)
        len += (size_t)snprintf(out + len, out_sz - len, "%s%s", i ? "," : "", s_list.item[i]);
    xSemaphoreGive(s_lock);
}

void spot_alert_set(const char *list)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    spot_match_parse(list, &s_list);
    memset(s_seen, 0, sizeof s_seen);      // a new list alerts again at once
    xSemaphoreGive(s_lock);

    char norm[LIST_CHARS];
    spot_alert_get(norm, sizeof norm);
    nvs_handle_t h;
    if (nvs_open_from_partition(NVS_PART, NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "list", norm);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "list: %s", norm[0] ? norm : "(off)");
}

void spot_alert_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    nvs_handle_t h;
    if (nvs_open_from_partition(NVS_PART, NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        char text[LIST_CHARS];
        size_t len = sizeof text;
        if (nvs_get_str(h, "list", text, &len) == ESP_OK) spot_match_parse(text, &s_list);
        nvs_close(h);
    }
}
