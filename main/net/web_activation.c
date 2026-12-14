#include "web_activation.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "bsp/m5stack_tab5.h"
#include "esp_heap_caps.h"
#include "feat/places.h"
#include "feat/self_spot.h"
#include "feat/self_spot_msg.h"
#include "net/spots.h"
#include "storage/settings.h"
#include "ui/activation_modal.h"
#include "ui/field_list_view.h"

#define ROWS 60                                   // as the Tab5 window

static const char *const k_mode[] = { "", "CW", "SSB", "DIGI" };

static cJSON *reply(const char *error)
{
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", error == NULL);
    if (error) cJSON_AddStringToObject(r, "error", error);
    return r;
}

static int num(const cJSON *root, const char *name, int def)
{
    const cJSON *j = cJSON_GetObjectItem(root, name);
    return cJSON_IsNumber(j) ? (int)j->valuedouble : def;
}

static void add_cats(cJSON *r)
{
    cJSON *a = cJSON_AddArrayToObject(r, "cats");
    for (int i = 0; i < CAT_COUNT; i++) {
        char b[40];
        snprintf(b, sizeof b, "%s%s%s", places_cat_name[i],
                 places_cat_word[i][0] ? " " : "", places_cat_word[i]);
        cJSON_AddItemToArray(a, cJSON_CreateString(b));
    }
}

static cJSON *air_list(const cJSON *root)
{
    int filter = num(root, "filter", 0);
    if (filter < 0 || filter > CAT_COUNT + 1) filter = 0;
    const char *why = NULL;
    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "update"))) {
        spots_request_refresh();                  // the cluster part
        why = air_update();
    } else if (!places_busy() && time(NULL) - (time_t)air_fetched_unix() > 60
               && cJSON_IsTrue(cJSON_GetObjectItem(root, "open"))) {
        why = air_update();
    }
    air_t *a = heap_caps_malloc((AIR_MAX + SPOTS_MAX) * sizeof *a, MALLOC_CAP_SPIRAM);
    if (!a) return reply("out of memory");
    cJSON *r = reply(NULL);
    if (why) cJSON_AddStringToObject(r, "note", why);
    cJSON_AddBoolToObject(r, "busy", places_busy());
    add_cats(r);
    cJSON *rows = cJSON_AddArrayToObject(r, "rows");
    // LVGL lock: the merge's cluster buffer is shared with the Tab5 window.
    int n = 0;
    if (bsp_display_lock(1000)) {
        n = field_list_air_rows(a, filter);
        bsp_display_unlock();
    }
    time_t now = time(NULL);
    for (int i = 0; i < n && i < ROWS; i++) {
        long age = (long)(now - (time_t)a[i].time) / 60;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "hz", a[i].freq_hz);
        cJSON_AddNumberToObject(o, "m", a[i].mode);
        cJSON_AddStringToObject(o, "mode", a[i].mode <= SPOT_MODE_DIGI ? k_mode[a[i].mode] : "");
        cJSON_AddStringToObject(o, "call", a[i].call);
        cJSON_AddStringToObject(o, "sig", a[i].sig);
        cJSON_AddStringToObject(o, "ref", a[i].ref);
        cJSON_AddNumberToObject(o, "age", age < 0 ? 0 : age);
        cJSON_AddItemToArray(rows, o);
    }
    free(a);
    return r;
}

// The programme id set_activation wants for a place's programme name.
static int act_type(const char *sig)
{
    for (int t = 1; t < (int)settings_activation_type_count(); t++) {
        if (t == SETTINGS_ACT_OTHER) continue;
        const char *n = settings_activation_sig_name_for((uint8_t)t);
        if (n && !strcmp(n, sig)) return t;
    }
    return SETTINGS_ACT_OTHER;
}

