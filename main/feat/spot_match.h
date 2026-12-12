// F02 spot alerts: the wanted-call list and its matching. Pure C, host tested.
#pragma once
#include <stdbool.h>

#define SPOT_MATCH_MAX  16   // entries
#define SPOT_MATCH_LEN  13   // one entry, with NUL

typedef struct {
    int  n;
    char item[SPOT_MATCH_MAX][SPOT_MATCH_LEN];
} spot_match_list_t;

// "DL1ABC, 9A*; vk9/*" - separated by comma, semicolon or space. A trailing
// '*' is a prefix. Upper-cased. A lone "*" and anything that is not a callsign
// character are dropped.
void spot_match_parse(const char *text, spot_match_list_t *out);

// True if call matches. A plain entry matches the call itself or one of its
// '/' parts (DL1ABC matches DL1ABC/P and 9A/DL1ABC). A prefix entry matches
// the start of the whole call only.
bool spot_match_call(const spot_match_list_t *l, const char *call);
