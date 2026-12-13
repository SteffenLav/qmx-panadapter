// gcc -Wall -I../main/feat self_spot_harness.c ../main/feat/self_spot_msg.c
#include <stdio.h>
#include <string.h>
#include "self_spot_msg.h"
static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)
int main(void)
{
    char b[400];
    CHECK(self_spot_json(b, sizeof b, "oz1lav", "dk-0123", 14062000, "CW", "QRP 5 W"));
    CHECK(!strcmp(b, "{\"activator\":\"OZ1LAV\",\"spotter\":\"OZ1LAV\",\"reference\":\"DK-0123\","
                     "\"frequency\":\"14062.0\",\"mode\":\"CW\",\"comments\":\"QRP 5 W\","
                     "\"source\":\"QMX Panadapter\"}"));
    CHECK(self_spot_json(b, sizeof b, "DL1ABC/P", "DE-0001,DE-0002", 7032550, "CW", "say \"hi\"\\\n"));
    CHECK(strstr(b, "\"reference\":\"DE-0001\""));
    CHECK(strstr(b, "\"frequency\":\"7032.5\""));
    CHECK(strstr(b, "\"comments\":\"say \\\"hi\\\"\\\\\""));
    CHECK(!self_spot_json(b, sizeof b, "", "DK-0123", 14062000, "CW", ""));
    CHECK(!self_spot_json(b, sizeof b, "OZ1LAV", "", 14062000, "CW", ""));
    CHECK(!self_spot_json(b, sizeof b, "OZ1LAV", "DK-0123", 0, "CW", ""));
    CHECK(!self_spot_json(b, 40, "OZ1LAV", "DK-0123", 14062000, "CW", ""));
    CHECK(!strcmp(self_spot_mode(NULL, "USB"), "SSB"));
    CHECK(!strcmp(self_spot_mode(NULL, "CWR"), "CW"));
    CHECK(!strcmp(self_spot_mode("FT8", "DiGi"), "FT8"));
    printf("%s\n", fails ? "FAILED" : "all passed");
    return fails != 0;
}
