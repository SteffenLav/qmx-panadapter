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
const char *country_full_name(const char *call)
{
    if (!call || !call[0]) return NULL;
    int dn = 0, gn = 0;
    const char *d = dxcc_lookup_n(call, &dn);
    const char *g = geo_coords_name_for_call_n(call, &gn);
    if (!g || (d && gn <= dn)) return d;
    if (d) {
        /* Same entity, two spellings: "K1ABC" matches geo "K1" (2) over dxcc
         * "K" (1), and without this check every US call would read "United
         * States of America" instead of "USA". Keep dxcc's short name when
         * geo's name IS that name, or its agreed short form is.
         * ⚠ Not country_shorten() to dxcc's length: that cut "Asiatic Russia"
         * to "Russia" and hid Asiatic Russia, a separate entity, again. */
        const char *ks = country_known_short(g);
        if (strcmp(g, d) == 0 || (ks && strcmp(ks, d) == 0)) return d;
    }
    return g;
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
