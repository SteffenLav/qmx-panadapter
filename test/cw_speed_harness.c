// Host test for main/cw_speed.c:
//   gcc -std=c11 -Wall -Wextra -I main -o cw_speed_harness test/cw_speed_harness.c main/cw_speed.c && ./cw_speed_harness
#include "cw_speed.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s (line %d)\n", what, __LINE__); fails++; } \
                            else printf("ok:   %s\n", what); } while (0)
#define MS(x) ((int64_t)(x) * 1000)

int main(void)
{
    cw_speed_t s;
    memset(&s, 0, sizeof s);
    CHECK(cw_speed_before_send(&s, 18, 0) == -1 && !s.over, "same as paddle: no write");
    CHECK(cw_speed_before_send(&s, -1, 20) == -1 && !s.over, "unknown radio speed: no write");
    CHECK(cw_speed_before_send(&s, 20, 20) == -1 && !s.over, "already that speed: no write");
    CHECK(cw_speed_poll(&s, false, MS(1)) == -1, "no restore without an override");

    CHECK(cw_speed_before_send(&s, 18, 20) == 20 && s.over && s.key_wpm == 18, "override before the send");
    CHECK(cw_speed_before_send(&s, 20, 20) == -1 && s.key_wpm == 18, "next chunk: paddle speed not lost");
    CHECK(cw_speed_poll(&s, true, MS(100)) == -1, "busy: no restore");
    CHECK(cw_speed_poll(&s, false, MS(200)) == -1, "first idle: wait");
    CHECK(cw_speed_poll(&s, false, MS(200 + 1319)) == -1, "1319 ms at 20 WPM: still waiting");
    CHECK(cw_speed_poll(&s, true, MS(1600)) == -1, "busy again resets the wait");
    CHECK(cw_speed_poll(&s, false, MS(1700)) == -1, "wait restarts");
    CHECK(cw_speed_poll(&s, false, MS(1700 + 1321)) == 18 && !s.over, "restore after one long character");

    CHECK(cw_speed_before_send(&s, 0, 20) == 20 && s.key_wpm == 0, "straight key is restored as 0");
    CHECK(cw_speed_before_send(&s, 20, 25) == 25, "setting changed mid-queue");
    CHECK(cw_speed_before_send(&s, 25, 0) == 0, "set to 'same' mid-queue: paddle speed");

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
