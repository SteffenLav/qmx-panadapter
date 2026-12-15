// F43: the sender. See wavelog_radio.h. One task, stack in PSRAM, never deleted.
// ⛔ No NVS write here (a PSRAM-stack task must not write flash): the switch is
// written by wavelog_radio_set_enabled(), called from the web server task.
#include "wavelog_radio.h"
#include "cloudlog_upload.h"
#include "settings.h"
#include "cat/cat.h"
#include "ui/ui.h"
#include "util/psram_task.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "wl_radio";
#define NS "wl_radio"
#define MIN_GAP_US   2000000LL
#define KEEPALIVE_US 30000000LL

static volatile bool s_on;
static wavelog_radio_status_t s_st;

bool wavelog_radio_enabled(void) { return s_on; }

void wavelog_radio_set_enabled(bool on)
{
    if (s_on == on) return;
    s_on = on;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "on", on);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "%s", on ? "on" : "off");
}

void wavelog_radio_status(wavelog_radio_status_t *s) { if (s) *s = s_st; }

static void fail(const char *why)
{
    snprintf(s_st.error, sizeof s_st.error, "%s", why);
}

/* One request. Returns true when Wavelog answered 2xx. */
static bool send_one(unsigned hz, const char *mode)
{
    SETTINGS_ON_HEAP(cfg);
    settings_load_all(cfg);
    if (!cfg->cloudlog_url[0] || !cfg->cloudlog_key[0]) { fail("Cloudlog / Wavelog is not set up"); s_st.last_status = 0; return false; }
    char why[80];
    if (!cloudlog_address_ok(cfg->cloudlog_url, why, sizeof why)) { fail(why); s_st.last_status = 0; return false; }
    char url[160];
    cloudlog_api_url(cfg->cloudlog_url, "radio", url, sizeof url);
    static char body[420];
    int n = wavelog_radio_body(body, sizeof body, cfg->cloudlog_key, "QMX Tab5", hz, mode, (long)time(NULL));
    if (n < 0) { fail("request too long"); return false; }
    esp_http_client_config_t hc = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 8000,
                                    .crt_bundle_attach = esp_crt_bundle_attach };
    esp_http_client_handle_t c = esp_http_client_init(&hc);
    if (!c) { fail("client init failed"); return false; }
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_post_field(c, body, n);
    esp_err_t e = esp_http_client_perform(c);
    int status = e == ESP_OK ? esp_http_client_get_status_code(c) : 0;
    esp_http_client_cleanup(c);
    s_st.last_status = status;
    if (e != ESP_OK) { snprintf(s_st.error, sizeof s_st.error, "no answer: %.40s", esp_err_to_name(e)); return false; }
    if (status < 200 || status >= 300) { snprintf(s_st.error, sizeof s_st.error, "HTTP %d from Wavelog", status); return false; }
    s_st.error[0] = 0;
    s_st.sent++;
    s_st.hz = hz;
    snprintf(s_st.mode, sizeof s_st.mode, "%s", mode);
    return true;
}

static void task(void *arg)
{
    (void)arg;
    unsigned last_hz = 0;
    char last_mode[8] = "";
    int64_t last_try = -KEEPALIVE_US * 2;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!s_on) { last_hz = 0; continue; }
        unsigned hz = cat_get_frequency();
        if (!hz) continue;                               /* no radio link: nothing true to say */
        const char *mode = wavelog_radio_mode(ui_get_mode_str());
        int64_t now = esp_timer_get_time();
        bool changed = hz != last_hz || strcmp(mode, last_mode) != 0;
        if (!(changed ? now - last_try >= MIN_GAP_US : now - last_try >= KEEPALIVE_US)) continue;
        last_try = now;
        if (send_one(hz, mode)) {
            last_hz = hz;
            snprintf(last_mode, sizeof last_mode, "%s", mode);
        } else {
            last_hz = 0;                                 /* retry at the next keep-alive gap */
            last_try = now + KEEPALIVE_US / 2;           /* back off 15 s more after a failure */
        }
    }
}

void wavelog_radio_init(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "on", &v); nvs_close(h); }
    s_on = v != 0;
    if (!psram_task_create(task, "wl_radio", 12288, NULL, 2, tskNO_AFFINITY))
        ESP_LOGE(TAG, "not started");
}
