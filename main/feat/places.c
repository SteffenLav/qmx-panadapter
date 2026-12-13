#include "places.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "net/spots.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "storage/sd_archive.h"
#include "storage/settings.h"
#include "ui/ui.h"
#include "util/maidenhead.h"

static const char *TAG = "places";

#define REFS_URL   "https://spothole.app/api/v3/refs?bbox=%s"
#define SPOTS_URL  "https://spothole.app/api/v3/spots?max_age=1800&limit=200&activity=%s"
#define OBJ_CAP    8192
#define CACHE_PATH "/sdcard/qmx-panadapter/places.txt"

typedef struct { place_t p[CAT_COUNT][PLACES_PER_CAT]; int n[CAT_COUNT]; } cats_t;

static cats_t           *s_cats;            // shown   (PSRAM)
static air_t            *s_air;             // shown   (PSRAM)
static int               s_air_n;
static int64_t           s_air_at;
static char              s_grid[10];
static SemaphoreHandle_t s_lock;
static volatile bool     s_busy;

bool places_busy(void) { return s_busy; }
int64_t air_fetched_unix(void) { return s_air_at; }

static bool init_once(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_cats) s_cats = heap_caps_calloc(1, sizeof *s_cats, MALLOC_CAP_SPIRAM);
    if (!s_air)  s_air  = heap_caps_calloc(AIR_MAX, sizeof *s_air, MALLOC_CAP_SPIRAM);
    return s_lock && s_cats && s_air;
}

static void cats_add(cats_t *c, const place_t *p)
{
    int k = places_category(p->sig);
    places_insert(c->p[k], &c->n[k], PLACES_PER_CAT, p);
}

// Card only, never SPIFFS: a write there risks qso.adi on a power cut.
static void cache_save(void)
{
    if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) return;
    FILE *f = fopen(CACHE_PATH, "w");
    if (f) {
        fprintf(f, "%s\n", s_grid);
        for (int c = 0; c < CAT_COUNT; c++)
            for (int i = 0; i < s_cats->n[c]; i++) {
                const place_t *p = &s_cats->p[c][i];
                fprintf(f, "%s\t%s\t%.2f\t%.0f\t%s\n", p->sig, p->ref, p->km, p->deg, p->name);
            }
        fclose(f);
    }
    sd_archive_unlock();
}

static void cache_load(void)
{
    if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) return;
    FILE *f = fopen(CACHE_PATH, "r");
    if (f) {
        char line[128];
        if (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = '\0';
            snprintf(s_grid, sizeof s_grid, "%.9s", line);
        }
        while (fgets(line, sizeof line, f)) {
            place_t p = {0};
            if (sscanf(line, "%9[^\t]\t%15[^\t]\t%f\t%f\t%47[^\r\n]",
                       p.sig, p.ref, &p.km, &p.deg, p.name) >= 4)
                cats_add(s_cats, &p);
        }
        fclose(f);
    }
    sd_archive_unlock();
}

int places_get(place_t *out, int max, int cat, char *grid, size_t grid_sz)
{
    if (grid && grid_sz) grid[0] = '\0';
    if (!init_once()) return 0;
    int n = 0, total = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int c = 0; c < CAT_COUNT; c++) total += s_cats->n[c];
    if (!total && !s_busy) cache_load();
    for (int c = 0; c < CAT_COUNT; c++) {
        if (cat >= 0 && c != cat) continue;
        for (int i = 0; i < s_cats->n[c]; i++) places_insert(out, &n, max, &s_cats->p[c][i]);
    }
    if (grid && grid_sz) snprintf(grid, grid_sz, "%s", s_grid);
    xSemaphoreGive(s_lock);
    return n;
}

int air_get(air_t *out, int max, int cat)
{
    if (!init_once()) return 0;
    int n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < s_air_n && n < max; i++)
        if (cat < 0 || places_category(s_air[i].sig) == cat) out[n++] = s_air[i];
    xSemaphoreGive(s_lock);
    return n;
}

static const char *str_of(const cJSON *o, const char *k)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(o, k));
    return s ? s : "";
}

typedef struct {
    bool    air;
    char    grid[10];
    double  lat, lon;
    cats_t *cats;       // being built
    air_t  *spots;      // being built
    int     n;
} job_t;

