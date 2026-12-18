// F32 activators on the air and F33 places nearby: fetch from Spothole.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "places_core.h"

#define PLACES_PER_CAT 60                       // nearest ones of each category
#define PLACES_MAX     (PLACES_PER_CAT * CAT_COUNT)
#define AIR_MAX        200

typedef struct {
    char     call[16];
    char     sig[SIG_LEN];
    char     ref[16];
    uint32_t freq_hz;
    uint8_t  mode;       // spot_mode_t
    int64_t  time;
} air_t;

// Start a fetch. NULL if started, else why not.
const char *places_update(void);      // places around the operator's grid
const char *places_preload(const char *grid);   // F12: store an area on the card in advance
const char *places_use(const char *grid);
void places_ram_log(const char *what);   // internal + DMA RAM to the log       // F12: make a stored grid my own grid; NULL = done, else why not
const char *places_remove(const char *grid);    // F12: delete one stored grid from the SD card; NULL = done, else why not
void places_areas(char *out, size_t sz);         // F12: stored grids, comma separated
const char *air_update(void);         // activators on all bands, last 30 minutes
bool places_busy(void);
// Copy the last result, cat -1 = all. Places come nearest first (*grid gets the
// grid they were fetched for; loads the card copy on first use), spots newest.
int places_get(place_t *out, int max, int cat, char *grid, size_t grid_sz);
int air_get(air_t *out, int max, int cat);
int64_t air_fetched_unix(void);
