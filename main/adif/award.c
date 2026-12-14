// DXCC worked / confirmed state for the FT8 roster - see award.h.
#include "util/country.h"
#include "award.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "adif_log.h"
#include "geo_coords.h"
#include "file_commit.h"
#include "lotw_act.h"

static const char *TAG = "award";

#define REF_PATH "/spiffs/award_ref.bin"
#define REF_TMP  "/spiffs/award_ref.tmp"
#define REF_MAGIC  "AWDREF2"
#define REF_MAGIC1 "AWDREF1"   // before States: DXCC part only

// The file: this header, then one award_idx_t. The band bit order of
// award_idx.c is part of the format (BANDS[] must never be reordered), and so
// is the subdivision table order: table_id says which table wrote it.
typedef struct {
    char     magic[8];
    uint32_t size;          // sizeof(award_idx_t), a guard against a changed AWARD_DXCC_MAX
    uint32_t flags;
    int32_t  records, added, confirmed;
    int64_t  time;
    uint32_t table_id;      // subdiv_table_id() when saved
    int32_t  sub_state;     // records whose STATE gave the subdivision
} ref_hdr_t;
// The AWDREF1 file: the same header without the last two fields, then the
// DXCC part (wkd + cfm) only.
#define REF1_HDR_SIZE offsetof(ref_hdr_t, table_id)
#define REF1_IDX_SIZE (2 * AWARD_DXCC_MAX * sizeof(uint32_t))

// Both tables in PSRAM: 2 x 4.8 KB is not worth internal RAM (see the
// internal RAM audit - nothing here is latency- or DMA-critical).
static award_idx_t      *s_own, *s_ref;
static ref_hdr_t         s_ref_hdr;
static bool              s_ref_loaded;
static bool              s_ref_has_sub;   // the saved table has states from THIS subdiv table
static award_sub_want_fn s_sub_want;
static SemaphoreHandle_t s_mx;

// OWN progress through adif_log's worked table.
static uint32_t s_own_epoch = 0xFFFFFFFFu;   // != any epoch: first tick starts at 0
static int      s_own_done;
static bool     s_own_ready;
static bool     s_tick_busy;
// Measurement: what a full pass costs on the P4. Logged once per pass, so the
// time budget below rests on a number, not on the host's 3.3 us per lookup.
static int64_t  s_pass_us;
static int      s_pass_pairs;

static void lock(void)   { if (s_mx) xSemaphoreTake(s_mx, portMAX_DELAY); }
static void unlock(void) { if (s_mx) xSemaphoreGive(s_mx); }

static bool ref_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    ref_hdr_t h = {0};
    award_idx_clear(s_ref);
    bool ok = false, has_sub = false;
    if (fread(&h, 1, REF1_HDR_SIZE, f) == REF1_HDR_SIZE) {
        if (!memcmp(h.magic, REF_MAGIC, 8) && h.size == sizeof(award_idx_t) &&
            fread(&h.table_id, 1, sizeof h - REF1_HDR_SIZE, f) == sizeof h - REF1_HDR_SIZE &&
            fread(s_ref, 1, sizeof *s_ref, f) == sizeof *s_ref) {
            ok = true;
            has_sub = h.table_id == subdiv_table_id();
            if (!has_sub) {
                // Another subdivision table wrote it: its indexes mean other
                // states. Keep the DXCC part, which does not depend on it.
                memset(s_ref->sub_wkd, 0, sizeof s_ref->sub_wkd);
                memset(s_ref->sub_cfm, 0, sizeof s_ref->sub_cfm);
            }
        } else if (!memcmp(h.magic, REF_MAGIC1, 8) && h.size == REF1_IDX_SIZE &&
                   fread(s_ref->wkd, 1, sizeof s_ref->wkd, f) == sizeof s_ref->wkd &&
                   fread(s_ref->cfm, 1, sizeof s_ref->cfm, f) == sizeof s_ref->cfm) {
            ok = true;   // saved before States existed
            h.table_id = 0;
            h.sub_state = 0;
        }
    }
    fclose(f);
    if (!ok) { award_idx_clear(s_ref); return false; }
    s_ref_hdr = h;
    s_ref_has_sub = has_sub;
    return true;
}

