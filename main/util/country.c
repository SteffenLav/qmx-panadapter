#include "country.h"
#include "country_shorten.h"
#include "dxcc.h"
#include "geo_coords.h"
#include "maidenhead.h"

#include <string.h>

/* THE MORE SPECIFIC TABLE WINS (issue #36, Dan AD8LV). This used to ask dxcc.c
 * first and geo_coords.c only when dxcc.c had no row. dxcc.c has coarse rows
 * ("EC" = Spain) and few island rows, so EC6DX showed "Spain" although it is
 * the Balearic Is., a separate DXCC entity - and a new entity read as an old
 * one. Resolving every geo prefix through both tables gave the same fault for
 * ~70 entities: Asiatic Russia, Kaliningrad, Azores, Madeira, Canary, Crete,
 * Dodecanese, Aland, the VK9/VK0/FT/PY0/CE0 islands and more.
 *
 * Rule: the table whose matched prefix is LONGER wins. On a tie dxcc.c wins,
 * because its names are the short ones the columns were laid out for ("USA",
 * not "United States of America"). Not "geo first": geo's long names would
 * then replace dxcc's short ones on every row, and dxcc.c is still right
 * where it is as specific as geo.
 *
 * geo_coords.c had its own bad rows, which this rule would have exposed:
 * single stations stored as prefixes (KO4V* -> Hawaii) and rotated names
 * (T32 -> Somalia). They are fixed in tools/gen_geo_coords.py. */

/* dxcc.c names that are NOT one DXCC entity but a parent of several. Found on
 * bench1 2026-12-06 after #36: UB3BGF showed "Russia" (dxcc "UB", 2 chars beat
 * geo "U", 1 char) while UB3DSR showed "European Russia" (geo "UB3D", 4) - two
 * names for one entity in the same list. List measured by resolving every geo
 * prefix under each dxcc.c row: only these four cover more than one entity
 * under a name geo does not use. */
static bool dxcc_name_is_parent(const char *d)
{
    static const char *const P[] = { "Russia", "Malaysia", "Kiribati", "Cook Is." };
    for (size_t i = 0; i < sizeof P / sizeof P[0]; i++)
        if (strcmp(d, P[i]) == 0) return true;
    return false;
}

/* A Russian call that geo matched only on its bare "R"/"U" row: that row says
 * European Russia for everything, so it is a guess. The area digit decides only
 * where Uwe's rows agree: all 505 area-0 rows are Asiatic, all area 3-7 rows
 * European. Areas 1, 2, 8, 9 are mixed (R1/RI1F Franz Josef Land, R2F
 * Kaliningrad, R8F/R9X European) - there "Russia" stays, because it is vague
 * but not wrong. Without this, RB0/RB8/RB9 calls read "European Russia".
 * Returns dxcc.c's spelling of the entity, for the reason given at the end of
 * country_full_name(). */
static const char *russia_by_area(const char *call)
{
    for (const char *p = call; *p && *p != '/'; p++) {
        if (*p < '0' || *p > '9') continue;
        if (*p == '0') return "Russia AS";
        if (*p >= '3' && *p <= '7') return "Russia EU";
        return NULL;
    }
    return NULL;
}

/* The calls whose grid says another US-family entity than their prefix. Only
 * the disagreements are kept, so a short ring is enough. Written by the decode
 * and award tasks, read by the UI: a torn entry can only give one redraw the
 * wrong one of three names. */
#define US_MOVED 48
static struct { char call[14]; uint16_t dxcc; } s_moved[US_MOVED];
static int s_moved_next;

static bool us_family(uint16_t d) { return d == 291 || d == 6 || d == 110; }

static int moved_find(const char *call)
{
    for (int i = 0; i < US_MOVED; i++)
        if (s_moved[i].dxcc && strncmp(s_moved[i].call, call, sizeof s_moved[i].call) == 0)
            return i;
    return -1;
}

/* Which of the three the middle of the square lies in, 0 = none of them (a
 * square abroad or "RR73" says nothing). Position, not US state: most squares
 * on a state line have no single state, but all of them are in one of these. */
static uint16_t us_part(const char *grid)
{
    double lat, lon;
    if (!maidenhead_to_latlon(grid, &lat, &lon)) return 0;
    if (lat > 24 && lat < 50 && lon > -125 && lon < -66) return 291;
    if (lat > 51 && lat < 72 && (lon < -129 || lon > 172)) return 6;
    if (lat > 18 && lat < 23 && lon > -161 && lon < -154) return 110;
    return 0;
}

