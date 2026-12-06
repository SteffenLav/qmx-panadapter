// Worked / confirmed index per DXCC entity and band - see award_idx.h.
#include "award_idx.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ADIF band enumeration, low to high. The index IS the bit, so never reorder:
// a stored table would read back on the wrong bands.
static const struct { const char *name; double lo, hi; } BANDS[] = {
    {"2190m", 0.1357, 0.1378}, {"630m", 0.472, 0.479}, {"560m", 0.501, 0.504},
    {"160m", 1.8, 2.0},        {"80m", 3.5, 4.0},      {"60m", 5.06, 5.45},
    {"40m", 7.0, 7.3},         {"30m", 10.1, 10.15},   {"20m", 14.0, 14.35},
    {"17m", 18.068, 18.168},   {"15m", 21.0, 21.45},   {"12m", 24.89, 24.99},
    {"10m", 28.0, 29.7},       {"8m", 40.0, 45.0},     {"6m", 50.0, 54.0},
    {"5m", 54.000001, 69.9},   {"4m", 70.0, 71.0},     {"2m", 144.0, 148.0},
    {"1.25m", 222.0, 225.0},   {"70cm", 420.0, 450.0}, {"33cm", 902.0, 928.0},
    {"23cm", 1240.0, 1300.0},
};
#define N_BANDS ((int)(sizeof BANDS / sizeof BANDS[0]))
// A QSO with no band and no frequency still counts for Mixed.
#define BAND_UNKNOWN_BIT 31

int award_band_index(const char *band)
{
    if (!band || !band[0]) return -1;
    for (int i = 0; i < N_BANDS; i++)
        if (!strcasecmp(band, BANDS[i].name)) return i;
    return -1;
}

int award_band_from_mhz(double mhz)
{
    for (int i = 0; i < N_BANDS; i++)
        if (mhz >= BANDS[i].lo && mhz <= BANDS[i].hi) return i;
    return -1;
}

const char *award_band_name(int idx)
{
    return (idx >= 0 && idx < N_BANDS) ? BANDS[idx].name : "?";
}

void award_idx_clear(award_idx_t *ix) { memset(ix, 0, sizeof *ix); }

void award_idx_add(award_idx_t *ix, uint16_t dxcc, int band, bool confirmed)
{
    if (dxcc == 0 || dxcc >= AWARD_DXCC_MAX) return;
    uint32_t bit = 1u << ((band >= 0 && band < N_BANDS) ? band : BAND_UNKNOWN_BIT);
    ix->wkd[dxcc] |= bit;
    if (confirmed) ix->cfm[dxcc] |= bit;
}

static uint32_t band_bit(int band)
{
    return 1u << ((band >= 0 && band < N_BANDS) ? band : BAND_UNKNOWN_BIT);
}

void award_idx_add_sub(award_idx_t *ix, int sub, int band, bool confirmed)
{
    if (sub < 0 || sub >= SUBDIV_MAX) return;
    ix->sub_wkd[sub] |= band_bit(band);
    if (confirmed) ix->sub_cfm[sub] |= band_bit(band);
}

static award_subdiv_fn s_sub_hook;
void award_idx_set_subdiv_hook(award_subdiv_fn fn) { s_sub_hook = fn; }

int award_idx_subdiv_of(uint16_t dxcc, const char *call, const char *state,
                        const char *grid, bool *from_state)
{
    if (from_state) *from_state = false;
    if (subdiv_group_of_dxcc(dxcc) < 0) return -1;
    int s = state && state[0] ? subdiv_index(dxcc, state) : -1;
    if (s >= 0) { if (from_state) *from_state = true; return s; }
    s = subdiv_from_call(dxcc, call);
    if (s < 0 && grid && grid[0]) s = subdiv_from_grid(dxcc, grid);
    if (s < 0 && s_sub_hook && call && call[0]) s = s_sub_hook(dxcc, call);
    return s;
}