void award_init(void)
{
    if (s_mx) return;
    s_mx  = xSemaphoreCreateMutex();
    s_own = heap_caps_calloc(1, sizeof *s_own, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_ref = heap_caps_calloc(1, sizeof *s_ref, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_own || !s_ref) { ESP_LOGE(TAG, "no PSRAM for the award tables"); return; }
    s_ref_loaded = ref_load(REF_PATH);
    if (s_ref_loaded) {
        remove(REF_TMP);   // a temp file next to a good table is an import that never finished
    } else if (ref_load(REF_TMP)) {
        // A power cut between remove() and rename() in award_import_end():
        // the new table was complete in the temp file. Finish the swap; if
        // the rename fails the temp file stays and is read again next boot.
        s_ref_loaded = true;
        rename(REF_TMP, REF_PATH);
    }
    if (s_ref_loaded)
        ESP_LOGI(TAG, "reference: %d records, %d confirmed QSOs, flags 0x%x, states %s",
                 (int)s_ref_hdr.records, (int)s_ref_hdr.confirmed, (unsigned)s_ref_hdr.flags,
                 s_ref_has_sub ? "yes" : "no (load it again)");
}

int award_band_for_hz(uint32_t hz)
{
    if (!hz) return AWARD_BAND_ANY;
    int b = award_band_from_mhz(hz / 1e6);
    return b < 0 ? AWARD_BAND_ANY : b;
}

bool award_tick(int64_t budget_us)
{
    if (!s_own) return false;
    lock();
    if (s_tick_busy) { bool r = s_own_ready; unlock(); return r; }   // another task is folding
    s_tick_busy = true;
    unlock();

    int64_t t0 = esp_timer_get_time();
    adif_worked_pair_t buf[32];
    bool ready = false;
    for (;;) {
        uint32_t ep;
        int n = adif_log_worked_snapshot(s_own_done, buf, 32, &ep);
        if (ep != s_own_epoch) {
            // Reset or reorder in the log: start again. Clear under the lock
            // so a reader never sees half of two passes.
            lock();
            award_idx_clear(s_own);
            s_own_epoch = ep;
            s_own_done = 0;
            s_own_ready = false;
            unlock();
            s_pass_us = 0;
            s_pass_pairs = 0;
            continue;
        }
        if (n == 0) { ready = true; break; }
        uint16_t dx[32];
        int band[32], sub[32];
        for (int i = 0; i < n; i++) {
            buf[i].call[sizeof buf[i].call - 1] = '\0';
            buf[i].band[sizeof buf[i].band - 1] = '\0';
            buf[i].state[sizeof buf[i].state - 1] = '\0';
            buf[i].grid[sizeof buf[i].grid - 1] = '\0';
            country_note_grid(buf[i].call, buf[i].grid);
            dx[i]   = country_dxcc_for_call(buf[i].call);
            band[i] = award_band_index(buf[i].band);
            // OWN is never confirmed, so where the state came from does not matter.
            sub[i]  = award_idx_subdiv_of(dx[i], buf[i].call, buf[i].state, buf[i].grid, NULL);
        }
        lock();
        if (ep == s_own_epoch) {
            for (int i = 0; i < n; i++) {
                award_idx_add(s_own, dx[i], band[i], false);
                award_idx_add_sub(s_own, sub[i], band[i], false);
            }
            s_own_done += n;
        }
        unlock();
        s_pass_pairs += n;
        if (esp_timer_get_time() - t0 >= budget_us) break;
    }
    int64_t dt = esp_timer_get_time() - t0;
    s_pass_us += dt;

    lock();
    if (ready && !s_own_ready && s_pass_pairs > 0)
        ESP_LOGI(TAG, "own log indexed: %d pairs in %lld us (%lld us/pair)", s_pass_pairs,
                 (long long)s_pass_us, (long long)(s_pass_us / s_pass_pairs));
    s_own_ready = ready;
    s_tick_busy = false;
    unlock();
    return ready;
}

award_state_t award_state_for_call(const char *call, int band, uint16_t *dxcc_out)
{
    if (dxcc_out) *dxcc_out = 0;
    if (!call || !call[0] || !s_own) return AWARD_UNKNOWN;
    award_tick(2000);   // 2 ms: the roster draws ~20 rows; this bounds it at 40 ms per redraw
    uint16_t dx = country_dxcc_for_call(call);
    if (dxcc_out) *dxcc_out = dx;
    if (!dx) return AWARD_UNKNOWN;
    lock();
    award_state_t a = award_idx_state(s_own, dx, band);
    award_state_t b = s_ref_loaded ? award_idx_state(s_ref, dx, band) : AWARD_NEW;
    unlock();
    return a > b ? a : b;   // enum order: UNKNOWN < NEW < WORKED < CONFIRMED
}

roster_tag_t award_roster_tag(const char *call, uint32_t dial_hz, bool band_mode)
{
    // No award_tick() here: this runs once per ROW, and 2 ms x 20 rows was
    // 40 ms of core 0 per redraw. The list calls award_tick() once per redraw.
    if (!call || !call[0] || !s_own) return ROSTER_UNKNOWN;
    // Until OWN has caught up with the log, a worked entity can still read as
    // NEW. Say nothing rather than paint a false "new entity".
    lock();
    bool ready = s_own_ready;
    unlock();
    if (!ready) return ROSTER_UNKNOWN;
    uint16_t dx = country_dxcc_for_call(call);
    if (!dx) return ROSTER_UNKNOWN;
    int band = band_mode ? award_band_for_hz(dial_hz) : AWARD_BAND_ANY;
    lock();
    award_state_t ma = award_idx_state(s_own, dx, AWARD_BAND_ANY);
    award_state_t mb = s_ref_loaded ? award_idx_state(s_ref, dx, AWARD_BAND_ANY) : AWARD_NEW;
    award_state_t m  = ma > mb ? ma : mb;
    award_state_t b  = m;
    if (band != AWARD_BAND_ANY) {
        award_state_t ba = award_idx_state(s_own, dx, band);
        award_state_t bb = s_ref_loaded ? award_idx_state(s_ref, dx, band) : AWARD_NEW;
        b = ba > bb ? ba : bb;
    }
    unlock();
    if (m == AWARD_NEW) return ROSTER_NEW_ENTITY;
    if (b == AWARD_NEW) return ROSTER_NEW_BAND;
    return b == AWARD_CONFIRMED ? ROSTER_CONFIRMED : ROSTER_WORKED;
}

void award_set_sub_want_hook(award_sub_want_fn fn) { s_sub_want = fn; }

// Merged OWN + REF state of one subdivision. Caller holds the lock.
static award_state_t sub_state_locked(int sub, int band)
{
    award_state_t a = award_idx_sub_state(s_own, sub, band);
    award_state_t b = s_ref_loaded && s_ref_has_sub ? award_idx_sub_state(s_ref, sub, band)
                                                    : AWARD_NEW;
    return a > b ? a : b;
}

roster_tag_t award_roster_sub_tag(const char *call, const char *grid, uint32_t dial_hz,
                                  bool band_mode, uint8_t sub_groups, int *sub_out)
{
    if (sub_out) *sub_out = -1;
    if (!call || !call[0] || !s_own || !sub_groups) return ROSTER_UNKNOWN;
    lock();
    bool ready = s_own_ready;
    // A reference loaded WITHOUT states (an AWDREF1 file, or another table)
    // would make every confirmed state read as new. Say nothing until it is
    // loaded again.
    bool ref_ok = !s_ref_loaded || s_ref_has_sub;
    unlock();
    if (!ready || !ref_ok) return ROSTER_UNKNOWN;
    uint16_t dx = country_dxcc_for_call(call);
    int g = dx ? subdiv_group_of_dxcc(dx) : -1;
    if (g < 0 || !(sub_groups & (1u << g))) return ROSTER_UNKNOWN;
    // The decode carries no STATE field: call, grid, then the callbook cache.
    int sub = award_idx_subdiv_of(dx, call, "", grid ? grid : "", NULL);
    if (sub_out) *sub_out = sub;
    if (sub < 0) {
        if (s_sub_want) s_sub_want(dx, call);
        return ROSTER_UNKNOWN;
    }
    int band = band_mode ? award_band_for_hz(dial_hz) : AWARD_BAND_ANY;
    lock();
    award_state_t m = sub_state_locked(sub, AWARD_BAND_ANY);
    award_state_t b = band != AWARD_BAND_ANY ? sub_state_locked(sub, band) : m;
    unlock();
    if (m == AWARD_NEW) return ROSTER_NEW_ENTITY;
    if (b == AWARD_NEW) return ROSTER_NEW_BAND;
    return b == AWARD_CONFIRMED ? ROSTER_CONFIRMED : ROSTER_WORKED;
}

bool award_roster_wanted(roster_tag_t t, uint8_t wanted)
{
    switch (t) {
    case ROSTER_UNKNOWN:
    case ROSTER_NEW_ENTITY:
    case ROSTER_NEW_BAND:  return true;
    case ROSTER_WORKED:    return wanted == 1;
    default:               return false;
    }
}

roster_tag_t award_roster_more_wanted(roster_tag_t a, roster_tag_t b)
{
    if (a == ROSTER_UNKNOWN) return b;
    if (b == ROSTER_UNKNOWN) return a;
    return a < b ? a : b;     // the enum is in order of wantedness
}

const char *award_roster_tag_name(roster_tag_t t)
{
    static const char *const N[] = {"", "new", "band", "wkd", "cfm"};
    return (t >= 0 && t <= ROSTER_CONFIRMED) ? N[t] : "";
}

void award_summary(int band, award_summary_t *out)
{
    memset(out, 0, sizeof *out);
    if (!s_own) return;
    lock();
    out->own_ready = s_own_ready;
    out->own_pairs = s_own_done;
    out->ref_loaded = s_ref_loaded;
    if (s_ref_loaded) {
        out->ref_flags = s_ref_hdr.flags;
        out->ref_records = s_ref_hdr.records;
        out->ref_added = s_ref_hdr.added;
        out->ref_confirmed = s_ref_hdr.confirmed;
        out->ref_time = s_ref_hdr.time;
        award_idx_counts(s_ref, band, &out->ref_worked, &out->ref_confirmed_e);
    }
    // Merged counts without a third table: an entity counts when either has it.
    for (int d = 1; d < AWARD_DXCC_MAX; d++) {
        award_state_t a = award_idx_state(s_own, (uint16_t)d, band);
        award_state_t b = s_ref_loaded ? award_idx_state(s_ref, (uint16_t)d, band) : AWARD_NEW;
        award_state_t s = a > b ? a : b;
        if (s >= AWARD_WORKED) out->worked++;
        if (s == AWARD_CONFIRMED) out->confirmed++;
    }
    out->ref_has_sub = s_ref_loaded && s_ref_has_sub;
    out->ref_sub_state = s_ref_loaded ? s_ref_hdr.sub_state : 0;
    for (int i = 0; i < subdiv_count(); i++) {
        int g = subdiv_group(i);
        award_state_t s = sub_state_locked(i, band);
        if (s >= AWARD_WORKED) out->sub_worked[g]++;
        if (s == AWARD_CONFIRMED) out->sub_confirmed[g]++;
    }
    unlock();
}

// ---- reference import -------------------------------------------------------

#define WIN_SZ (32 * 1024)   // one record is < 1 KB; LoTW's with QSL detail ~600 B

struct award_import {
    unsigned            flags;
    award_idx_t         ix;
    award_parse_stats_t st;
    size_t              have;
    char                win[WIN_SZ];
};

award_import_t *award_import_begin(unsigned cfm_flags)
{
    award_import_t *im = heap_caps_calloc(1, sizeof *im, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (im) im->flags = cfm_flags;
    return im;
}

static void parse_window(award_import_t *im)
{
    size_t used = 0;
    award_idx_parse_part(&im->ix, im->win, im->have, im->flags, country_dxcc_for_call,
                         &im->st, &used);
    memmove(im->win, im->win + used, im->have - used);
    im->have -= used;
}

bool award_import_feed(award_import_t *im, const char *data, size_t n)
{
    while (n) {
        size_t take = WIN_SZ - im->have;
        if (take > n) take = n;
        memcpy(im->win + im->have, data, take);
        im->have += take;
        data += take;
        n -= take;
        if (im->have == WIN_SZ) {
            parse_window(im);
            if (im->have == WIN_SZ) return false;   // 32 KB without <EOR>: not an ADIF log
        }
    }
    return true;
}

void award_import_abort(award_import_t *im) { heap_caps_free(im); }

bool award_import_end(award_import_t *im, award_parse_stats_t *stats, char *err, size_t err_sz)
{
    parse_window(im);   // the tail; an unfinished last record is not counted
    if (stats) *stats = im->st;
    if (im->st.records == 0) {
        snprintf(err, err_sz, "no ADIF records found (<EOR>) - the reference is unchanged");
        award_import_abort(im);
        return false;
    }
    ref_hdr_t h = {0};
    memcpy(h.magic, REF_MAGIC, 8);
    h.size = sizeof(award_idx_t);
    h.flags = im->flags;
    h.records = im->st.records;
    h.added = im->st.added;
    h.confirmed = im->st.confirmed;
    h.table_id = subdiv_table_id();
    h.sub_state = im->st.sub_state;
    time_t now = time(NULL);
    h.time = now > 1700000000 ? (int64_t)now : 0;

    FILE *f = fopen(REF_TMP, "wb");
    bool ok = f && fwrite(&h, 1, sizeof h, f) == sizeof h &&
              fwrite(&im->ix, 1, sizeof im->ix, f) == sizeof im->ix;
    if (f && !file_commit_close(f)) ok = false;
    if (ok) { remove(REF_PATH); ok = rename(REF_TMP, REF_PATH) == 0; }
    if (!ok) {
        remove(REF_TMP);
        snprintf(err, err_sz, "could not save the reference to flash (full?) - it is unchanged");
        award_import_abort(im);
        return false;
    }
    lock();
    memcpy(s_ref, &im->ix, sizeof *s_ref);
    s_ref_hdr = h;
    s_ref_loaded = true;
    s_ref_has_sub = true;
    unlock();
    ESP_LOGI(TAG, "reference imported: %d records, %d added, %d no entity, %d confirmed QSOs, "
                  "%d by DXCC field (%d disagree with prefix); states %d from STATE, %d derived, "
                  "%d unknown", im->st.records, im->st.added,
             im->st.no_entity, im->st.confirmed, im->st.dxcc_field, im->st.dxcc_disagree,
             im->st.sub_state, im->st.sub_derived, im->st.sub_unknown);
    award_import_abort(im);
    return true;
}

void award_ref_clear(void)
{
    lock();
    if (s_ref) award_idx_clear(s_ref);
    s_ref_loaded = false;
    s_ref_has_sub = false;
    memset(&s_ref_hdr, 0, sizeof s_ref_hdr);
    unlock();
    remove(REF_PATH);
}

bool award_roster_shown(const char *call, const char *grid, uint32_t dial_hz,
                        const roster_filter_t *f)
{
    if (!f || !call || !call[0]) return true;
    roster_tag_t tag = ROSTER_UNKNOWN;
    bool tagged = false;
    // LoTW first: it is the cheaper test. A non-user is hidden UNLESS the station
    // is a new entity (or a new band in band mode). That is the DXpedition case
    // (#25, Dan): an operation on a local call that has never uploaded to LoTW.
    // A first QSO with a new entity is worth having even if it confirms by paper
    // or not at all. The exemption is NOT the Wanted setting: with "Not confirmed"
    // that would spare every unconfirmed entity, which is exactly the set the
    // LoTW filter is meant to thin. UNKNOWN (no entity, OWN not caught up) gets
    // no exemption - LoTW alone decides.
    if (f->lotw_only && lotw_act_recent(call) == LOTW_ACT_NO) {
        tag = award_roster_tag(call, dial_hz, f->band_mode);
        tagged = true;
        if (tag != ROSTER_NEW_ENTITY && tag != ROSTER_NEW_BAND) return false;
    }
    if (!f->only_wanted) return true;
    if (!tagged) tag = award_roster_tag(call, dial_hz, f->band_mode);
    if (award_roster_wanted(tag, f->wanted)) return true;
    // A wanted State/province in a worked entity. An unknown subdivision does
    // not show the row: the entity alone has decided it above.
    if (f->sub_groups) {
        roster_tag_t st = award_roster_sub_tag(call, grid, dial_hz, f->band_mode, f->sub_groups, NULL);
        if (st != ROSTER_UNKNOWN && award_roster_wanted(st, f->wanted)) return true;
    }
    // New calls: a station never worked on any band, even in a worked entity.
    return f->new_calls && !adif_log_contains_call(call);
}

bool award_roster_calling(const char *text, bool rr73_as_cq)
{
    if (!text) return false;
    if (strncmp(text, "CQ ", 3) == 0) return true;
    if (!rr73_as_cq) return false;
    // Exactly three words, the last a sign-off.
    const char *s1 = strchr(text, ' ');
    if (!s1) return false;
    const char *s2 = strchr(s1 + 1, ' ');
    if (!s2 || strchr(s2 + 1, ' ')) return false;
    const char *last = s2 + 1;
    return !strcmp(last, "RR73") || !strcmp(last, "RRR") || !strcmp(last, "73");
}
