// F09: NAVTEX messages out of the decoded text. Pure C, no ESP-IDF. Host test:
// test/navtex_msg_harness.c. One writer (the audio task), one reader (the UI):
// a closed message is not touched again until NAVTEX_MSG_KEEP newer ones have
// arrived, so the reader takes no lock.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define NAVTEX_MSG_KEEP 20
#define NAVTEX_MSG_MAX  2000

typedef struct {
    char     id[5];               // B1 B2 B3 B4 of the "ZCZC" line
    bool     complete;            // "NNNN" was received
    uint16_t len;
    char     text[NAVTEX_MSG_MAX + 1];
} navtex_msg_t;

typedef struct {
    navtex_msg_t m[NAVTEX_MSG_KEEP + 1];   // one slot is being written
    uint32_t done;                // messages closed
    bool     open;
    char     tail[10];            // the last characters seen
} navtex_log_t;

void navtex_msg_feed(navtex_log_t *l, char c);
void navtex_msg_abort(navtex_log_t *l);              // keeps what came, incomplete
int  navtex_msg_count(const navtex_log_t *l);        // closed and kept
const navtex_msg_t *navtex_msg_get(const navtex_log_t *l, int i);  // 0 = newest
const navtex_msg_t *navtex_msg_open(const navtex_log_t *l);        // or NULL
const char *navtex_msg_subject(char b2);
