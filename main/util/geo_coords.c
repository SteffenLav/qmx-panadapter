// Prefix -> DXCC entity, centroid and name. Hand-written code; the TABLE is
// generated into geo_coords_table.inc by tools/gen_geo_coords.py.
//
// ⚠ Until 2026-12-05 the generator wrote this whole file while the lookup
// below was hand-added after it, so re-running the generator silently deleted
// the lookup and the #32 slash rule. Found when 17 missing ITU prefixes (4Z,
// 5Z, 9J ...) had to be added for the issue-25 entity index.
#include "geo_coords.h"
#include "dxcc.h"

#include <string.h>
#include <strings.h>   // strncasecmp
#include <stddef.h>
#include <stdint.h>

#include "geo_coords_table.inc"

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
static const prefix_coord_t *lookup(const char *call)
{
    if (!call || !call[0]) return NULL;
    /* Issue #32: this matched the raw string, so "WE9G/VP2V" landed in the
     * USA and "G0XYZ/W3" in England. Reduce a slashed call to its location
     * part with the SAME rule dxcc_lookup() uses. */
    char loc[16];
    if (strchr(call, '/')) {
        dxcc_location_part(call, loc, sizeof loc);
        if (!loc[0]) return NULL;
        call = loc;
    }
    char c = call[0];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');

    int lo = -1, hi = -1;
    for (int i = 0; i < N_BUCKETS; i++) {
        if (BUCKETS[i].c == c) { lo = BUCKETS[i].lo; hi = BUCKETS[i].hi; break; }
    }
    if (lo < 0) return NULL;

    const prefix_coord_t *best = NULL;
    size_t best_len = 0;
    for (int i = lo; i <= hi; i++) {
        size_t plen = strlen(PREFIX_COORDS[i].prefix);
        if (plen <= best_len) continue;               /* cannot beat what we have */
        if (strncasecmp(call, PREFIX_COORDS[i].prefix, plen) == 0) {
            best = &PREFIX_COORDS[i];
            best_len = plen;
        }
    }
    return best;
}

bool geo_coords_for_call(const char *call, float *lat_out, float *lon_out)
{
    const prefix_coord_t *p = lookup(call);
    if (!p) return false;
    if (lat_out) *lat_out = (float)p->lat_c / 100.0f;
    if (lon_out) *lon_out = (float)p->lon_c / 100.0f;
    return true;
}

const char *geo_coords_iso_for_call(const char *call)
{
    const prefix_coord_t *p = lookup(call);
    return p ? ENTITIES[p->ent].iso3 : NULL;
}

const char *geo_coords_name_for_call(const char *call)
{
    const prefix_coord_t *p = lookup(call);
    return p ? ENTITIES[p->ent].name : NULL;
}

uint16_t geo_coords_dxcc_for_call(const char *call)
{
    const prefix_coord_t *p = lookup(call);
    return p ? ENTITIES[p->ent].dxcc : 0;
}
