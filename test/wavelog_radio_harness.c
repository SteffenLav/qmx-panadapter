// gcc -O2 -Wall -Imain/adif test/wavelog_radio_harness.c main/adif/wavelog_radio.c -o wr.exe
// F43: the mode words and the JSON body sent to Wavelog's api/radio.
#include <stdio.h>
#include <string.h>
#include "wavelog_radio.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

int main(void)
{
    CHECK(!strcmp(wavelog_radio_mode("USB"), "USB"));
    CHECK(!strcmp(wavelog_radio_mode("CW-R"), "CWR"));
    CHECK(!strcmp(wavelog_radio_mode("DiGi"), "PKTUSB"));
    CHECK(!strcmp(wavelog_radio_mode("DiGi-R"), "PKTLSB"));
    CHECK(!strcmp(wavelog_radio_mode(NULL), "USB"));
    CHECK(!strcmp(wavelog_radio_mode("???"), "USB"));
    char b[300];
    // 2026-12-15 10:30:00 UTC = 1797330600
    int n = wavelog_radio_body(b, sizeof b, "k\"ey\\1", "QMX Tab5", 14074000, "PKTUSB", 1797330600L);
    printf("%s\n", b);
    CHECK(n > 0 && (size_t)n == strlen(b));
    CHECK(strstr(b, "\"key\":\"k\\\"ey\\\\1\""));
    CHECK(strstr(b, "\"frequency\":14074000"));
    CHECK(strstr(b, "\"mode\":\"PKTUSB\""));
    CHECK(strstr(b, "\"timestamp\":\"2026/12/15 10:30\""));
    // No clock yet: no timestamp field, still valid JSON.
    n = wavelog_radio_body(b, sizeof b, "k", "r", 7074000, "USB", 0);
    CHECK(n > 0 && !strstr(b, "timestamp") && b[strlen(b) - 1] == '}');
    CHECK(wavelog_radio_body(b, 20, "k", "r", 7074000, "USB", 0) == -1);
    printf("%s\n", fails ? "FAILED" : "OK");
    return fails != 0;
}
