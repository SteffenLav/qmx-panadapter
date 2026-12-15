#include "sunline.h"
#include <math.h>

#define D2R 0.017453292519943295
#define R2D 57.29577951308232

static double wrap360(double a) { a = fmod(a, 360.0); return a < 0 ? a + 360.0 : a; }

void sunline_subsolar(int64_t t, float *lat_deg, float *lon_deg)
{
    double n = (double)t / 86400.0 - 10957.5;              // days since J2000.0
    double L = wrap360(280.460 + 0.9856474 * n);
    double g = wrap360(357.528 + 0.9856003 * n) * D2R;
    double lam = (L + 1.915 * sin(g) + 0.020 * sin(2 * g)) * D2R;
    double eps = (23.439 - 0.0000004 * n) * D2R;
    double dec = asin(sin(eps) * sin(lam));
    double ra  = atan2(cos(eps) * sin(lam), cos(lam)) * R2D;
    double gmst = wrap360(280.46061837 + 360.98564736629 * n);
    double lon = wrap360(ra - gmst + 180.0) - 180.0;       // east positive
    if (lat_deg) *lat_deg = (float)(dec * R2D);
    if (lon_deg) *lon_deg = (float)lon;
}

float sunline_terminator_lat(float sun_lat_deg, float sun_lon_deg, float lon_deg, bool *night_is_south)
{
    double dec = sun_lat_deg * D2R;
    if (fabs(dec) < 1e-4) dec = dec < 0 ? -1e-4 : 1e-4;     // equinox: boundary is the meridian pair
    double H = (lon_deg - sun_lon_deg) * D2R;
    // sin(alt) = sin(lat) sin(dec) + cos(lat) cos(dec) cos(H) = 0  ->  tan(lat) = -cos(H)/tan(dec)
    double lat = atan(-cos(H) / tan(dec)) * R2D;
    // North of the boundary is day when dec > 0.
    if (night_is_south) *night_is_south = dec > 0;
    return (float)lat;
}

const uint32_t ncdxf_khz[NCDXF_BANDS] = { 14100, 18110, 21150, 24930, 28200 };

// Locations are the published beacon sites, rounded to 0.1 deg (map dots, not navigation).
static const ncdxf_beacon_t B[NCDXF_BEACONS] = {
    { "4U1UN",  "New York",     40.8,  -74.0 }, { "VE8AT",  "Inuvik",       68.3, -133.5 },
    { "W6WX",   "California",   37.2, -121.9 }, { "KH6RS",  "Hawaii",       20.8, -156.4 },
    { "ZL6B",   "New Zealand", -41.0,  175.7 }, { "VK6RBP", "W Australia", -32.1,  116.1 },
    { "JA2IGY", "Japan",        34.5,  136.8 }, { "RR9O",   "Novosibirsk",  55.0,   82.9 },
    { "VR2B",   "Hong Kong",    22.3,  114.2 }, { "4S7B",   "Sri Lanka",     6.9,   79.9 },
    { "ZS6DN",  "S Africa",    -25.9,   28.2 }, { "5Z4B",   "Kenya",        -1.3,   36.8 },
    { "4X6TU",  "Israel",       32.0,   34.8 }, { "OH2B",   "Finland",      60.3,   24.8 },
    { "CS3B",   "Madeira",      32.7,  -16.9 }, { "LU4AA",  "Argentina",   -34.6,  -58.4 },
    { "OA4B",   "Peru",        -12.1,  -77.0 }, { "YV5B",   "Venezuela",    10.5,  -66.9 },
};

const ncdxf_beacon_t *ncdxf_beacon(int idx) { return (idx >= 0 && idx < NCDXF_BEACONS) ? &B[idx] : 0; }

int ncdxf_on_air(int64_t t, int band, int *secs_left)
{
    if (band < 0 || band >= NCDXF_BANDS) return -1;
    int64_t in_cycle = ((t % 180) + 180) % 180;
    int slot = (int)(in_cycle / 10);
    if (secs_left) *secs_left = 10 - (int)(in_cycle % 10);
    // On 14.100 slot s carries beacon s; each higher band is one beacon behind.
    return ((slot - band) % NCDXF_BEACONS + NCDXF_BEACONS) % NCDXF_BEACONS;
}
