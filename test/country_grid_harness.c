/* A US-family call whose grid lies in another of USA / Alaska / Hawaii counts
 * where the grid is (d7695c91, 654dda71).
 * gcc -Imain/util test/country_grid_harness.c main/util/{country,country_shorten,dxcc,geo_coords,maidenhead}.c -lm
 */
#include <stdio.h>
#include <string.h>
#include "country.h"
#include "geo_coords.h"

static int fails;
static void check(const char *call, const char *grid, const char *want, int want_dxcc)
{
    if (grid) country_note_grid(call, grid);
    const char *got = country_full_name(call);
    int d = country_dxcc_for_call(call);
    int ok = got && strcmp(got, want) == 0 && (!want_dxcc || d == want_dxcc);
    if (!ok) fails++;
    printf("%s %-8s %-6s -> %-18s dxcc %-3d (want %s %d)\n", ok ? "ok  " : "FAIL",
           call, grid ? grid : "-", got ? got : "(null)", d, want, want_dxcc);
}

int main(void)
{
    check("WL7E", NULL,   "Alaska", 6);      /* prefix only */
    check("WL7E", "CM98", "USA", 291);       /* the reported case */
    check("WL7E", "RR73", "USA", 291);       /* not a grid: keeps the last answer */
    check("WL7E", "BP51", "Alaska", 6);      /* home again */
    check("KL7AA", "BP51", "Alaska", 6);     /* real Alaska */
    check("KL7BB", "AO51", "Alaska", 6);     /* Aleutians, west of -129 */
    check("KH6XX", "BL11", "Hawaii", 110);   /* real Hawaii */
    check("KH6YY", "DM13", "USA", 291);      /* Hawaii call in California */
    check("N4OPI", "EL98", "USA", 291);
    check("K1ABC", "BL11", "Hawaii", 110);   /* mainland call in Hawaii */
    check("W1XYZ", "BP51", "Alaska", 6);     /* mainland call in Alaska */
    check("N6ZZ", "JO65", "USA", 291);       /* square abroad says nothing */
    check("OZ1LAV", "CM98", "Denmark", 221); /* not US-family: grid ignored */
    check("VE7AAA", "CN89", "Canada", 1);
    printf("%d failures\n", fails);
    return fails != 0;
}
