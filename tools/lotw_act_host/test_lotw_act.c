/* Host test for main/adif/lotw_act.c - issue 25 (roster), slice 2.
 *
 *   gcc -O1 -Wall -I main/adif -o build_lotw_act.exe \
 *       tools/lotw_act_host/test_lotw_act.c main/adif/lotw_act.c
 *
 *   build_lotw_act.exe                         unit tests, exit 1 on a failure
 *   build_lotw_act.exe FILE.csv YYYYMMDD [CALL ...]
 *       parse the real list in 1460-byte pieces (one TCP segment, so lines
 *       split across pieces), print the stats, then YES/NO per CALL.
 *       tools/lotw_act_host/ref_lotw_act.py prints the same from Python.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lotw_act.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); fails++; } } while (0)

static void unit(void)
{
    CHECK(lotw_act_pack("") == 0, "empty");
    CHECK(lotw_act_pack("ABCDEFGHIJKLM") == 0, "13 chars");
    CHECK(lotw_act_pack("ABCDEFGHIJKL") != 0, "12 chars");
    CHECK(lotw_act_pack("K1") != lotw_act_pack("K10"), "K1 != K10");
    CHECK(lotw_act_pack("oz1lav") == lotw_act_pack("OZ1LAV"), "case");
    CHECK(lotw_act_pack("OZ1-LAV") == 0, "bad char");

    CHECK(lotw_act_days_before(2026, 12, 5, 183) == 20260605, "183 days before 2026-12-05");
    CHECK(lotw_act_days_before(2024, 3, 1, 1) == 20240229, "leap");
    CHECK(lotw_act_days_before(2026, 1, 1, 1) == 20251231, "year");

    lotw_act_parse_t p;
    lotw_act_parse_begin(&p, 20260605, NULL);
    const char *csv =
        "1A0C,2026-07-27,15:21:03\r\n"
        "1A0KM,2014-02-08,15:08:08\n"
        "DL1ABC,2026-06-05,00:00:00\n"     /* on the cutoff: kept */
        "OZ1LAV,2026-06-04,23:59:59\n"     /* one day early: dropped */
        "W1AW/P,2026-11-01,10:00:00\n"
        "VERYLONGCALL123,2026-11-01,10:00:00\n"
        "garbage line\n"
        "1A0C,2026-07-27,15:21:03";        /* duplicate, no final newline */
    /* feed one byte at a time: every line split */
    for (const char *s = csv; *s; s++) lotw_act_parse_feed(&p, s, 1);
    CHECK(lotw_act_parse_end(&p), "end");
    CHECK(p.n == 3, "3 unique kept");
    CHECK(p.too_long == 1, "one too long");
    CHECK(p.bad == 1, "one bad");
    CHECK(lotw_act_list_contains(p.calls, p.n, "1A0C"), "1A0C");
    CHECK(lotw_act_list_contains(p.calls, p.n, "DL1ABC"), "DL1ABC");
    CHECK(!lotw_act_list_contains(p.calls, p.n, "OZ1LAV"), "OZ1LAV too old");
    CHECK(!lotw_act_list_contains(p.calls, p.n, "1A0KM"), "1A0KM too old");
    CHECK(lotw_act_list_contains(p.calls, p.n, "EA8/DL1ABC"), "EA8/DL1ABC -> base");
    CHECK(lotw_act_list_contains(p.calls, p.n, "DL1ABC/P"), "DL1ABC/P -> base");
    CHECK(lotw_act_list_contains(p.calls, p.n, "W1AW/P"), "W1AW/P exact");
    CHECK(!lotw_act_list_contains(p.calls, p.n, "W1AW"), "W1AW alone is not listed");
    CHECK(!lotw_act_list_contains(p.calls, p.n, "<...>"), "hashed call");
    free(p.calls);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        unit();
        printf(fails ? "%d FAILED\n" : "all passed\n", fails);
        return fails ? 1 : 0;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    lotw_act_parse_t p;
    lotw_act_parse_begin(&p, atoi(argv[2]), NULL);
    char buf[1460];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) lotw_act_parse_feed(&p, buf, n);
    fclose(f);
    bool ok = lotw_act_parse_end(&p);
    printf("ok=%d lines=%d kept=%d unique=%zu too_long=%d bad=%d bytes=%zu\n",
           ok, p.lines, p.kept, p.n, p.too_long, p.bad, p.n * sizeof(uint64_t));
    for (int i = 3; i < argc; i++)
        printf("%s %s\n", argv[i], lotw_act_list_contains(p.calls, p.n, argv[i]) ? "YES" : "NO");
    free(p.calls);
    return 0;
}
