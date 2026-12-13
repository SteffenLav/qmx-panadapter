// F10/F11: see web_pic.h.
#include "web_pic.h"
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "cat/cat.h"
#include "feat/navtex_mode.h"
#include "feat/navtex_msg.h"
#include "feat/sstv_mode.h"
#include "feat/sstv_rx.h"
#include "feat/sstv_tx.h"
#include "feat/wefax_mode.h"
#include "feat/wefax_rx.h"
#include "rtty_rx.h"
#include "ui/pic_gallery.h"
#include "ui/ui.h"

static void le32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static void bmp_head(uint8_t *h, int w, int rows, int bits)
{
    const int stride = (w * bits / 8 + 3) & ~3;
    const uint32_t off = 54 + (bits == 8 ? 1024 : 0);
    memset(h, 0, 54);
    h[0] = 'B'; h[1] = 'M';
    le32(h + 2, off + (uint32_t)stride * rows);
    le32(h + 10, off);
    le32(h + 14, 40);
    le32(h + 18, w);
    le32(h + 22, (uint32_t)-rows);
    h[26] = 1;
    h[28] = (uint8_t)bits;
    le32(h + 34, (uint32_t)stride * rows);
}

static esp_err_t send_file(httpd_req_t *req, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return httpd_resp_send_404(req);
    httpd_resp_set_type(req, "image/bmp");
    char buf[1024];
    size_t n;
    esp_err_t e = ESP_OK;
    while (e == ESP_OK && (n = fread(buf, 1, sizeof buf, f)) > 0) e = httpd_resp_send_chunk(req, buf, n);
    fclose(f);
    return e == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : e;
}

// The SSTV picture being received; the lines not there yet are black.
static esp_err_t live_sstv(httpd_req_t *req)
{
    uint8_t h[54], row[SSTV_W * 3];
    bmp_head(h, SSTV_W, SSTV_H, 24);
    httpd_resp_set_type(req, "image/bmp");
    esp_err_t e = httpd_resp_send_chunk(req, (char *)h, sizeof h);
    for (int y = 0; e == ESP_OK && y < SSTV_H; y++) {
        const uint16_t *p = sstv_rx_row(y);
        for (int x = 0; x < SSTV_W; x++) {
            const unsigned v = p ? p[x] : 0;
            row[3 * x] = (uint8_t)((v & 31) * 255 / 31);
            row[3 * x + 1] = (uint8_t)(((v >> 5) & 63) * 255 / 63);
            row[3 * x + 2] = (uint8_t)((v >> 11) * 255 / 31);
        }
        e = httpd_resp_send_chunk(req, (char *)row, sizeof row);
    }
    return e == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : e;
}

static esp_err_t live_wefax(httpd_req_t *req)
{
    const int rows = wefax_rx_rows() > 0 ? wefax_rx_rows() : 1;
    const int stride = (WEFAX_W + 3) & ~3;
    uint8_t h[54], row[(WEFAX_W + 3) & ~3];
    bmp_head(h, WEFAX_W, rows, 8);
    httpd_resp_set_type(req, "image/bmp");
    esp_err_t e = httpd_resp_send_chunk(req, (char *)h, sizeof h);
    for (int i = 0; e == ESP_OK && i < 256; i += 64) {
        uint8_t pal[256];
        for (int k = 0; k < 64; k++) {
            pal[4 * k] = pal[4 * k + 1] = pal[4 * k + 2] = (uint8_t)(i + k);
            pal[4 * k + 3] = 0;
        }
        e = httpd_resp_send_chunk(req, (char *)pal, sizeof pal);
    }
    for (int y = 0; e == ESP_OK && y < rows; y++) {
        const uint8_t *g = wefax_rx_row(y);
        memset(row, 0, sizeof row);
        if (g) memcpy(row, g, WEFAX_W);
        e = httpd_resp_send_chunk(req, (char *)row, stride);
    }
    return e == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : e;
}

esp_err_t web_pic_get_handler(httpd_req_t *req)
{
    char q[128] = "", kind[8] = "", name[64] = "";
    httpd_req_get_url_query_str(req, q, sizeof q);
    httpd_query_key_value(q, "k", kind, sizeof kind);
    httpd_query_key_value(q, "name", name, sizeof name);
    // The page sends the "/" of "tx/..." as it is; anything else is refused.
    const bool wefax = !strcmp(kind, "wefax");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!name[0]) return wefax ? live_wefax(req) : live_sstv(req);
    char path[96];
    if (!strcmp(name, "card")) {
        // Drawn on demand: callsign and grid, as it would be sent.
        uint8_t *rgb = heap_caps_malloc(SSTV_W * SSTV_H * 3, MALLOC_CAP_SPIRAM);
        if (!rgb || !sstv_tx_compose("card", SSTV_M1, rgb)) { free(rgb); return httpd_resp_send_404(req); }
        uint8_t h[54], row[SSTV_W * 3];
        bmp_head(h, SSTV_W, SSTV_H, 24);
        httpd_resp_set_type(req, "image/bmp");
        esp_err_t e = httpd_resp_send_chunk(req, (char *)h, sizeof h);
        for (int y = 0; e == ESP_OK && y < SSTV_H; y++) {
            for (int x = 0; x < SSTV_W; x++) {
                const uint8_t *p = rgb + 3 * (y * SSTV_W + x);
                row[3 * x] = p[2]; row[3 * x + 1] = p[1]; row[3 * x + 2] = p[0];
            }
            e = httpd_resp_send_chunk(req, (char *)row, sizeof row);
        }
        free(rgb);
        return e == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : e;
    }
    if (!sstv_rx_name_ok(name)) return httpd_resp_send_404(req);   // also covers WEFAX_*.bmp
    if (wefax) snprintf(path, sizeof path, "/sdcard/qmx-panadapter/wefax/%s", name);
    else sstv_rx_path(name, path, sizeof path);
    return send_file(req, path);
}

