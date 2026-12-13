// gcc -O2 -Wall -Imain/feat test/navtex_msg_harness.c main/feat/navtex_msg.c
#include <stdio.h>
#include <string.h>
#include "navtex_msg.h"

static navtex_log_t L;
static int fails;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)
static void feed(const char *s) { for (; *s; s++) navtex_msg_feed(&L, *s); }
static void reset(void) { memset(&L, 0, sizeof L); }

int main(void)
{
    reset();
    feed("noise ZCZC IA42\r\n131400 UTC\nGALE WARNING\nNNNN\n");
    CHECK(navtex_msg_count(&L) == 1);
    const navtex_msg_t *m = navtex_msg_get(&L, 0);
    CHECK(m && strcmp(m->id, "IA42") == 0 && m->complete);
    CHECK(m && strcmp(m->text, "131400 UTC\nGALE WARNING") == 0);
    CHECK(!navtex_msg_open(&L));

    reset();                                  /* NNNN lost: the next header closes it */
    feed("ZCZC IA42\nFIRST\nZCZC IB07\nSECOND");
    CHECK(navtex_msg_count(&L) == 1);
    m = navtex_msg_get(&L, 0);
    CHECK(m && !m->complete && strcmp(m->text, "FIRST") == 0);
    m = navtex_msg_open(&L);
    CHECK(m && strcmp(m->id, "IB07") == 0 && strcmp(m->text, "SECOND") == 0);
    navtex_msg_abort(&L);
    CHECK(navtex_msg_count(&L) == 2 && !navtex_msg_open(&L));
    CHECK(strcmp(navtex_msg_get(&L, 0)->id, "IB07") == 0);

    reset();                                  /* damaged and false headers */
    feed("ZCZC I*4*\nX\nNNNN ZCZC 1234\nZCZC IA\n");
    CHECK(navtex_msg_count(&L) == 1 && !navtex_msg_open(&L));

    reset();                                  /* the oldest drop out */
    for (int i = 0; i < 30; i++) {
        char b[64];
        snprintf(b, sizeof b, "ZCZC IA%02d\nM%d\nNNNN\n", i, i);
        feed(b);
    }
    CHECK(navtex_msg_count(&L) == NAVTEX_MSG_KEEP);
    CHECK(strcmp(navtex_msg_get(&L, 0)->id, "IA29") == 0);
    CHECK(strcmp(navtex_msg_get(&L, NAVTEX_MSG_KEEP - 1)->id, "IA10") == 0);
    CHECK(!navtex_msg_get(&L, NAVTEX_MSG_KEEP));

    reset();                                  /* no NNNN, ever: bounded */
    feed("ZCZC IA01\n");
    for (int i = 0; i < 5000; i++) navtex_msg_feed(&L, 'A');
    CHECK(navtex_msg_count(&L) == 1 && navtex_msg_get(&L, 0)->len == NAVTEX_MSG_MAX);

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
