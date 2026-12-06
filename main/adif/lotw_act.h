// LoTW user activity - issue 25 (Dan AD8LV), slice 2.
//
// "Has this call uploaded to LoTW in the last N days?" - the GridTracker
// filter Dan hunts with. Source: https://lotw.arrl.org/lotw-user-activity.csv,
// public, no login. Measured 2026-12-05: 6,385,487 bytes, 238,506 lines
// "CALL,YYYY-MM-DD,HH:MM:SS", sorted by call, longest call 15 chars; 66,560
// uploaded within 183 days. ARRL rewrites it about weekly (Last-Modified).
//
// Only the recent calls are kept, packed one per uint64 (base 38, up to 12
// chars) and sorted: ~530 KB of PSRAM. The file itself is never stored.
//
// The parser below is pure C with no ESP-IDF, so tools/lotw_act_host tests
// it against the real file. The fetch task is in lotw_act_fetch.c.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 0 = cannot pack (empty, longer than 12, or a character outside A-Z 0-9 /).
uint64_t lotw_act_pack(const char *call);

// realloc for the list, so the device can put it in PSRAM; NULL = realloc().
typedef void *(*lotw_act_realloc_fn)(void *p, size_t n);

typedef struct {
    uint64_t *calls;     // sorted, unique after lotw_act_parse_end()
    size_t    n, cap;
    int       cutoff;    // keep dates >= this, as yyyymmdd
    char      line[40];
    size_t    line_n;
    bool      line_long; // current line overflowed: skip to its end
    // stats
    int       lines, kept, too_long, bad;
    bool      oom;
    lotw_act_realloc_fn ra;
} lotw_act_parse_t;

void lotw_act_parse_begin(lotw_act_parse_t *p, int cutoff_yyyymmdd, lotw_act_realloc_fn ra);
void lotw_act_parse_feed(lotw_act_parse_t *p, const char *data, size_t n);
// Sorts and removes duplicates. False if memory ran out (the list is then
// incomplete and must not be used).
bool lotw_act_parse_end(lotw_act_parse_t *p);

// Look a decoded call up in a sorted list. The full call first, then the base
// call (the longest '/'-part that holds a digit: EA8/DL1ABC -> DL1ABC).
bool lotw_act_list_contains(const uint64_t *calls, size_t n, const char *call);

// yyyymmdd of the date `days` before (y, m, d). Pure, for the cutoff.
int lotw_act_days_before(int y, int m, int d, int days);

// ---- device side (lotw_act_fetch.c) ------------------------------------

// Starts the background fetch task. It fetches only while the roster's LoTW
// filter is on, once at start and then every 24 h (If-None-Match).
void lotw_act_init(void);

typedef enum {
    LOTW_ACT_UNKNOWN = -1,   // list not loaded: never hide on this
    LOTW_ACT_NO      = 0,
    LOTW_ACT_YES     = 1,
} lotw_act_t;
lotw_act_t lotw_act_recent(const char *call);

typedef struct {
    bool     loaded;
    int      calls;        // recent calls held
    int64_t  fetched;      // unix time of the last good fetch, 0 never
    char     error[48];    // last failure, "" none
} lotw_act_status_t;
void lotw_act_status(lotw_act_status_t *out);
