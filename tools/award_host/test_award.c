/* Host test for main/adif/award_idx.c - issue 25 (roster), slice 1.
 *
 *   gcc -O1 -Wall -I main/adif -I main/util -o build_award.exe \
 *       tools/award_host/test_award.c main/adif/award_idx.c \
 *       main/util/geo_coords.c main/util/dxcc.c
 *
 *   build_award.exe              unit tests, exit 1 on a failure
 *   build_award.exe LOG.adi ...  index real logs, print counts as JSON
 *                                (tools/award_host/ref_award.py checks them)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "award_idx.h"
#include "geo_coords.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); fails++; } } while (0)

static award_idx_t ix;   /* 4.8 KB: not on the stack */

static int parse(const char *s, unsigned flags, award_parse_stats_t *st)
{
    return award_idx_parse_adif(&ix, s, strlen(s), flags, geo_coords_dxcc_for_call, st);
}

static void unit(void)
{
    award_parse_stats_t st;

    /* Tab5's own log: no DXCC, no QSL fields -> entity from the prefix. */
    award_idx_clear(&ix);
    parse("<ADIF_VER:5>3.1.4<EOH>\n"
          "<CALL:5>AD8LV<BAND:3>20m<FREQ:9>14.075000<EOR>\n"
          "<CALL:6>OZ1LAV<BAND:3>40m<EOR>\n", AWARD_CFM_DEFAULT, &st);
    CHECK(st.records == 2 && st.added == 2 && st.dxcc_prefix == 2, "own log: 2 by prefix");
    CHECK(award_idx_state(&ix, 291, 8) == AWARD_WORKED, "USA worked on 20m");
    CHECK(award_idx_state(&ix, 291, 6) == AWARD_NEW, "USA new on 40m");
    CHECK(award_idx_state(&ix, 291, AWARD_BAND_ANY) == AWARD_WORKED, "USA worked mixed");
    CHECK(award_idx_state(&ix, 221, AWARD_BAND_ANY) == AWARD_WORKED, "Denmark worked");
    CHECK(award_idx_state(&ix, 0, AWARD_BAND_ANY) == AWARD_UNKNOWN, "dxcc 0 unknown");

    /* LoTW report style: one field per line, upper case, QSL_RCVD = LoTW. */
    award_idx_clear(&ix);
    parse("ARRL Logbook of the World Status Report\n<PROGRAMID:4>LoTW\n<eoh>\n"
          "<CALL:5>JA1XX\n<BAND:3>15M\n<DXCC:3>339\n<QSL_RCVD:1>Y\n<eor>\n"
          "<call:4>K1AB\n<band:3>20m\n<dxcc:3>291\n<lotw_qsl_rcvd:1>N\n<eor>\n",
          AWARD_CFM_DEFAULT, &st);
    CHECK(st.records == 2 && st.dxcc_field == 2, "lotw: 2 by DXCC field");
    CHECK(award_idx_state(&ix, 339, 10) == AWARD_CONFIRMED, "Japan confirmed 15m (band case)");
    CHECK(award_idx_state(&ix, 291, AWARD_BAND_ANY) == AWARD_WORKED, "USA N = worked only");

    /* A value holding '<' and '>' must be skipped by length. */
    award_idx_clear(&ix);
    parse("<COMMENT:11><CALL:3>XXX<CALL:5>DL1AB<BAND:3>20m<EOR>", AWARD_CFM_DEFAULT, &st);
    CHECK(st.records == 1 && award_idx_state(&ix, 230, 8) == AWARD_WORKED, "'<' inside a value");
    CHECK(award_idx_state(&ix, 0, 8) == AWARD_UNKNOWN, "no XXX entity");

    /* eQSL counts only when asked. V (verified) counts like Y. */
    award_idx_clear(&ix);
    parse("<CALL:4>F1AB<DXCC:3>227<BAND:3>20m<EQSL_QSL_RCVD:1>Y<EOR>"
          "<CALL:4>G1AB<DXCC:3>223<BAND:3>20m<QSL_RCVD:1>V<EOR>", AWARD_CFM_DEFAULT, &st);
    CHECK(award_idx_state(&ix, 227, 8) == AWARD_WORKED, "eQSL ignored by default");
    CHECK(award_idx_state(&ix, 223, 8) == AWARD_CONFIRMED, "QSL V counts");
    award_idx_clear(&ix);
    parse("<CALL:4>F1AB<DXCC:3>227<BAND:3>20m<EQSL_QSL_RCVD:1>Y<EOR>",
          AWARD_CFM_DEFAULT | AWARD_CFM_EQSL, &st);
    CHECK(award_idx_state(&ix, 227, 8) == AWARD_CONFIRMED, "eQSL when asked");

    /* The record's DXCC wins over the prefix, and the disagreement is counted. */
    award_idx_clear(&ix);
    parse("<CALL:6>KH6ABC<DXCC:3>291<BAND:3>20m<EOR>", AWARD_CFM_DEFAULT, &st);
    CHECK(st.dxcc_disagree == 1 && award_idx_state(&ix, 291, 8) == AWARD_WORKED, "DXCC field wins");

    /* No band, no freq: counts for Mixed only. Band from FREQ when BAND is absent. */
    award_idx_clear(&ix);
    parse("<CALL:5>SM1AB<EOR><CALL:5>OH1AB<FREQ:6>7.0740<EOR>", AWARD_CFM_DEFAULT, &st);
    CHECK(award_idx_state(&ix, 284, AWARD_BAND_ANY) == AWARD_WORKED, "no band: mixed");
    CHECK(award_idx_state(&ix, 284, 8) == AWARD_NEW, "no band: not 20m");
    CHECK(award_idx_state(&ix, 224, 6) == AWARD_WORKED, "band from FREQ");

    /* A truncated file: the record without <EOR> is not counted. */
    award_idx_clear(&ix);
    parse("<CALL:5>DL1AB<BAND:3>20m<EOR><CALL:5>DL2AB<BAND:3>4", AWARD_CFM_DEFAULT, &st);
    CHECK(st.records == 1, "truncated tail not counted");

    /* Merge: reference log + own log. */
    award_idx_t own;
    award_idx_clear(&own);
    award_idx_add(&own, 230, 6, false);
    award_idx_clear(&ix);
    award_idx_add(&ix, 230, 8, true);
    award_idx_merge(&ix, &own);
    CHECK(award_idx_state(&ix, 230, 6) == AWARD_WORKED && award_idx_state(&ix, 230, 8) == AWARD_CONFIRMED, "merge");

    /* Pieces: every split point of a small log gives the whole-text result. */
    static const char *t = "<ADIF_VER:5>3.1.4<EOH>\n<CALL:5>DL1AB<BAND:3>20m<EOR>\n"
                           "<CALL:5>JA1XX<BAND:3>15m<DXCC:3>339<QSL_RCVD:1>Y<EOR>\n"
                           "<COMMENT:11><CALL:3>XXX<CALL:5>K1ABC<BAND:3>40m<EOR>\n";
    static award_idx_t whole;
    award_idx_clear(&whole);
    award_idx_parse_adif(&whole, t, strlen(t), AWARD_CFM_DEFAULT, geo_coords_dxcc_for_call, NULL);
    int bad = 0;
    for (size_t cut = 1; cut < strlen(t); cut++) {
        award_parse_stats_t ps = {0};
        size_t used;
        char buf[256];
        award_idx_clear(&ix);
        award_idx_parse_part(&ix, t, cut, AWARD_CFM_DEFAULT, geo_coords_dxcc_for_call, &ps, &used);
        size_t keep = cut - used;
        memcpy(buf, t + used, keep);
        memcpy(buf + keep, t + cut, strlen(t) - cut);
        award_idx_parse_part(&ix, buf, keep + strlen(t) - cut, AWARD_CFM_DEFAULT, geo_coords_dxcc_for_call, &ps, &used);
        if (memcmp(&ix, &whole, sizeof ix) || ps.records != 3) bad++;
    }
    CHECK(bad == 0, "every split point gives the whole-text index");

    printf("unit: %s (%d failure(s))\n", fails ? "FAIL" : "OK", fails);
}

