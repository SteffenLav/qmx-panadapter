// gcc -Wall -I../main/feat places_harness.c ../main/feat/places_core.c
#include <stdio.h>
#include <string.h>
#include "places_core.h"
static int fails;
static int seen; static char last[64];
static void obj(const char *o, void *arg) { (void)arg; seen++; snprintf(last, sizeof last, "%s", o); }
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)
int main(void)
{
    char b[48];
    places_bbox(56.0, 10.0, b, sizeof b);
    CHECK(!strcmp(b, "9.01,55.01,10.99,56.99"));
    CHECK(!strcmp(places_compass(0), "N"));
    CHECK(!strcmp(places_compass(359), "N"));
    CHECK(!strcmp(places_compass(46), "NE"));
    CHECK(!strcmp(places_compass(270), "W"));
    place_t l[3]; int n = 0;
    float km[] = { 9, 3, 7, 1, 20 };
    for (int i = 0; i < 5; i++) { place_t p = {0}; p.km = km[i]; places_insert(l, &n, 3, &p); }
    CHECK(n == 3 && l[0].km == 1 && l[1].km == 3 && l[2].km == 7);
    char f[64];
    places_fold(f, sizeof f, "Abk\xc3\xa6r S\xc3\xb8 \xc4\x8c \xd0\x96!");
    CHECK(!strcmp(f, "Abk\xc3\xa6r S\xc3\xb8 C ?!"));      // kept, unaccented, other script
    places_fold(f, sizeof f, "H\xc3\x83\xc2\xb8llviken \xc3\x83\xe2\x80\xa6s");  // twice
    CHECK(!strcmp(f, "H\xc3\xb8llviken \xc3\x85s"));
    char an[8];
    CHECK(places_area_name("jo65dm", an, sizeof an) && !strcmp(an, "JO65DM"));
    CHECK(places_area_name("JO65", an, sizeof an) && !strcmp(an, "JO65"));
    CHECK(places_area_name("JO65dm55", an, sizeof an) && !strcmp(an, "JO65DM"));   // cut to 6
    CHECK(!places_area_name("JO6", an, sizeof an));                                // too short
    CHECK(!places_area_name("../..", an, sizeof an));                              // no path
    CHECK(!places_area_name("JO65/x", an, sizeof an));
    CHECK(!places_area_name("", an, sizeof an) && !places_area_name(NULL, an, sizeof an));
    CHECK(places_category("POTA") == CAT_POTA);
    CHECK(places_category("WCA") == CAT_WCA);
    CHECK(places_category("WWBOTA") == CAT_WWBOTA);
    CHECK(places_category("BOTA") == CAT_BOTA);       // inside WWBOTA, not it
    CHECK(places_category("LLOTA") == CAT_LLOTA);
    CHECK(places_category("WLOTA") == CAT_OTHER);
    CHECK(places_category("Toilets") == CAT_TOILETS);
    CHECK(places_category("PPOTA") == CAT_PPOTA);
    CHECK(places_category("LOTA") == CAT_OTHER);      // part of a word is no match
    CHECK(places_category("NEWTHING") == CAT_OTHER);
    CHECK(places_category("") == CAT_OTHER);
    const char *j = "[ {\"a\":\"}]\\\"\"}, {\"b\":{\"c\":1}} , {\"long\":\"xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\"}]";
    json_split_t sp; char buf[24];
    json_split_init(&sp, buf, sizeof buf, obj, NULL);
    for (size_t i = 0; j[i]; i++) json_split_feed(&sp, j + i, 1);   // byte by byte
    CHECK(seen == 2 && !strcmp(last, "{\"b\":{\"c\":1}}") && json_split_done(&sp));
    json_split_init(&sp, buf, sizeof buf, obj, NULL);
    json_split_feed(&sp, "[{\"a\":1},{\"a\"", 14);
    CHECK(!json_split_done(&sp));
    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
