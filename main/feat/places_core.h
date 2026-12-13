// F32/F33: programmes, distance list and the JSON splitter. Pure C, host tested.
#pragma once
#include <stdbool.h>
#include <stddef.h>

// Categories. A new programme is one word in k_cat[] in places_core.c; an
// unknown one lands in CAT_OTHER, so nothing is ever dropped.
enum { CAT_PARKS, CAT_SUMMITS, CAT_CASTLES, CAT_WATER, CAT_LIGHTS, CAT_ISLANDS,
       CAT_OTHER, CAT_COUNT };
extern const char *const places_cat_name[CAT_COUNT];
int places_category(const char *sig);
// Comma list of every named programme, for the spot feed's activity filter.
void places_all_sigs(char *out, size_t sz);

#define SIG_LEN 10

typedef struct {
    char  sig[SIG_LEN];
    char  ref[16];
    char  name[48];
    float km;
    float deg;        // bearing from us
} place_t;

// "west,south,east,north" around a point, inside Spothole's 2 degree limit.
void places_bbox(double lat, double lon, char *out, size_t sz);
// "N", "NE", ... for a bearing.
const char *places_compass(float deg);
// Keep the list sorted by distance: insert p into list[0..*n), cap entries.
void places_insert(place_t *list, int *n, int cap, const place_t *p);
// The UI fonts are ASCII: spell out the common Latin letters, '?' for the rest.
void places_fold(char *dst, size_t sz, const char *utf8);

// The replies reach megabytes, so take one object of the top-level array at a
// time. Objects larger than buf are skipped.
typedef struct {
    char  *buf;
    size_t cap, len;
    int    depth;
    bool   in_str, esc, over, array, closed;
    void (*cb)(const char *obj, void *arg);
    void  *arg;
} json_split_t;
void json_split_init(json_split_t *s, char *buf, size_t cap,
                     void (*cb)(const char *obj, void *arg), void *arg);
void json_split_feed(json_split_t *s, const char *data, size_t n);
// True when a whole array was seen, "[ ... ]".
bool json_split_done(const json_split_t *s);