static char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)sz + 1);
    *n = fread(b, 1, (size_t)sz, f);
    b[*n] = 0;
    fclose(f);
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 2) { unit(); return fails ? 1 : 0; }
    if (!strcmp(argv[1], "--prefix")) {   /* stdin calls -> prefix DXCC, one per line */
        char l[64];
        while (fgets(l, sizeof l, stdin)) {
            l[strcspn(l, "\r\n")] = 0;
            printf("%u\n", geo_coords_dxcc_for_call(l));
        }
        return 0;
    }
    unsigned flags = AWARD_CFM_DEFAULT;
    int a = 1;
    size_t chunk = 0;   /* --chunk N: read in N-byte pieces, as the Tab5 does */
    if (!strcmp(argv[a], "--chunk") && a + 2 < argc) { chunk = (size_t)atol(argv[a + 1]); a += 2; }
    if (!strcmp(argv[a], "--eqsl")) { flags |= AWARD_CFM_EQSL; a++; }
    award_idx_clear(&ix);
    award_parse_stats_t tot = {0};
    for (; a < argc; a++) {
        size_t n;
        char *b = slurp(argv[a], &n);
        if (!b) { fprintf(stderr, "cannot read %s\n", argv[a]); return 2; }
        award_parse_stats_t st;
        if (!chunk) {
            award_idx_parse_adif(&ix, b, n, flags, geo_coords_dxcc_for_call, &st);
        } else {
            memset(&st, 0, sizeof st);
            char *win = malloc(2 * chunk);
            size_t have = 0, off = 0;
            for (;;) {
                size_t take = n - off < chunk ? n - off : chunk;
                if (have + take > 2 * chunk) { fprintf(stderr, "record > chunk\n"); return 3; }
                memcpy(win + have, b + off, take);
                off += take;
                have += take;
                size_t used;
                award_idx_parse_part(&ix, win, have, flags, geo_coords_dxcc_for_call, &st, &used);
                memmove(win, win + used, have - used);
                have -= used;
                if (!take) break;
            }
            free(win);
        }
        tot.records += st.records; tot.added += st.added; tot.no_entity += st.no_entity;
        tot.dxcc_field += st.dxcc_field; tot.dxcc_prefix += st.dxcc_prefix;
        tot.dxcc_disagree += st.dxcc_disagree; tot.confirmed += st.confirmed;
        tot.sub_state += st.sub_state; tot.sub_derived += st.sub_derived;
        tot.sub_unknown += st.sub_unknown;
        free(b);
    }
    int w, c;
    award_idx_counts(&ix, AWARD_BAND_ANY, &w, &c);
    printf("{\"subdiv\":{\"from_state\":%d,\"derived\":%d,\"unknown\":%d",
           tot.sub_state, tot.sub_derived, tot.sub_unknown);
    for (int g = 0; g < SUBDIV_GROUPS; g++) {
        int sw, sc;   /* not w/c: they hold the Mixed counts printed next */
        award_idx_sub_counts(&ix, g, AWARD_BAND_ANY, &sw, &sc);
        printf(",\"%s\":[%d,%d,%d]", subdiv_group_name(g), sw, sc, subdiv_group_size(g));
    }
    printf("},");
    printf("\"records\":%d,\"added\":%d,\"no_entity\":%d,\"dxcc_field\":%d,"
           "\"dxcc_prefix\":%d,\"dxcc_disagree\":%d,\"confirmed_qsos\":%d,"
           "\"mixed\":{\"worked\":%d,\"confirmed\":%d},\"bands\":{",
           tot.records, tot.added, tot.no_entity, tot.dxcc_field, tot.dxcc_prefix,
           tot.dxcc_disagree, tot.confirmed, w, c);
    int first = 1;
    for (int b = 0; b < 31; b++) {
        award_idx_counts(&ix, b, &w, &c);
        if (!w) continue;
        printf("%s\"%s\":[%d,%d]", first ? "" : ",", award_band_name(b), w, c);
        first = 0;
    }
    printf("},\"entities\":[");
    first = 1;
    for (int d = 1; d < AWARD_DXCC_MAX; d++) {
        award_state_t s = award_idx_state(&ix, (uint16_t)d, AWARD_BAND_ANY);
        if (s == AWARD_NEW) continue;
        printf("%s[%d,%d]", first ? "" : ",", d, s == AWARD_CONFIRMED);
        first = 0;
    }
    printf("]}\n");
    return 0;
}
