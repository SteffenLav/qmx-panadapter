/* F01: see wsjtx_udp.h. One task, stack and queue in PSRAM. The task does no
 * flash access (a PSRAM stack must not). Phantom stations never go out:
 * nothing is queued while the FT8 simulation is on. */
#include "wsjtx_udp.h"
#include "wsjtx_msg.h"
#include "cat.h"
#include "ft8_test.h"
#include "settings.h"
#include "psram_task.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_heap_caps.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "wsjtx_udp";

#define NVS_PART "user_nvs"
#define NVS_NS   "wsjtx"
#define QLEN     64              /* one busy FT8 slot */

typedef struct {
    bool is_qso;
    int snr, df, dt_ms;
    uint32_t ms_of_day;
    char mode[2];
    char text[256];              /* decode text, or the ADIF record */
} item_t;

static QueueHandle_t s_q;
static volatile uint32_t s_ip;   /* network order; 0 = off */
static volatile uint16_t s_port = 2237;

static bool live(void) { return s_q && s_ip && !settings_get_sim_mode_en(); }

void wsjtx_udp_decode(const char *text, int snr_db, int df_hz,
                      int64_t utc_sec, int dt_ms)
{
    ft8_op_mode_t m = ft8_op_mode_get();
    if (!live() || !text || m == FT8_OP_MODE_JS8) return;   /* WSJT-X has no JS8 */
    item_t it = { .snr = snr_db, .df = df_hz, .dt_ms = dt_ms,
                  .ms_of_day = (uint32_t)(utc_sec % 86400) * 1000u };
    strcpy(it.mode, m == FT8_OP_MODE_FT4 ? "+" : "~");
    snprintf(it.text, sizeof it.text, "%s", text);
    xQueueSend(s_q, &it, 0);
}

static void field(char *r, size_t cap, const char *name, const char *v)
{
    if (!v || !v[0]) return;
    size_t n = strlen(r);
    snprintf(r + n, cap - n, "<%s:%u>%s", name, (unsigned)strlen(v), v);
}

void wsjtx_udp_qso(const adif_qso_t *q)
{
    if (!live() || !q || !q->their_call) return;
    item_t it = { .is_qso = true };
    char *r = it.text;
    const size_t cap = sizeof it.text - 6;      /* room for <EOR> */
    char date[16], clock[16], freq[16];
    struct tm tm;
    time_t t = q->qso_time;
    gmtime_r(&t, &tm);
    strftime(date, sizeof date, "%Y%m%d", &tm);
    strftime(clock, sizeof clock, "%H%M%S", &tm);
    snprintf(freq, sizeof freq, "%.6f", q->freq_hz / 1e6);
    const bool mfsk = q->mode && (!strcmp(q->mode, "FT4") || !strcmp(q->mode, "JS8"));

    field(r, cap, "CALL", q->their_call);
    field(r, cap, "GRIDSQUARE", q->their_grid);
    field(r, cap, "MODE", mfsk ? "MFSK" : q->mode);
    field(r, cap, "SUBMODE", mfsk ? q->mode : NULL);
    field(r, cap, "BAND", adif_log_band_for_freq(q->freq_hz));
    field(r, cap, "FREQ", freq);
    field(r, cap, "QSO_DATE", date);
    field(r, cap, "TIME_ON", clock);
    field(r, cap, "RST_SENT", q->rst_sent);
    field(r, cap, "RST_RCVD", q->rst_rcvd);
    field(r, cap, "STATION_CALLSIGN", q->my_call);
    field(r, cap, "MY_GRIDSQUARE", q->my_grid);
    strcat(r, "<EOR>\n");
    xQueueSend(s_q, &it, 0);
}

static void send_to(int sock, const uint8_t *b, size_t n)
{
    if (!n) return;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(s_port),
                             .sin_addr.s_addr = s_ip };
    sendto(sock, b, n, 0, (struct sockaddr *)&a, sizeof a);
}

static void task(void *arg)
{
    static EXT_RAM_BSS_ATTR item_t it;
    static EXT_RAM_BSS_ATTR uint8_t dg[1024];
    int sock = -1;
    int64_t last_status = 0;
    uint32_t last_dial = 0;
    for (;;) {
        bool have = xQueueReceive(s_q, &it, pdMS_TO_TICKS(1000)) == pdTRUE;
        if (!s_ip) continue;
        if (sock < 0 && (sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)) < 0) continue;

        /* Heartbeat and status every 15 s, and at once on a new dial: the
         * receiver takes the band of a decode from the last status. */
        uint32_t dial = cat_get_frequency();
        int64_t now = esp_timer_get_time();
        if (now - last_status >= 15000000 || dial != last_dial) {
            char call[16], grid[8];
            settings_get_my_callsign(call, sizeof call);
            settings_get_my_grid(grid, sizeof grid);
            send_to(sock, dg, wsjtx_msg_heartbeat(dg, sizeof dg, esp_app_get_description()->version));
            send_to(sock, dg, wsjtx_msg_status(dg, sizeof dg, dial,
                    ft8_op_mode_get() == FT8_OP_MODE_FT4 ? "FT4" : "FT8", call, grid));
            last_status = now;
            last_dial = dial;
        }
        if (!have) continue;
        send_to(sock, dg, it.is_qso
                ? wsjtx_msg_logged_adif(dg, sizeof dg, it.text)
                : wsjtx_msg_decode(dg, sizeof dg, it.ms_of_day, it.snr,
                                   it.dt_ms / 1000.0, (uint32_t)it.df, it.mode, it.text));
    }
}

static bool apply(const char *host, int port)
{
    uint32_t ip = 0;
    if (host && host[0]) {
        ip = inet_addr(host);
        if (ip == INADDR_NONE || port < 1 || port > 65535) return false;
        s_port = (uint16_t)port;
    }
    s_ip = ip;
    return true;
}

void wsjtx_udp_get(char *host, size_t host_sz, int *port)
{
    struct in_addr a = { .s_addr = s_ip };
    snprintf(host, host_sz, "%s", s_ip ? inet_ntoa(a) : "");
    *port = s_port;
}

bool wsjtx_udp_set(const char *host, int port)
{
    if (!apply(host, port)) return false;
    nvs_handle_t h;
    if (nvs_open_from_partition(NVS_PART, NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "host", host ? host : "");
        nvs_set_u16(h, "port", s_port);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "%s %s:%d", s_ip ? "sending to" : "off", s_ip ? host : "-", s_port);
    return true;
}

void wsjtx_udp_init(void)
{
    nvs_handle_t h;
    if (nvs_open_from_partition(NVS_PART, NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        char host[16] = "";
        size_t len = sizeof host;
        uint16_t port = 2237;
        nvs_get_u16(h, "port", &port);
        if (nvs_get_str(h, "host", host, &len) == ESP_OK) apply(host, port);
        nvs_close(h);
    }
    /* ⛔ The first ft8_op_mode_get() of a boot loads the whole qmx_settings_t
     * on the CALLER'S stack. The task here was that caller and overflowed
     * 4 KB in a boot loop (bench1, 2026-12-12). Load it from app init. */
    (void)ft8_op_mode_get();
    s_q = xQueueCreateWithCaps(QLEN, sizeof(item_t), MALLOC_CAP_SPIRAM);
    if (!s_q || !psram_task_create(task, "wsjtx_udp", 8192, NULL, 2, tskNO_AFFINITY))
        ESP_LOGE(TAG, "not started");
}
