#pragma once
// F21: where the sun is (grey line) and the NCDXF/IARU beacon schedule.
// Pure functions, no LVGL, no IDF: host-tested in test/sunline_harness.c.
#include <stdint.h>
#include <stdbool.h>

// Sub-solar point at unix time t. lat = solar declination. Accuracy about 0.3 deg
// (NOAA low-precision series), far finer than one pixel of the map.
void sunline_subsolar(int64_t t, float *lat_deg, float *lon_deg);

// Latitude of the day/night boundary (sun altitude 0) at longitude lon.
// *night_is_south is true when the night side lies south of that latitude.
float sunline_terminator_lat(float sun_lat_deg, float sun_lon_deg, float lon_deg, bool *night_is_south);

// ---- NCDXF / IARU beacon network: 18 beacons, 5 bands, 3-minute cycle, 10 s each.
#define NCDXF_BEACONS 18
#define NCDXF_BANDS   5
extern const uint32_t ncdxf_khz[NCDXF_BANDS];          // 14100 18110 21150 24930 28200

typedef struct { const char *call; const char *place; float lat, lon; } ncdxf_beacon_t;
const ncdxf_beacon_t *ncdxf_beacon(int idx);            // 0..17, NULL outside

// Index of the beacon on air on band 0..4 at unix time t, and seconds left in its 10 s slot.
int ncdxf_on_air(int64_t t, int band, int *secs_left);
