#include "places.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <ctype.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "net/spots.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "storage/sd_archive.h"
#include "storage/settings.h"
#include "ui/ui.h"
#include "util/psram_task.h"
#include "util/maidenhead.h"

static const char *TAG = "places";

// Internal RAM at the points where the card is used. The card driver needs
// DMA-capable internal memory (a 64 B aligned block); "free" alone hid that
// on 2026-12-18. int = all internal free, blk = its largest block, dma = the
// DMA-capable part, dblk = its largest block. All in bytes.
void places_ram_log(const char *what);
static void ram_log(const char *what) { places_ram_log(what); }
void places_ram_log(const char *what)
{
    ESP_LOGI(TAG, "ram %s: int %u blk %u dma %u dblk %u", what,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
}

#define REFS_URL   "https://spothole.app/api/v3/refs?bbox=%s"
#define SPOTS_URL  "https://spothole.app/api/v3/spots?max_age=1800&limit=200&activity=%s"
#define OBJ_CAP    8192
#define CACHE_PATH "/sdcard/qmx-panadapter/places.txt"      // the list on show (older firmware wrote only this)
#define AREA_DIR   "/sdcard/qmx-panadapter/places"           // F12: one file per grid, loaded in advance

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

// F12: a list is kept per grid square so an area can be fetched at home and
// read in the field with no internet. The file name is the grid, upper case,
// at most 6 characters. km and bearing in it are measured from the centre of
// that grid, which is the point the list was fetched around.
static bool area_path(const char *grid, char *out, size_t sz)
{
    char g[8];
    if (!places_area_name(grid, g, sizeof g)) return false;
    snprintf(out, sz, "%s/%s.txt", AREA_DIR, g);
    return true;
}

// Card only, never SPIFFS: a write there risks qso.adi on a power cut.
static bool write_file(const char *path, const char *grid, const cats_t *c)
{
    FILE *f = fopen(path, "w");
    if (!f) { ESP_LOGW(TAG, "fopen %s failed, errno %d", path, errno); return false; }
    fprintf(f, "%s\n", grid);
    for (int k = 0; k < CAT_COUNT; k++)
        for (int i = 0; i < c->n[k]; i++) {
            const place_t *p = &c->p[k][i];
            fprintf(f, "%s\t%s\t%.2f\t%.0f\t%s\n", p->sig, p->ref, p->km, p->deg, p->name);
        }
    bool bad = ferror(f) != 0;
    int errn = errno;
    if (fclose(f) != 0 || bad) { ESP_LOGW(TAG, "write %s failed, errno %d", path, bad ? errn : errno); return false; }
    return true;
}

static bool cache_save_try(const char *grid, const cats_t *c, bool shown, const char *ap);

// True only when every file asked for was written whole. 2026-12-18: with
// internal RAM at 11-26 KB the card driver failed (sdmmc 0x101 = no memory) and
// the old code, which checked nothing, reported "stored" for a file that was
// not on the card. So each file is retried, and the caller learns the result.
// The write runs above audio (3), FFT (4) and CAT (4-5): operator's rule
// 2026-12-18, a list write is short and must not wait behind them. 20 KB took
// 3.8 s at priority 3. Below the tcpip task (18). Restored on every exit.
#define SAVE_PRIO 7
static bool cache_save(const char *grid, const cats_t *c, bool shown)
{
    char ap[64];
    if (!area_path(grid, ap, sizeof ap)) return false;
    UBaseType_t old_prio = uxTaskPriorityGet(NULL);
    int64_t t0 = esp_timer_get_time();
    bool raise = old_prio < SAVE_PRIO;      // never lower a caller that is already higher
    if (raise) vTaskPrioritySet(NULL, SAVE_PRIO);
    bool ok = cache_save_try(grid, c, shown, ap);
    if (raise) vTaskPrioritySet(NULL, old_prio);
    ESP_LOGI(TAG, "save %s in %d ms (prio %u -> %d -> %u)", ok ? "ok" : "FAILED",
             (int)((esp_timer_get_time() - t0) / 1000), (unsigned)old_prio, SAVE_PRIO, (unsigned)old_prio);
    return ok;
}

static bool cache_save_try(const char *grid, const cats_t *c, bool shown, const char *ap)
{
    // 2026-12-18: the card driver needs a 64 B aligned DMA block. With the
    // Places list open, DMA RAM fell to 379 B (largest block 152 B) and five
    // tries in 2 s all failed. Wait up to 5 s for a block before trying.
    for (int w = 0; w < 10 && heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) < 512; w++) {
        if (w == 0) ram_log("save waits for DMA RAM");
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    for (int tries = 0; tries < 5; tries++) {
        if (tries) vTaskDelay(pdMS_TO_TICKS(400));
        ram_log(tries ? "save retry" : "save start");
        if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) continue;
        mkdir("/sdcard/qmx-panadapter", 0775);
        mkdir(AREA_DIR, 0775);
        bool ok = write_file(ap, grid, c);
        if (ok && shown) ok = write_file(CACHE_PATH, grid, c);
        sd_archive_unlock();
        ram_log(ok ? "save ok" : "save failed");
        if (ok) return true;
    }
    return false;
}

