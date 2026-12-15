// F32/F33: programmes, distance list and the JSON splitter. Pure C, host tested.
#pragma once
#include <stdbool.h>
#include <stddef.h>

// Categories: one per Activation button, in the order the window shows them.
// Every kind of place has one. A new programme is one word in the CAT_OTHER
// list in places_core.c; an unknown one lands there too, so nothing is dropped.
enum { CAT_POTA, CAT_WWFF, CAT_SOTA, CAT_GMA, CAT_IOTA, CAT_LLOTA, CAT_ARLHS,
       CAT_WCA, CAT_WWBOTA, CAT_BOTA, CAT_MOTA, CAT_TOWERS, CAT_HOTA,
       CAT_SIOTA, CAT_PARC, CAT_PPOTA, CAT_BIWOTA, CAT_RAILWAYS, CAT_TOILETS,
       CAT_OTHER, CAT_COUNT };
extern const char *const places_cat_name[CAT_COUNT];    // programme
extern const char *const places_cat_word[CAT_COUNT];    // kind of place, or ""
int places_category(const char *sig);
// Comma list of every named programme, for the spot feed's activity filter.
void places_all_sigs(char *out, size_t sz);

#define SIG_LEN 10

typedef struct {
    char  sig[SIG_LEN];
    char  ref[16];
    char  name[72];
    float km;
    float deg;        // bearing from us
} place_t;

// "west,south,east,north" around a point, inside Spothole's 2 degree limit.
void places_bbox(double lat, double lon, char *out, size_t sz);
// F12: file name for an area stored on the card: the grid in upper case, 4 to 6
// letters and digits, nothing else (a grid is typed by a person). False if it
// is not usable; nothing may reach a file path unchecked.
bool places_area_name(const char *grid, char *out, size_t sz);
// "N", "NE", ... for a bearing.
const char *places_compass(float deg);
// Keep the list sorted by distance: insert p into list[0..*n), cap entries.
void places_insert(place_t *list, int *n, int cap, const place_t *p);
// Keep what the Latin-1 font can draw (æøå ...), repair names that were encoded
// twice, drop accents it lacks, '?' for other scripts. Safe to apply again.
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