static esp_err_t reply(httpd_req_t *req, cJSON *r)
{
    char *s = r ? cJSON_PrintUnformatted(r) : NULL;
    cJSON_Delete(r);
    if (!s) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, s);
    cJSON_free(s);
    return e;
}

esp_err_t web_pic_upload_handler(httpd_req_t *req)
{
    const size_t max = 54 + SSTV_W * 3 * SSTV_H, len = req->content_len;
    char name[40] = "";
    uint8_t *b = len > 54 && len <= max ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : NULL;
    size_t got = 0;
    while (b && got < len) {
        const int n = httpd_req_recv(req, (char *)b + got, len - got);
        if (n <= 0) break;
        got += n;
    }
    const bool ok = b && got == len && sstv_rx_store_tx(b, len, name, sizeof name);
    free(b);
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", ok);
    if (ok) cJSON_AddStringToObject(r, "name", name);
    else cJSON_AddStringToObject(r, "error", "not stored (is there a microSD card?)");
    return reply(req, r);
}

static void tune(uint32_t hz)
{
    if (!hz) return;
    ui_note_frequency_jump();
    cat_set_frequency_forced(hz);
    ui_update_frequency(hz);
}

static bool num(const cJSON *root, const char *key, int *v)
{
    const cJSON *j = cJSON_GetObjectItem(root, key);
    if (!cJSON_IsNumber(j)) return false;
    *v = j->valueint;
    return true;
}

static bool yes(const cJSON *root, const char *key)
{
    return cJSON_IsTrue(cJSON_GetObjectItem(root, key));
}

static void add_names(cJSON *r, const char *key, char (*names)[40], int n)
{
    cJSON *a = cJSON_AddArrayToObject(r, key);
    for (int i = 0; i < n; i++) cJSON_AddItemToArray(a, cJSON_CreateString(names[i]));
}

static void sstv(const cJSON *root, cJSON *r)
{
    const cJSON *j = cJSON_GetObjectItem(root, "on");
    if (cJSON_IsBool(j)) sstv_mode_set_enabled(cJSON_IsTrue(j));
    int v;
    if (num(root, "freq", &v) && v >= 0 && v < sstv_nfreqs && sstv_mode_freq_ok(v)) {
        sstv_mode_set_freq(v);
        tune(sstv_freqs[v]);
    }
    if (num(root, "manual", &v) && v >= 0 && v < SSTV_NMODES) sstv_rx_manual(v);
    if (yes(root, "clear")) sstv_rx_new();
    if (yes(root, "save")) {
        char name[40];
        cJSON_AddStringToObject(r, "saved", sstv_rx_save(name, sizeof name) ? name : "");
    }
    const char *list = cJSON_GetStringValue(cJSON_GetObjectItem(root, "list"));
    if (list) {
        char (*names)[40] = heap_caps_malloc(PIC_GALLERY_MAX * 40, MALLOC_CAP_SPIRAM);
        if (names) {
            const int n = !strcmp(list, "send") ? sstv_rx_list_tx(names, PIC_GALLERY_MAX)
                                                : sstv_rx_list(names, PIC_GALLERY_MAX);
            add_names(r, "names", names, n);
            free(names);
        }
    }
    const char *m = sstv_rx_mode(), *h = sstv_rx_hunting();
    cJSON_AddBoolToObject(r, "on", sstv_mode_enabled());
    cJSON_AddBoolToObject(r, "active", sstv_mode_active());
    cJSON_AddStringToObject(r, "mode", m ? m : "");
    cJSON_AddStringToObject(r, "hunting", h ? h : "");
    cJSON_AddNumberToObject(r, "rows", sstv_rx_rows());
    cJSON_AddNumberToObject(r, "gen", sstv_rx_gen());
    cJSON_AddBoolToObject(r, "receiving", sstv_rx_receiving());
    cJSON_AddNumberToObject(r, "level", sstv_rx_level());
    cJSON_AddNumberToObject(r, "sel", sstv_mode_freq());
    cJSON *f = cJSON_AddArrayToObject(r, "freqs");
    for (int i = 0; i < sstv_nfreqs; i++)
        cJSON_AddItemToArray(f, cJSON_CreateNumber(sstv_mode_freq_ok(i) ? sstv_freqs[i] : 0));
    cJSON_AddBoolToObject(r, "keyed", sstv_tx_keyed());
    cJSON_AddNumberToObject(r, "tx_seconds", sstv_tx_seconds());
    cJSON_AddStringToObject(r, "tx_error", sstv_tx_keyed() ? "" : sstv_tx_error());
}

