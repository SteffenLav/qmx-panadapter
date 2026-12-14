#include "self_spot.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui/ui.h"

static const char *TAG = "self_spot";

#define POTA_SPOT_URL "https://api.pota.app/spot"
#define GAP_US        (30 * 1000 * 1000)   // one spot per 30 s is plenty

static char          s_test_url[96];
static volatile bool s_busy;
static int64_t       s_last_ok_us;
static char          s_result[80];

bool self_spot_is_test(void) { return s_test_url[0] != '\0'; }
bool self_spot_busy(void) { return s_busy; }
const char *self_spot_result(void) { return s_result; }

bool self_spot_set_test_url(const char *url)
{
    if (!url) return false;
    if (*url) {
        unsigned a, b;
        if (strlen(url) >= sizeof s_test_url) return false;
        if (sscanf(url, "http://%u.%u.", &a, &b) != 2) return false;
        if (!(a == 10 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b <= 31))) return false;
    }
    snprintf(s_test_url, sizeof s_test_url, "%s", url);
    ESP_LOGI(TAG, "test server: %s", *url ? url : "(off)");
    return true;
}

static void post_task(void *arg)
{
    char *body = arg;
    const bool test = self_spot_is_test();
    esp_http_client_config_t cfg = {
        .url               = test ? s_test_url : POTA_SPOT_URL,
        .method            = HTTP_METHOD_POST,
        .timeout_ms        = 15000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    ESP_LOGI(TAG, "POST %s %s", cfg.url, body);
    char msg[80];
    int status = 0;
    esp_err_t err = ESP_FAIL;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c) {
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_http_client_set_post_field(c, body, (int)strlen(body));
        err = esp_http_client_perform(c);
        if (err == ESP_OK) status = esp_http_client_get_status_code(c);
        esp_http_client_cleanup(c);
    }
    if (err == ESP_OK && status >= 200 && status < 300) {
        s_last_ok_us = esp_timer_get_time();
        snprintf(msg, sizeof msg, "Spot posted to %s", test ? "the TEST server" : "POTA");
    } else if (err == ESP_OK) {
        snprintf(msg, sizeof msg, "Spot refused: HTTP %d", status);
    } else {
        snprintf(msg, sizeof msg, "Spot not sent: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "%s", msg);
    ui_toast_ms(msg, 4000);
    snprintf(s_result, sizeof s_result, "%s", msg);
    free(body);
    s_busy = false;
    vTaskDelete(NULL);
}

const char *self_spot_post(const char *json)
{
    if (s_busy) return "A spot is being sent";
    if (s_last_ok_us && esp_timer_get_time() - s_last_ok_us < GAP_US)
        return "Spotted less than 30 s ago";
    char *body = strdup(json);
    if (!body) return "Out of memory";
    s_result[0] = '\0';
    s_busy = true;
    if (xTaskCreate(post_task, "self_spot", 8192, body, 3, NULL) != pdPASS) {
        s_busy = false;
        free(body);
        return "Out of memory";
    }
    return NULL;
}