static void on_place(job_t *j, const cJSON *it)
{
    const cJSON *la = cJSON_GetObjectItem(it, "latitude");
    const cJSON *lo = cJSON_GetObjectItem(it, "longitude");
    if (!cJSON_IsNumber(la) || !cJSON_IsNumber(lo)) return;
    place_t p = {0};
    snprintf(p.sig, sizeof p.sig, "%s", str_of(it, "activity"));
    snprintf(p.ref, sizeof p.ref, "%s", str_of(it, "id"));
    snprintf(p.name, sizeof p.name, "%s", str_of(it, "name"));
    for (char *c = p.name; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
    if (!p.sig[0] || !p.ref[0]) return;
    p.km  = (float)haversine_km(j->lat, j->lon, la->valuedouble, lo->valuedouble);
    p.deg = (float)bearing_deg(j->lat, j->lon, la->valuedouble, lo->valuedouble);
    cats_add(j->cats, &p);
    j->n++;
}

static uint8_t mode_of(const char *m)
{
    if (!m[0]) return SPOT_MODE_OTHER;
    if (!strcmp(m, "CW")) return SPOT_MODE_CW;
    if (!strcmp(m, "SSB") || !strcmp(m, "USB") || !strcmp(m, "LSB") ||
        !strcmp(m, "PHONE") || !strcmp(m, "FM") || !strcmp(m, "AM")) return SPOT_MODE_SSB;
    return SPOT_MODE_DIGI;
}

static void on_spot(job_t *j, const cJSON *it)
{
    const cJSON *f = cJSON_GetObjectItem(it, "freq");
    const cJSON *t = cJSON_GetObjectItem(it, "time");
    const cJSON *ref = cJSON_GetArrayItem(cJSON_GetObjectItem(it, "activity_refs"), 0);
    if (j->n >= AIR_MAX || !cJSON_IsNumber(f) || f->valuedouble <= 0) return;
    air_t a = {0};
    snprintf(a.call, sizeof a.call, "%s", str_of(it, "dx_call"));
    snprintf(a.sig, sizeof a.sig, "%s",
             ref ? str_of(ref, "activity")
                 : str_of(it, "source"));          // no reference: who said it
    snprintf(a.ref, sizeof a.ref, "%s", ref ? str_of(ref, "id") : "");
    a.freq_hz = (uint32_t)(f->valuedouble + 0.5);
    a.mode = mode_of(str_of(it, "mode"));
    a.time = cJSON_IsNumber(t) ? (int64_t)t->valuedouble : 0;
    if (!a.call[0]) return;
    for (int i = 0; i < j->n; i++)                  // the feed is newest first
        if (!strcmp(j->spots[i].call, a.call) && j->spots[i].freq_hz / 1000 == a.freq_hz / 1000)
            return;
    j->spots[j->n++] = a;
}

static void on_object(const char *obj, void *arg)
{
    job_t *j = arg;
    cJSON *it = cJSON_Parse(obj);
    if (!it) return;
    if (j->air) on_spot(j, it); else on_place(j, it);
    cJSON_Delete(it);
}

// Returns the HTTP status, 0 for no answer; *done when a whole list arrived.
static int fetch(const char *url, job_t *j, bool *done)
{
    int status = 0;
    char *obj = heap_caps_malloc(OBJ_CAP, MALLOC_CAP_SPIRAM);
    char *chunk = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    esp_http_client_config_t cfg = {
        .url = url, .timeout_ms = 20000, .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size_tx = 1536,                     // the activity list is long
    };
    esp_http_client_handle_t c = (obj && chunk) ? esp_http_client_init(&cfg) : NULL;
    json_split_t sp;
    json_split_init(&sp, obj, OBJ_CAP, on_object, j);
    if (c && esp_http_client_open(c, 0) == ESP_OK) {
        esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        int r;
        while (status == 200 && (r = esp_http_client_read(c, chunk, 4096)) > 0)
            json_split_feed(&sp, chunk, (size_t)r);
    }
    if (c) esp_http_client_cleanup(c);
    *done = json_split_done(&sp);
    free(obj);
    free(chunk);
    return status;
}

static void places_fetch_task(void *arg)
{
    job_t *j = arg;
    char msg[80] = "Not updated: out of memory";
    char *url = heap_caps_malloc(1024, MALLOC_CAP_SPIRAM);
    char bbox[48], sigs[640];
    bool done = false;
    if (j->air) j->spots = heap_caps_calloc(AIR_MAX, sizeof *j->spots, MALLOC_CAP_SPIRAM);
    else        j->cats  = heap_caps_calloc(1, sizeof *j->cats, MALLOC_CAP_SPIRAM);
    if (url && (j->spots || j->cats)) {
        if (j->air) {
            places_all_sigs(sigs, sizeof sigs);
            snprintf(url, 1024, SPOTS_URL, sigs);
        } else {
            places_bbox(j->lat, j->lon, bbox, sizeof bbox);
            snprintf(url, 1024, REFS_URL, bbox);
        }
        int status = fetch(url, j, &done);
        if (status == 200 && done) {                // keep the old list otherwise
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (j->air) {
                memcpy(s_air, j->spots, (size_t)j->n * sizeof *s_air);
                s_air_n = j->n;
                s_air_at = (int64_t)time(NULL);
            } else {
                *s_cats = *j->cats;
                snprintf(s_grid, sizeof s_grid, "%s", j->grid);
            }
            xSemaphoreGive(s_lock);
            if (!j->air) cache_save();              // only this task changes the list
            snprintf(msg, sizeof msg, j->air ? "%d on the air" : "%d places found", j->n);
        } else if (status && status != 200) {
            snprintf(msg, sizeof msg, "Not updated: HTTP %d", status);
        } else {
            snprintf(msg, sizeof msg, "Not updated: %s", status ? "cut off" : "no answer");
        }
    }
    ESP_LOGI(TAG, "%s", msg);
    ui_toast_ms(msg, 2500);
    free(url);
    free(j->cats);
    free(j->spots);
    free(j);
    s_busy = false;
    vTaskDelete(NULL);
}

static const char *start(job_t *j)
{
    s_busy = true;
    if (xTaskCreate(places_fetch_task, "places", 8192, j, 3, NULL) != pdPASS) {
        s_busy = false;
        free(j);
        return "Out of memory";
    }
    return NULL;
}

const char *places_update(void)
{
    if (!init_once()) return "Out of memory";
    if (s_busy) return "Already updating";
    job_t *j = heap_caps_calloc(1, sizeof *j, MALLOC_CAP_SPIRAM);
    if (!j) return "Out of memory";
    settings_get_my_grid(j->grid, sizeof j->grid);
    if (!maidenhead_to_latlon(j->grid, &j->lat, &j->lon)) {
        free(j);
        return "Set your grid first";
    }
    return start(j);
}

const char *air_update(void)
{
    if (!init_once()) return "Out of memory";
    if (s_busy) return "Already updating";
    job_t *j = heap_caps_calloc(1, sizeof *j, MALLOC_CAP_SPIRAM);
    if (!j) return "Out of memory";
    j->air = true;
    return start(j);
}