static void wefax(const cJSON *root, cJSON *r)
{
    const cJSON *j = cJSON_GetObjectItem(root, "on");
    if (cJSON_IsBool(j)) wefax_mode_set_enabled(cJSON_IsTrue(j));
    int v;
    if (num(root, "station", &v) && v >= 0 && v < wefax_nstations && v != wefax_mode_station()) {
        wefax_mode_set_station(v);
        tune(wefax_mode_dial_hz());
        wefax_rx_new();
    }
    if (yes(root, "new") || yes(root, "clear")) wefax_rx_new();
    if (num(root, "slant", &v)) wefax_rx_slant(v);
    if (num(root, "shift", &v)) wefax_rx_shift(v);
    if (yes(root, "save")) {
        char name[40];
        cJSON_AddStringToObject(r, "saved", wefax_rx_save(name, sizeof name) ? name : "");
    }
    if (cJSON_GetObjectItem(root, "list")) {
        char (*names)[40] = heap_caps_malloc(PIC_GALLERY_MAX * 40, MALLOC_CAP_SPIRAM);
        if (names) { add_names(r, "names", names, wefax_rx_list(names, PIC_GALLERY_MAX)); free(names); }
    }
    cJSON_AddBoolToObject(r, "on", wefax_mode_enabled());
    cJSON_AddBoolToObject(r, "active", wefax_mode_active());
    cJSON_AddNumberToObject(r, "rows", wefax_rx_rows());
    cJSON_AddNumberToObject(r, "gen", wefax_rx_gen());
    cJSON_AddBoolToObject(r, "receiving", wefax_rx_receiving());
    cJSON_AddNumberToObject(r, "level", wefax_rx_level());
    cJSON_AddNumberToObject(r, "sel", wefax_mode_station());
    cJSON_AddNumberToObject(r, "slant_ppm", wefax_mode_slant());
    cJSON *s = cJSON_AddArrayToObject(r, "stations");
    for (int i = 0; i < wefax_nstations; i++) {
        char t[32];
        snprintf(t, sizeof t, "%s %u.%u kHz", wefax_stations[i].name,
                 (unsigned)(wefax_stations[i].hz / 1000), (unsigned)(wefax_stations[i].hz % 1000 / 100));
        cJSON_AddItemToArray(s, cJSON_CreateString(t));
    }
}

static void navtex(const cJSON *root, cJSON *r)
{
    const cJSON *j = cJSON_GetObjectItem(root, "on");
    if (cJSON_IsBool(j)) navtex_mode_set_enabled(cJSON_IsTrue(j));
    int v;
    // The channel in Hz, as the Tab5's buttons name it.
    if (num(root, "chan", &v) && v > 1000000 && v < 30000000) {
        const uint32_t want = cat_quantise_dial_hz((uint32_t)v - NAVTEX_AUDIO_HZ);
        tune(want);
        navtex_mode_set_dial_hz(want);
    }
    const navtex_log_t *log = rtty_rx_navtex_log();
    if (num(root, "msg", &v)) {
        const navtex_msg_t *m = v < 0 ? navtex_msg_open(log) : navtex_msg_get(log, v);
        cJSON_AddStringToObject(r, "text", m ? m->text : "");
    }
    cJSON_AddBoolToObject(r, "on", navtex_mode_enabled());
    cJSON_AddBoolToObject(r, "active", navtex_mode_active());
    cJSON_AddNumberToObject(r, "dial", navtex_mode_dial_hz() + NAVTEX_AUDIO_HZ);
    cJSON *a = cJSON_AddArrayToObject(r, "msgs");
    for (int i = -1; i < navtex_msg_count(log); i++) {
        const navtex_msg_t *m = i < 0 ? navtex_msg_open(log) : navtex_msg_get(log, i);
        if (!m) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "i", i);
        cJSON_AddStringToObject(o, "id", m->id);
        cJSON_AddStringToObject(o, "subject", navtex_msg_subject(m->id[1]));
        cJSON_AddBoolToObject(o, "complete", m->complete);
        cJSON_AddNumberToObject(o, "len", m->len);
        cJSON_AddItemToArray(a, o);
    }
}

esp_err_t web_pic_cmd(httpd_req_t *req, const char *action, const cJSON *root)
{
    cJSON *r = cJSON_CreateObject();
    if (!r) return httpd_resp_send_500(req);
    cJSON_AddBoolToObject(r, "ok", true);
    if (!strcmp(action, "sstv")) sstv(root, r);
    else if (!strcmp(action, "wefax")) wefax(root, r);
    else navtex(root, r);
    return reply(req, r);
}