static cJSON *places_list(const cJSON *root)
{
    int filter = num(root, "filter", 0);
    if (filter < 0 || filter > CAT_COUNT) filter = 0;
    const char *why = NULL;
    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "update"))) why = places_update();
    place_t *p = heap_caps_malloc(ROWS * sizeof *p, MALLOC_CAP_SPIRAM);
    if (!p) return reply("out of memory");
    cJSON *r = reply(NULL);
    if (why) cJSON_AddStringToObject(r, "note", why);
    cJSON_AddBoolToObject(r, "busy", places_busy());
    add_cats(r);
    char grid[10] = "";
    int n = places_get(p, ROWS, filter - 1, grid, sizeof grid);
    cJSON_AddStringToObject(r, "grid", grid);
    cJSON *rows = cJSON_AddArrayToObject(r, "rows");
    for (int i = 0; i < n; i++) {
        char name[sizeof p->name];
        places_fold(name, sizeof name, p[i].name);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "km", (int)(p[i].km + 0.5f));
        cJSON_AddStringToObject(o, "dir", places_compass(p[i].deg));
        cJSON_AddStringToObject(o, "sig", p[i].sig);
        cJSON_AddStringToObject(o, "ref", p[i].ref);
        cJSON_AddStringToObject(o, "name", name);
        cJSON_AddNumberToObject(o, "type", act_type(p[i].sig));
        cJSON_AddItemToArray(rows, o);
    }
    free(p);
    return r;
}

static cJSON *air_tune(const cJSON *root)
{
    const cJSON *hz = cJSON_GetObjectItem(root, "hz");
    const char *call = cJSON_GetStringValue(cJSON_GetObjectItem(root, "call"));
    int m = num(root, "mode", 0);
    if (!cJSON_IsNumber(hz) || hz->valuedouble <= 0 || hz->valuedouble > 60e6
        || m < 0 || m > SPOT_MODE_DIGI)
        return reply("air_tune needs hz, mode and call");
    air_t a = {0};
    a.freq_hz = (uint32_t)hz->valuedouble;
    a.mode = (uint8_t)m;
    snprintf(a.call, sizeof a.call, "%s", call ? call : "");
    if (!bsp_display_lock(1000)) return reply("the Tab5 is busy, try again");
    field_list_tune(&a);
    bsp_display_unlock();
    return reply(NULL);
}

// {"action":"self_spot"}                 what would be posted, posts nothing
// {"action":"self_spot","post":true,"comment":".."}   post it
// {"action":"self_spot","status":true}   how the post ended
static cJSON *self_spot(const cJSON *root)
{
    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "status"))) {
        cJSON *r = reply(NULL);
        cJSON_AddBoolToObject(r, "busy", self_spot_busy());
        cJSON_AddStringToObject(r, "result", self_spot_result());
        return r;
    }
    char call[16], ref[16], mode[16];
    uint32_t hz = 0;
    const char *why = activation_spot_values(call, ref, mode, &hz);
    if (why) return reply(why);
    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "post"))) {
        const char *comment = cJSON_GetStringValue(cJSON_GetObjectItem(root, "comment"));
        char json[400];
        if (!self_spot_json(json, sizeof json, call, ref, hz, mode, comment ? comment : ""))
            return reply("Spot not sent: call, park or frequency missing");
        why = self_spot_post(json);
        return reply(why);
    }
    cJSON *r = reply(NULL);
    cJSON_AddStringToObject(r, "call", call);
    cJSON_AddStringToObject(r, "ref", ref);
    cJSON_AddStringToObject(r, "mode", mode);
    cJSON_AddNumberToObject(r, "hz", hz);
    cJSON_AddBoolToObject(r, "test", self_spot_is_test());
    return r;
}

cJSON *web_activation_cmd(const char *action, const cJSON *root)
{
    if (!action) return NULL;
    if (!strcmp(action, "air_list")) return air_list(root);
    if (!strcmp(action, "places_list")) return places_list(root);
    if (!strcmp(action, "air_tune")) return air_tune(root);
    if (!strcmp(action, "self_spot")) return self_spot(root);
    return NULL;
}