// Fill c from one file; its grid goes to grid_out. False when it is not there.
static bool read_file(const char *path, cats_t *c, char *grid_out, size_t gsz)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[160];
    if (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        snprintf(grid_out, gsz, "%.9s", line);
    }
    memset(c, 0, sizeof *c);
    while (fgets(line, sizeof line, f)) {
        place_t p = {0};
        if (sscanf(line, "%9[^\t]\t%15[^\t]\t%f\t%f\t%71[^\r\n]",
                   p.sig, p.ref, &p.km, &p.deg, p.name) >= 4)
            cats_add(c, &p);
    }
    fclose(f);
    return true;
}

static void cache_load(void)
{
    if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) return;
    read_file(CACHE_PATH, s_cats, s_grid, sizeof s_grid);
    sd_archive_unlock();
}

// The operator moved (grid changed by hand or by GPS): show the list that was
// loaded in advance for the new grid, if the card has one. Called with s_lock.
static void follow_my_grid(void)
{
    char mine[10];
    settings_get_my_grid(mine, sizeof mine);
    size_t l = strlen(s_grid) < 6 ? strlen(s_grid) : 6;       // a stored 4-character square covers all of it
    if (strlen(mine) < 4 || (l >= 4 && !strncasecmp(mine, s_grid, l))) return;
    if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) return;
    char path[64];
    char try4[5];
    snprintf(try4, sizeof try4, "%.4s", mine);
    // exact grid first, then its 4-character square
    for (int pass = 0; pass < 2; pass++) {
        if (!area_path(pass ? try4 : mine, path, sizeof path)) continue;
        cats_t *tmp = heap_caps_calloc(1, sizeof *tmp, MALLOC_CAP_SPIRAM);
        if (tmp && read_file(path, tmp, s_grid, sizeof s_grid)) {
            *s_cats = *tmp;
            free(tmp);
            break;
        }
        free(tmp);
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
    if (!s_busy) follow_my_grid();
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
    bool    area;       // F12: fetched for another grid, stored on the card only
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
    places_fold(p.name, sizeof p.name, str_of(it, "name"));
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
        // Time the network read and the parse apart: 2026-12-18 a 493 KB answer
        // took 225 s here and 0.2 s from the PC.
        int64_t t_read = 0, t_feed = 0, t0 = esp_timer_get_time();
        size_t bytes = 0;
        int reads = 0;
        for (;;) {
            int64_t a = esp_timer_get_time();
            r = status == 200 ? esp_http_client_read(c, chunk, 4096) : 0;
            int64_t b = esp_timer_get_time();
            t_read += b - a;
            if (r <= 0) break;
            json_split_feed(&sp, chunk, (size_t)r);
            t_feed += esp_timer_get_time() - b;
            bytes += (size_t)r;
            reads++;
        }
        if (status == 200)
            ESP_LOGI(TAG, "fetch: %u B in %d reads, total %d ms = read %d ms + parse %d ms, last read %d",
                     (unsigned)bytes, reads, (int)((esp_timer_get_time() - t0) / 1000),
                     (int)(t_read / 1000), (int)(t_feed / 1000), r);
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
    ram_log("fetch start");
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
        ram_log("fetch end");
        if (status == 200 && done) {                // keep the old list otherwise
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (j->air) {
                memcpy(s_air, j->spots, (size_t)j->n * sizeof *s_air);
                s_air_n = j->n;
                s_air_at = (int64_t)time(NULL);
            } else {
                if (!j->area) {
                    *s_cats = *j->cats;
                    snprintf(s_grid, sizeof s_grid, "%s", j->grid);
                }
            }
            xSemaphoreGive(s_lock);
            bool saved = true;
            if (!j->air) saved = cache_save(j->grid, j->cats, !j->area);   // only this task changes the list
            if (saved) snprintf(msg, sizeof msg, j->air ? "%d on the air" : j->area ? "%d places stored" : "%d places found", j->n);
            else snprintf(msg, sizeof msg, "Not saved to the SD card (%d places found)", j->n);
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
    psram_task_park();          // never vTaskDelete: it would leak the stack and TCB
}

static const char *start(job_t *j)
{
    s_busy = true;
    // The stack lives in PSRAM. 2026-12-18: as an internal 8 KB stack it took
    // the DMA-capable pool (about 9 KB in all) down to 335 B for the whole fetch,
    // and the card driver, which needs a 64 B DMA block, could not write.
    psram_task_reap();          // the previous fetch's parked task, if any
    if (!psram_task_create_reapable(places_fetch_task, "places", 8192, j, 3, tskNO_AFFINITY)) {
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

// F12: fetch the places around any grid and keep them on the card, so the list
// is there when the radio is somewhere with no internet. The list on show does
// not change; it follows the operator's grid (follow_my_grid).
const char *places_preload(const char *grid)
{
    if (!init_once()) return "Out of memory";
    if (s_busy) return "Already updating";
    char path[64];
    if (!grid || !area_path(grid, path, sizeof path)) return "Grid must be 4 or 6 characters";
    if (!sd_archive_is_mounted()) return "No SD card";
    job_t *j = heap_caps_calloc(1, sizeof *j, MALLOC_CAP_SPIRAM);
    if (!j) return "Out of memory";
    snprintf(j->grid, sizeof j->grid, "%.6s", grid);
    for (char *c = j->grid; *c; c++) *c = (char)toupper((unsigned char)*c);
    if (!maidenhead_to_latlon(j->grid, &j->lat, &j->lon)) {
        free(j);
        return "Not a grid locator";
    }
    j->area = true;
    return start(j);
}

// Names of the grids stored on the card, comma separated, for the web UI.
void places_areas(char *out, size_t sz)
{
    out[0] = '\0';
    // A card read can fail for lack of internal RAM (sdmmc 0x101); read again
    // before the list is called empty.
    for (int tries = 0; tries < 3 && !out[0]; tries++) {
        if (tries) { ram_log("list retry"); vTaskDelay(pdMS_TO_TICKS(100)); }
        if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) continue;
        DIR *d = opendir(AREA_DIR);
        if (d) {
            struct dirent *e;
            size_t n = 0;
            while ((e = readdir(d)) && n + 10 < sz) {
                char *dot = strrchr(e->d_name, '.');
                if (!dot || strcmp(dot, ".txt") || dot - e->d_name > 6) continue;
                n += (size_t)snprintf(out + n, sz - n, "%s%.*s", n ? "," : "", (int)(dot - e->d_name), e->d_name);
            }
            closedir(d);
        }
        sd_archive_unlock();
    }
    // 2026-12-18: the dialog showed 2 of 3 stored grids right after a save and
    // 3 later; this line shows what each read returned and the RAM at that time.
    ESP_LOGI(TAG, "list read: '%s'", out);
    ram_log("list read");
}

// F12: remove the list stored for one grid from the SD card. Only that file;
// the list on show stays until the grid changes. Same name rule as the fetch,
// so "jo65" and "JO65" are the same file.
const char *places_remove(const char *grid)
{
    if (!init_once()) return "Out of memory";
    if (s_busy) return "Already updating";
    char path[64];
    if (!grid || !area_path(grid, path, sizeof path)) return "Grid must be 4 or 6 characters";
    // The operator's own grid always stays on the SD card: it is the way back
    // after Make mine on another grid (operator, 2026-12-18).
    char mine[12] = "", mname[8], name[8];
    settings_get_my_grid(mine, sizeof mine);
    if (places_area_name(grid, name, sizeof name) && places_area_name(mine, mname, sizeof mname) && !strcasecmp(name, mname))
        return "That is your own grid. It stays on the SD card";
    if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) return "No SD card";
    int rc = unlink(path);
    int err = errno;
    sd_archive_unlock();
    if (rc != 0) return err == ENOENT ? "Not stored on the SD card" : "Could not delete the file";
    return NULL;
}

// F12: make a stored grid the operator's own grid. The list on show then
// follows it (follow_my_grid). Only a grid that is stored on the SD card.
const char *places_use(const char *grid)
{
    if (!init_once()) return "Out of memory";
    char path[64], name[8];
    if (!grid || !area_path(grid, path, sizeof path) || !places_area_name(grid, name, sizeof name))
        return "Grid must be 4 or 6 characters";
    if (!sd_archive_is_mounted() || !sd_archive_lock(2000)) return "No SD card";
    struct stat st;
    bool there = (stat(path, &st) == 0);
    sd_archive_unlock();
    if (!there) return "Not stored on the SD card";
    // Keep the way back: store the grid being left, if its list is on show and
    // has no file yet (a list fetched before the SD card kept one per grid).
    char old[12] = "", oldp[64];
    settings_get_my_grid(old, sizeof old);
    if (!s_busy && old[0] && area_path(old, oldp, sizeof oldp) && strcasecmp(old, name)) {
        struct stat so;
        bool have = false;
        if (sd_archive_lock(2000)) { have = (stat(oldp, &so) == 0); sd_archive_unlock(); }
        if (!have && s_grid[0] && !strncasecmp(s_grid, old, strlen(old) < strlen(s_grid) ? strlen(old) : strlen(s_grid)))
            cache_save(old, s_cats, false);
    }
    settings_set_my_grid(name);
    return NULL;
}
