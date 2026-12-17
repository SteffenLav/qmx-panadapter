// Prefix -> entity name, ISO code and centroid, by longest prefix.
// Contributed by Uwe DL8UG. The TABLES are generated into geo_coords_data.inc
// by tools/gen_geo_coords.py from tools/geo_coords_source.csv; the lookup code
// below is hand-written and is NOT touched by the generator (split 2026-12-06,
// issue #36: the script used to write this whole file, while the lookup had
// been appended by hand, so a re-run would have deleted it).
#include "geo_coords.h"
#include "dxcc.h"

#include <string.h>
#include <strings.h>   // strncasecmp, strcasecmp
#include <stddef.h>
#include <stdint.h>

#include "geo_coords_data.inc"

/* ---- lookup ------------------------------------------------------------
 *
 * LONGEST PREFIX WINS, same rule the hand-written table used: "EA8" (Canary
 * Is.) must beat "EA" (Spain), and with Uwe's 2026-09-18 data the same
 * mechanism now also picks a REGION inside a large country - "3H2A" lands in
 * Harbin rather than at one point for the whole of China.
 *
 * ⚠ The scan is bucketed by first character. At 18,365 rows a linear scan of
 * the whole table would run on every spot drawn, on a list that can hold
 * hundreds - the old table was 4,169 rows and already the shape to worry
 * about. One bucket averages ~500.
 */
/* KG4 is Guantanamo Bay only for a 2-letter suffix (KG4AB). KG4ABC and KG4A
 * are ordinary 4-area US calls, and there are many of them, so the KG4 row
 * must not match those (issue #36: before, dxcc.c answered first and said USA
 * for every KG4, which was wrong the other way). */
static bool kg4_is_guantanamo(const char *call)
{
    return strlen(call) == 5;
}

/* One result, whichever table it came from. */
typedef struct { int16_t lat_c, lon_c; uint16_t ent; } geo_hit_t;

static bool lookup_n(const char *call, size_t *len_out, geo_hit_t *hit)
{
    if (len_out) *len_out = 0;
    if (!call || !call[0]) return false;
    /* Issue #32: this matched the raw string, so "WE9G/VP2V" landed in the
     * USA and "G0XYZ/W3" in England. Reduce a slashed call to its location
     * part with the SAME rule dxcc_lookup() uses. */
    char loc[16];
    if (strchr(call, '/')) {
        dxcc_location_part(call, loc, sizeof loc);
        if (!loc[0]) return false;
        call = loc;
    }
    char c = call[0];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');

    bool found = false;
    size_t best_len = 0;

    int lo = -1, hi = -1;
    for (int i = 0; i < N_BUCKETS; i++) {
        if (BUCKETS[i].c == c) { lo = BUCKETS[i].lo; hi = BUCKETS[i].hi; break; }
    }
    for (int i = lo; lo >= 0 && i <= hi; i++) {
        const prefix_coord_t *r = &PREFIX_COORDS[i];
        /* Inline prefix: zero padded, no NUL when it is 4 characters. */
        size_t plen = r->p[3] ? 4 : r->p[2] ? 3 : r->p[1] ? 2 : 1;
        if (plen <= best_len) continue;               /* cannot beat what we have */
        /* A whole-call row is one station (cty.dat "=KO4V"): as a prefix it
         * sent every KO4V* call to Hawaii. See tools/gen_geo_coords.py. */
        if (r->ent_x & 0x8000) {
            char whole[5] = { r->p[0], r->p[1], r->p[2], r->p[3], 0 };
            if (strcasecmp(call, whole) != 0) continue;
        } else if (strncasecmp(call, r->p, plen) != 0) {
            continue;
        }
        if (plen == 3 && strncasecmp(r->p, "KG4", 3) == 0 && !kg4_is_guantanamo(call))
            continue;
        hit->lat_c = r->lat_c; hit->lon_c = r->lon_c; hit->ent = r->ent_x & 0x7fff;
        best_len = plen;
        found = true;
    }
    /* The 5+ character rows (whole calls, odd prefixes): about 100, scanned all. */
    for (int i = 0; i < N_PREFIX_LONG; i++) {
        const prefix_long_t *r = &PREFIX_LONG[i];
        if (r->prefix[0] != c) continue;
        size_t plen = strlen(r->prefix);
        if (plen <= best_len) continue;
        if (r->ent_x & 0x8000) {
            if (strcasecmp(call, r->prefix) != 0) continue;
        } else if (strncasecmp(call, r->prefix, plen) != 0) {
            continue;
        }
        hit->lat_c = r->lat_c; hit->lon_c = r->lon_c; hit->ent = r->ent_x & 0x7fff;
        best_len = plen;
        found = true;
    }
    if (len_out) *len_out = best_len;
    return found;
}

static bool lookup(const char *call, geo_hit_t *hit)
{
    return lookup_n(call, NULL, hit);
}

bool geo_coords_for_call(const char *call, float *lat_out, float *lon_out)
{
    geo_hit_t h;
    if (!lookup(call, &h)) return false;
    if (lat_out) *lat_out = (float)h.lat_c / 100.0f;
    if (lon_out) *lon_out = (float)h.lon_c / 100.0f;
    return true;
}

const char *geo_coords_iso_for_call(const char *call)
{
    geo_hit_t h;
    return lookup(call, &h) ? ENTITIES[h.ent].iso3 : NULL;
}

const char *geo_coords_name_for_call(const char *call)
{
    return geo_coords_name_for_call_n(call, NULL);
}

const char *geo_coords_name_for_call_n(const char *call, int *match_len)
{
    size_t n = 0;
    geo_hit_t h;
    bool ok = lookup_n(call, &n, &h);
    if (match_len) *match_len = (int)n;
    return ok ? ENTITIES[h.ent].name : NULL;
}

uint16_t geo_coords_dxcc_for_call(const char *call)
{
    geo_hit_t h;
    return lookup(call, &h) ? ENTITIES[h.ent].dxcc : 0;
}
