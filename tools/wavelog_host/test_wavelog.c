/* Host test for main/adif/wavelog_parse.c - issue 25 (roster), Wavelog pull.
 *
 *   gcc -O1 -Wall -I main/adif -o build_wavelog.exe \
 *       tools/wavelog_host/test_wavelog.c main/adif/wavelog_parse.c main/adif/award_idx.c  *       main/adif/subdiv.c
 *
 *   build_wavelog.exe              unit tests, exit 1 on a failure
 *   build_wavelog.exe REPLY.json   parse a saved reply (curl -d ... > REPLY.json)
 *                                  in 1460-byte pieces, print stats and counts
 *   build_wavelog.exe REPLY.json OUT.adi   also write the ADIF text produced
 *
 * Every case is fed in 1-, 7- and 1460-byte pieces, so a token split across
 * two network reads is exercised at every position.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wavelog_parse.h"
#include "award_idx.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); fails++; } } while (0)

typedef struct { char *buf; size_t len, cap; } acc_t;
static void sink(void *ctx, const char *t, size_t n)
{
    acc_t *a = ctx;
    if (a->len + n + 1 > a->cap) {
        a->cap = (a->len + n + 1) * 2;
        a->buf = realloc(a->buf, a->cap);
    }
    memcpy(a->buf + a->len, t, n);
    a->len += n;
    a->buf[a->len] = 0;
}

static bool run(const char *json, size_t piece, wavelog_parse_t *p, acc_t *a)
{
    a->len = 0;
    if (a->buf) a->buf[0] = 0;
    wavelog_parse_begin(p, sink, a);
    size_t n = strlen(json);
    for (size_t i = 0; i < n; i += piece)
        wavelog_parse_feed(p, json + i, (n - i) < piece ? (n - i) : piece);
    return wavelog_parse_end(p);
}

static const size_t PIECES[] = {1, 7, 1460};

static void unit(void)
{
    acc_t a = {0};
    wavelog_parse_t p;

    /* JSON shape, as newer Wavelog sends it with "fields". null and numbers. */
    const char *js =
        "{\"status\":\"successful\",\"message\":\"Export successful\",\"lastfetchedid\":9123,"
        "\"exported_records\":3,\"qsos\":["
        "{\"DXCC\":\"291\",\"BAND\":\"20m\",\"LOTW_QSL_RCVD\":\"Y\",\"QSL_RCVD\":\"N\"},"
        "{\"DXCC\":\"223\",\"BAND\":\"40m\",\"LOTW_QSL_RCVD\":null,\"QSL_RCVD\":\"Y\"},"
        "{ \"DXCC\" : 230 , \"BAND\" : \"20m\" , \"LOTW_QSL_RCVD\" : \"\" }"
        "]}";
    for (int k = 0; k < 3; k++) {
        bool ok = run(js, PIECES[k], &p, &a);
        CHECK(ok, "json shape complete");
        CHECK(!strcmp(p.status, "successful"), "status");
        CHECK(!strcmp(p.reason, "Export successful"), "message kept");
        CHECK(p.rows == 3 && p.saw_qsos && !p.saw_adif, "3 rows");
        CHECK(a.buf && !strcmp(a.buf,
              "<DXCC:3>291<BAND:3>20m<LOTW_QSL_RCVD:1>Y<QSL_RCVD:1>N<EOR>\n"
              "<DXCC:3>223<BAND:3>40m<QSL_RCVD:1>Y<EOR>\n"
              "<DXCC:3>230<BAND:3>20m<EOR>\n"), "rows as ADIF");
        award_idx_t ix; award_idx_clear(&ix);
        award_parse_stats_t st;
        award_idx_parse_adif(&ix, a.buf, a.len, AWARD_CFM_DEFAULT, NULL, &st);
        CHECK(st.records == 3 && st.added == 3 && st.confirmed == 2, "index counts");
        CHECK(award_idx_state(&ix, 291, AWARD_BAND_ANY) == AWARD_CONFIRMED, "291 cfm");
        CHECK(award_idx_state(&ix, 223, AWARD_BAND_ANY) == AWARD_CONFIRMED, "223 cfm by paper");
        CHECK(award_idx_state(&ix, 230, AWARD_BAND_ANY) == AWARD_WORKED, "230 worked");
        CHECK(award_idx_state(&ix, 230, award_band_index("40m")) == AWARD_NEW, "230 new on 40m");
    }

    /* ADIF shape: an older Wavelog ignores output_format and sends escaped ADIF.
       \/ and < must come back as / and <, \r\n as CR LF. */
    const char *ad =
        "{\"status\":\"successful\",\"message\":\"Export successful\",\"lastfetchedid\":12,"
        "\"exported_qsos\":2,\"adif\":\"Wavelog ADIF export\\r\\n<ADIF_VER:5>3.1.4\\r\\n<EOH>\\r\\n"
        "<CALL:7>K1ABC\\/P<BAND:3>20m<DXCC:3>291<LOTW_QSL_RCVD:1>Y<EOR>\\r\\n"
        "\\u003CCALL:5>DL1AA<BAND:3>17m<DXCC:3>230<NOTES:8>say \\\"hi\\\"<EOR>\\r\\n\"}";
    for (int k = 0; k < 3; k++) {
        bool ok = run(ad, PIECES[k], &p, &a);
        CHECK(ok, "adif shape complete");
        CHECK(p.saw_adif && !p.saw_qsos && p.rows == 0, "adif seen");
        CHECK(a.buf && strstr(a.buf, "<CALL:7>K1ABC/P<BAND:3>20m"), "\\/ unescaped");
        CHECK(a.buf && strstr(a.buf, "<EOR>\r\n<CALL:5>DL1AA"), "\\u003C and CRLF");
        CHECK(a.buf && strstr(a.buf, "say \"hi\"<EOR>"), "\\\" unescaped");
        award_idx_t ix; award_idx_clear(&ix);
        award_parse_stats_t st;
        award_idx_parse_adif(&ix, a.buf, a.len, AWARD_CFM_DEFAULT, NULL, &st);
        CHECK(st.records == 2 && st.confirmed == 1, "adif index counts");
        CHECK(award_idx_state(&ix, 230, award_band_index("17m")) == AWARD_WORKED, "230 17m");
    }

    /* Non-ASCII arrives as \uXXXX and must come back as the same UTF-8 BYTES,
       or the ADIF byte count in front of it is wrong. ø = 2 bytes, 😀 = 4. */
    const char *u8 = "{\"status\":\"successful\",\"adif\":\"<NAME:6>S\\u00f8ren<QTH:4>\\ud83d\\ude00"
                     "<DXCC:3>221<BAND:3>20m<EOR>\"}";
    for (int k = 0; k < 3; k++) {
        bool ok = run(u8, PIECES[k], &p, &a);
        CHECK(ok && a.buf && !strcmp(a.buf, "<NAME:6>S\xc3\xb8ren<QTH:4>\xf0\x9f\x98\x80<DXCC:3>221<BAND:3>20m<EOR>\n"),
              "utf-8 bytes");
        award_idx_t ix; award_idx_clear(&ix);
        award_parse_stats_t st;
        award_idx_parse_adif(&ix, a.buf, a.len, AWARD_CFM_DEFAULT, NULL, &st);
        CHECK(st.added == 1 && award_idx_state(&ix, 221, AWARD_BAND_ANY) == AWARD_WORKED, "utf-8 record intact");
    }

    /* Nothing logged: adif is null. Complete, no rows, no text. */
    const char *none = "{\"status\":\"successful\",\"message\":\"No new QSOs available.\","
                       "\"lastfetchedid\":0,\"exported_qsos\":0,\"adif\":null}";
    for (int k = 0; k < 3; k++) {
        bool ok = run(none, PIECES[k], &p, &a);
        CHECK(ok && !p.saw_adif && !p.saw_qsos && a.len == 0, "adif null");
        CHECK(!strcmp(p.reason, "No new QSOs available."), "message");
    }

    /* Failure: reason wins over message whichever comes first. */
    const char *bad = "{\"status\":\"failed\",\"reason\":\"Station ID not accessible for this API key\"}";
    for (int k = 0; k < 3; k++) {
        bool ok = run(bad, PIECES[k], &p, &a);
        CHECK(ok && !strcmp(p.status, "failed"), "failed status");
        CHECK(!strcmp(p.reason, "Station ID not accessible for this API key"), "reason");
    }

    /* Not JSON at all: a login page or a proxy error. */
    const char *html = "<!DOCTYPE html><html><body>404</body></html>";
    CHECK(!run(html, 7, &p, &a) && p.bad, "html refused");
    /* Cut off half-way. */
    CHECK(!run("{\"status\":\"successful\",\"qsos\":[{\"DXCC\":\"291\"", 7, &p, &a), "truncated refused");
    /* A row field nested deeper (not expected) is skipped, not written. */
    const char *nest = "{\"status\":\"successful\",\"qsos\":[{\"DXCC\":\"291\",\"X\":{\"Y\":\"1\"},\"BAND\":\"20m\"}]}";
    CHECK(run(nest, 1, &p, &a) && a.buf && !strcmp(a.buf, "<DXCC:3>291<BAND:3>20m<EOR>\n"), "nested skipped");
    /* Over-long value is dropped rather than cut. */
    char longv[200];
    snprintf(longv, sizeof longv, "{\"status\":\"successful\",\"qsos\":[{\"NOTES\":\"%0100d\",\"DXCC\":\"1\"}]}", 0);
    CHECK(run(longv, 7, &p, &a) && a.buf && !strcmp(a.buf, "<DXCC:1>1<EOR>\n"), "long value dropped");

    free(a.buf);
}