void country_note_grid(const char *call, const char *grid)
{
    if (!call || !call[0] || !grid || strlen(call) >= sizeof s_moved[0].call) return;
    uint16_t pfx = geo_coords_dxcc_for_call(call);
    if (!us_family(pfx)) return;
    uint16_t there = us_part(grid);
    if (!there) return;
    int i = moved_find(call);
    if (there == pfx) { if (i >= 0) s_moved[i].dxcc = 0; return; }
    if (i < 0) { i = s_moved_next; s_moved_next = (s_moved_next + 1) % US_MOVED; }
    s_moved[i].dxcc = 0;
    strcpy(s_moved[i].call, call);
    s_moved[i].dxcc = there;
}

uint16_t country_dxcc_for_call(const char *call)
{
    if (!call) return 0;
    int i = moved_find(call);
    return i >= 0 ? s_moved[i].dxcc : geo_coords_dxcc_for_call(call);
}

const char *country_full_name(const char *call)
{
    if (!call || !call[0]) return NULL;
    int m = moved_find(call);
    if (m >= 0)
        return s_moved[m].dxcc == 6 ? "Alaska" : s_moved[m].dxcc == 110 ? "Hawaii" : "USA";
    int dn = 0, gn = 0;
    const char *d = dxcc_lookup_n(call, &dn);
    const char *g = geo_coords_name_for_call_n(call, &gn);
    if (!g) return d;
    if (d && gn <= dn) {
        /* geo is not more specific. A parent name is still not an entity, but
         * geo's equally short row ("U", "9M") is a guess too: decide by area
         * digit where that is sure, else keep the parent name. */
        if (!dxcc_name_is_parent(d)) return d;
        const char *r = strcmp(d, "Russia") == 0 ? russia_by_area(call) : NULL;
        return r ? r : d;
    }
    /* geo wins. Use dxcc.c's spelling of the same entity where it has one:
     * dxcc.c answers "RA1" with "Russia EU", so geo's "European Russia" for
     * RA6 put two names for one entity in the same web list (bench1,
     * 2026-12-06). The agreed short form is that spelling when dxcc.c uses it
     * ("USA", "Russia EU", "Germany"); where dxcc.c spells it long ("New
     * Zealand", "Isle of Man") the long form stays, or the mismatch just moves.
     * ⚠ Not country_shorten() to dxcc's length: that cut "Asiatic Russia" to
     * "Russia" and hid Asiatic Russia, a separate entity, again. */
    const char *ks = country_known_short(g);
    return (ks && dxcc_has_name(ks)) ? ks : g;
}

const char *country_display(const char *call, int max_chars)
{
    if (!call || !call[0] || max_chars <= 0) return NULL;

    /* ⛔ NO MORE 3-LETTER CODES. This returned dxcc_lookup_alpha3() whenever the
     * name did not fit, on the reasoning that "NLD" is the shorter TRUE answer
     * while "Netherlan" reads as a bug. Both halves of that are right, and the
     * conclusion was still wrong: a column reading "Sweden / Ireland / NLD /
     * Italy" makes the reader switch alphabets mid-column. Operator,
     * 2026-09-19, looking at exactly that: "I hate to see those 3 char
     * countries in the list - for me its apples and pears - please cut them off
     * intelligently". country_shorten() is that "intelligently", and it never
     * produces a bare stump - see its own file.
     *
     * ⚠ The result is a STATIC buffer, so it is valid until the next call. Every
     * caller today prints it immediately, which is why this is acceptable and
     * also why it is written down. */
    static char buf[64];

    const char *full = country_full_name(call);
    if (!full) return NULL;

    if ((int)strlen(full) <= max_chars) return full;
    country_shorten(full, max_chars, buf, sizeof buf);
    return buf[0] ? buf : NULL;
}

bool country_centroid_km(const char *call, double my_lat, double my_lon,
                         double *km_out)
{
    if (!call || !call[0] || !km_out) return false;
    float lat = 0.0f, lon = 0.0f;
    if (!geo_coords_for_call(call, &lat, &lon)) return false;
    *km_out = haversine_km(my_lat, my_lon, (double)lat, (double)lon);
    return true;
}