void award_idx_merge(award_idx_t *dst, const award_idx_t *src)
{
    for (int i = 0; i < AWARD_DXCC_MAX; i++) {
        dst->wkd[i] |= src->wkd[i];
        dst->cfm[i] |= src->cfm[i];
    }
    for (int i = 0; i < SUBDIV_MAX; i++) {
        dst->sub_wkd[i] |= src->sub_wkd[i];
        dst->sub_cfm[i] |= src->sub_cfm[i];
    }
}

award_state_t award_idx_state(const award_idx_t *ix, uint16_t dxcc, int band)
{
    if (dxcc == 0 || dxcc >= AWARD_DXCC_MAX) return AWARD_UNKNOWN;
    uint32_t m = (band == AWARD_BAND_ANY) ? 0xFFFFFFFFu
               : (band >= 0 && band < N_BANDS) ? (1u << band) : 0;
    if (!m) return AWARD_UNKNOWN;
    if (ix->cfm[dxcc] & m) return AWARD_CONFIRMED;
    if (ix->wkd[dxcc] & m) return AWARD_WORKED;
    return AWARD_NEW;
}

static uint32_t band_mask(int band)
{
    return (band == AWARD_BAND_ANY) ? 0xFFFFFFFFu
         : (band >= 0 && band < N_BANDS) ? (1u << band) : 0;
}

award_state_t award_idx_sub_state(const award_idx_t *ix, int sub, int band)
{
    uint32_t m = band_mask(band);
    if (sub < 0 || sub >= SUBDIV_MAX || !m) return AWARD_UNKNOWN;
    if (ix->sub_cfm[sub] & m) return AWARD_CONFIRMED;
    if (ix->sub_wkd[sub] & m) return AWARD_WORKED;
    return AWARD_NEW;
}

void award_idx_sub_counts(const award_idx_t *ix, int group, int band, int *worked, int *confirmed)
{
    uint32_t m = band_mask(band);
    int w = 0, c = 0;
    for (int i = 0; i < subdiv_count(); i++) {
        if (subdiv_group(i) != group) continue;
        if (ix->sub_wkd[i] & m) w++;
        if (ix->sub_cfm[i] & m) c++;
    }
    if (worked) *worked = w;
    if (confirmed) *confirmed = c;
}

void award_idx_counts(const award_idx_t *ix, int band, int *worked, int *confirmed)
{
    uint32_t m = band_mask(band);
    int w = 0, c = 0;
    for (int i = 1; i < AWARD_DXCC_MAX; i++) {
        if (ix->wkd[i] & m) w++;
        if (ix->cfm[i] & m) c++;
    }
    if (worked) *worked = w;
    if (confirmed) *confirmed = c;
}

// ---- ADIF reader ----------------------------------------------------------
//
// ADIF is <NAME:LEN[:TYPE]>VALUE. The value is LEN bytes and may hold any
// character, '<' included, so the reader must skip by length, never search
// for the next tag. Tag names are case-insensitive: LoTW writes upper case,
// other loggers lower case.

typedef struct {
    char call[24], band[8], dxcc[8], lotw[4], qsl[4], eqsl[4], state[8], grid[12];
    double mhz;
} rec_t;

static void copy_val(char *dst, size_t cap, const char *v, size_t n)
{
    if (n >= cap) n = cap - 1;
    memcpy(dst, v, n);
    dst[n] = '\0';
}

static bool yes(const char *v) { return v[0] == 'Y' || v[0] == 'y' || v[0] == 'V' || v[0] == 'v'; }

static void finish(award_idx_t *ix, const rec_t *r, unsigned cfm_flags,
                   award_dxcc_fn fn, award_parse_stats_t *st)
{
    st->records++;
    uint16_t pfx = (fn && r->call[0]) ? fn(r->call) : 0;
    uint16_t dx = 0;
    if (r->dxcc[0]) {
        dx = (uint16_t)atoi(r->dxcc);
        if (dx) {
            st->dxcc_field++;
            if (pfx && pfx != dx) st->dxcc_disagree++;
        }
    }
    if (!dx && pfx) { dx = pfx; st->dxcc_prefix++; }
    if (!dx) { st->no_entity++; return; }

    int band = award_band_index(r->band);
    if (band < 0 && r->mhz > 0) band = award_band_from_mhz(r->mhz);

    bool cfm = ((cfm_flags & AWARD_CFM_LOTW) && yes(r->lotw)) ||
               ((cfm_flags & AWARD_CFM_QSL)  && yes(r->qsl))  ||
               ((cfm_flags & AWARD_CFM_EQSL) && yes(r->eqsl));
    if (cfm) st->confirmed++;
    award_idx_add(ix, dx, band, cfm);
    st->added++;

    if (subdiv_group_of_dxcc(dx) >= 0) {
        bool from_state = false;
        int sub = award_idx_subdiv_of(dx, r->call, r->state, r->grid, &from_state);
        if (sub < 0) st->sub_unknown++;
        else {
            if (from_state) st->sub_state++; else st->sub_derived++;
            award_idx_add_sub(ix, sub, band, cfm && from_state);
        }
    }
}