int main(int argc, char **argv)
{
    if (argc == 2 || argc == 3) {   /* argv[2]: write the ADIF text it produced */
        FILE *f = fopen(argv[1], "rb");
        if (!f) { perror(argv[1]); return 2; }
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        char *j = malloc((size_t)n + 1);
        fread(j, 1, (size_t)n, f);
        j[n] = 0;
        fclose(f);
        acc_t a = {0};
        wavelog_parse_t p;
        bool ok = run(j, 1460, &p, &a);
        if (argc == 3) {
            FILE *o = fopen(argv[2], "wb");
            if (o) { fwrite(a.buf, 1, a.len, o); fclose(o); }
        }
        award_idx_t ix; award_idx_clear(&ix);
        award_parse_stats_t st = {0};
        if (a.len) award_idx_parse_adif(&ix, a.buf, a.len, AWARD_CFM_DEFAULT, NULL, &st);
        int w, c;
        award_idx_counts(&ix, AWARD_BAND_ANY, &w, &c);
        printf("complete=%d status=%s reason=\"%s\" rows=%d qsos=%d adif=%d bytes=%ld adif_bytes=%zu\n",
               ok, p.status, p.reason, p.rows, p.saw_qsos, p.saw_adif, n, a.len);
        printf("records=%d added=%d no_entity=%d confirmed_qsos=%d entities worked=%d confirmed=%d\n",
               st.records, st.added, st.no_entity, st.confirmed, w, c);
        return ok ? 0 : 1;
    }
    unit();
    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("all passed\n");
    return 0;
}
