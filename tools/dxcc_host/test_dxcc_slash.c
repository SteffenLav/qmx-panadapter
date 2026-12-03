/* Host test for issue #32: which half of a slashed callsign is the location.
 *   gcc -I main/util -o build_dxcc.exe tools/dxcc_host/test_dxcc_slash.c \
 *       main/util/dxcc.c main/util/geo_coords.c
 * Checks dxcc_lookup() (country name) and geo_coords (map / CQ DX) agree. */
#include <stdio.h>
#include <string.h>
#include "dxcc.h"
#include "geo_coords.h"

typedef struct { const char *call, *name, *iso; } tc_t;
static const tc_t T[] = {
    /* the issue's table */
    { "VP2V/WE9G", "Br. Virgin Is.", "VGB" },
    { "WE9G/VP2V", "Br. Virgin Is.", "VGB" },
    { "K6VHF/HR9", "Honduras",       "HND" },
    { "G0XYZ/W3",  "USA",            "USA" },
    { "W3/G0XYZ",  "USA",            "USA" },
    { "AD8LV/P",   "USA",            "USA" },
    { "AD8LV/4",   "USA",            "USA" },
    /* position decides whether M is a place or "mobile" */
    { "M/OZ1LAV",  "England",        NULL  },
    { "OZ1LAV/M",  "Denmark",        "DNK" },
    { "F/G3XYZ",   "France",         "FRA" },
    { "G3XYZ/F",   "France",         "FRA" },
    { "VP2V/WE9G/P","Br. Virgin Is.","VGB" },
    { "vp2v/we9g", "Br. Virgin Is.", "VGB" },
    { "KP2/W1AW",  "US Virgin Is.",  NULL  },
    { "OZ1LAV",    "Denmark",        "DNK" },
    { "OZ1LAV/QRP","Denmark",        "DNK" },
    { "AD8LV/MM",  "USA",            "USA" },
    { "F4DXP/RMT", "France",         "FRA" },  /* seen on air; R is Russia */
};

int main(void)
{
    int fail = 0, n = (int)(sizeof T / sizeof T[0]);
    for (int i = 0; i < n; i++) {
        const char *got = dxcc_lookup(T[i].call);
        const char *iso = geo_coords_iso_for_call(T[i].call);
        bool ok = got && strcmp(got, T[i].name) == 0;
        bool ok_iso = !T[i].iso || (iso && strcmp(iso, T[i].iso) == 0);
        printf("%-4s %-12s name=%-16s iso=%s\n", (ok && ok_iso) ? "ok" : "FAIL",
               T[i].call, got ? got : "(null)", iso ? iso : "(null)");
        if (!ok || !ok_iso) fail++;
    }
    printf("%d/%d passed\n", n - fail, n);
    return fail ? 1 : 0;
}