int award_idx_parse_part(award_idx_t *ix, const char *text, size_t len,
                         unsigned cfm_flags, award_dxcc_fn dxcc_for_call,
                         award_parse_stats_t *st, size_t *consumed)
{
    int added0 = st->added;
    size_t used = 0;
    rec_t r;
    memset(&r, 0, sizeof r);
    const char *p = text, *end = text + len;

    while (p < end) {
        const char *lt = memchr(p, '<', (size_t)(end - p));
        if (!lt) break;
        const char *gt = memchr(lt, '>', (size_t)(end - lt));
        if (!gt) break;
        // name[:len[:type]]
        char tag[40];
        size_t tn = (size_t)(gt - lt - 1);
        if (tn >= sizeof tag) { p = gt + 1; continue; }
        memcpy(tag, lt + 1, tn);
        tag[tn] = '\0';
        char *c1 = strchr(tag, ':');
        size_t vlen = 0;
        if (c1) { *c1 = '\0'; vlen = (size_t)strtoul(c1 + 1, NULL, 10); }
        const char *v = gt + 1;
        if (vlen > (size_t)(end - v)) vlen = (size_t)(end - v);
        p = v + vlen;

        if (!strcasecmp(tag, "EOH")) { memset(&r, 0, sizeof r); used = (size_t)(p - text); continue; }
        if (!strcasecmp(tag, "EOR")) {
            finish(ix, &r, cfm_flags, dxcc_for_call, st);
            memset(&r, 0, sizeof r);
            used = (size_t)(p - text);
            continue;
        }
        if (!c1) continue;
        if      (!strcasecmp(tag, "CALL"))          copy_val(r.call, sizeof r.call, v, vlen);
        else if (!strcasecmp(tag, "BAND"))          copy_val(r.band, sizeof r.band, v, vlen);
        else if (!strcasecmp(tag, "DXCC"))          copy_val(r.dxcc, sizeof r.dxcc, v, vlen);
        else if (!strcasecmp(tag, "LOTW_QSL_RCVD")) copy_val(r.lotw, sizeof r.lotw, v, vlen);
        else if (!strcasecmp(tag, "QSL_RCVD"))      copy_val(r.qsl,  sizeof r.qsl,  v, vlen);
        else if (!strcasecmp(tag, "EQSL_QSL_RCVD")) copy_val(r.eqsl, sizeof r.eqsl, v, vlen);
        else if (!strcasecmp(tag, "STATE"))         copy_val(r.state, sizeof r.state, v, vlen);
        else if (!strcasecmp(tag, "GRIDSQUARE"))    copy_val(r.grid, sizeof r.grid, v, vlen);
        else if (!strcasecmp(tag, "FREQ")) {
            char f[24];
            copy_val(f, sizeof f, v, vlen);
            r.mhz = atof(f);
        }
    }
    if (consumed) *consumed = used;
    return st->added - added0;
}

int award_idx_parse_adif(award_idx_t *ix, const char *text, size_t len,
                         unsigned cfm_flags, award_dxcc_fn dxcc_for_call,
                         award_parse_stats_t *stats)
{
    award_parse_stats_t st_local;
    award_parse_stats_t *st = stats ? stats : &st_local;
    memset(st, 0, sizeof *st);
    return award_idx_parse_part(ix, text, len, cfm_flags, dxcc_for_call, st, NULL);
}
