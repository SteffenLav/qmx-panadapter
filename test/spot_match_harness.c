// gcc -Imain/feat test/spot_match_harness.c main/feat/spot_match.c -o /tmp/sm && /tmp/sm
#include <stdio.h>
#include <string.h>
#include "spot_match.h"

static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

int main(void)
{
    spot_match_list_t l;
    spot_match_parse("dl1abc, 9A*;vk9/*  *  A*B bad! ", &l);
    CHECK(l.n == 3);
    CHECK(spot_match_call(&l, "DL1ABC"));
    CHECK(spot_match_call(&l, "DL1ABC/P"));
    CHECK(spot_match_call(&l, "EA8/DL1ABC"));
    CHECK(!spot_match_call(&l, "DL1ABCD"));
    CHECK(!spot_match_call(&l, "DL1AB"));
    CHECK(spot_match_call(&l, "9a1x"));
    CHECK(!spot_match_call(&l, "DL/9A1X"));
    CHECK(spot_match_call(&l, "VK9/G3XYZ"));
    CHECK(!spot_match_call(&l, "VK2ABC"));
    CHECK(!spot_match_call(&l, ""));
    spot_match_parse("", &l);
    CHECK(l.n == 0 && !spot_match_call(&l, "DL1ABC"));
    spot_match_parse("AAAAAAAAAAAAAAAAAAAA,K1ABC", &l);
    CHECK(l.n == 1 && strcmp(l.item[0], "K1ABC") == 0);
    spot_match_parse("A,B,C,D,E,F,G,H,I,J,K,L,M,N,O,P,Q,R,S", &l);
    CHECK(l.n == SPOT_MATCH_MAX);
    printf(fails ? "%d FAILED\n" : "OK\n", fails);
    return fails != 0;
}
