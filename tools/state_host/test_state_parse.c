// Host test for main/net/state_parse.c.
//
//   gcc -O1 -Wall -I main/net tools/state_host/test_state_parse.c main/net/state_parse.c -o sp_test
//
// The W1AW body is callook.info's answer as served on 2026-12-06, verbatim.
#include "state_parse.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char W1AW[] =
"{\n"
"    \"status\": \"VALID\",\n"
"    \"type\": \"CLUB\",\n"
"    \"current\": {\n"
"        \"callsign\": \"W1AW\",\n"
"        \"operClass\": \"\"\n"
"    },\n"
"    \"previous\": {\n"
"        \"callsign\": \"\",\n"
"        \"operClass\": \"\"\n"
"    },\n"
"    \"trustee\": {\n"
"        \"callsign\": \"AF5ID\",\n"
"        \"name\": \"WELLS, JOSHUA D\"\n"
"    },\n"
"    \"name\": \"ARRL HQ OPERATORS CLUB\",\n"
"    \"address\": {\n"
"        \"line1\": \"225 MAIN ST\",\n"
"        \"line2\": \"NEWINGTON, CT 06111\",\n"
"        \"attn\": \"ATTN: JOSHUA D WELLS\"\n"
"    },\n"
"    \"location\": {\n"
"        \"latitude\": \"41.714707\",\n"
"        \"longitude\": \"-72.728411\",\n"
"        \"gridsquare\": \"FN31pr\"\n"
"    }\n"
"}\n";

int main(void)
{
    char st[4];
    CHECK(state_parse_callook(W1AW, st, sizeof st) == SP_FOUND && strcmp(st, "CT") == 0);
    CHECK(state_parse_callook("{\n    \"status\": \"INVALID\"\n}\n", st, sizeof st) == SP_NONE);
    CHECK(state_parse_callook("{\"status\":\"UPDATING\"}", st, sizeof st) == SP_RETRY);
    CHECK(state_parse_callook("<html>502</html>", st, sizeof st) == SP_RETRY);
    CHECK(state_parse_callook("{\"status\":\"VALID\",\"address\":{\"line2\":\"ST. PAUL, MN 55101-1234\"}}",
                              st, sizeof st) == SP_FOUND && strcmp(st, "MN") == 0);
    // Two commas in the city part: the last ", " counts.
    CHECK(state_parse_callook("{\"status\":\"VALID\",\"address\":{\"line2\":\"FOO, BAR, TX 75001\"}}",
                              st, sizeof st) == SP_FOUND && strcmp(st, "TX") == 0);
    CHECK(state_parse_callook("{\"status\":\"VALID\",\"address\":{\"line2\":\"\"}}", st, sizeof st) == SP_NONE);
    CHECK(state_parse_callook("{\"status\":\"VALID\"}", st, sizeof st) == SP_NONE);

    char v[32];
    const char *hq = "<?xml version=\"1.0\"?>\n<HamQTH version=\"2.8\" xmlns=\"https://www.hamqth.com\">"
                     "<search><callsign>ua3abc</callsign><adif>54</adif><oblast> MO </oblast>"
                     "<us_state></us_state></search></HamQTH>";
    CHECK(state_parse_xml_tag(hq, "oblast", v, sizeof v) && strcmp(v, "MO") == 0);
    CHECK(state_parse_xml_tag(hq, "adif", v, sizeof v) && strcmp(v, "54") == 0);
    CHECK(state_parse_xml_tag(hq, "us_state", v, sizeof v) && v[0] == '\0');
    CHECK(!state_parse_xml_tag(hq, "session_id", v, sizeof v));
    CHECK(state_parse_xml_tag("<session><error>Callsign not found</error></session>", "error", v, sizeof v)
          && strcmp(v, "Callsign not found") == 0);

    printf("%s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
