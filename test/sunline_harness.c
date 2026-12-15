#include "../main/feat/sunline.h"
#include <stdio.h>
#include <math.h>
#include <time.h>
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static int64_t utc(int y,int m,int d,int h,int mi){ struct tm t={0}; t.tm_year=y-1900;t.tm_mon=m-1;t.tm_mday=d;t.tm_hour=h;t.tm_min=mi;
#ifdef _WIN32
 return (int64_t)_mkgmtime(&t);
#else
 return (int64_t)timegm(&t);
#endif
}
int main(void)
{
    float lat, lon;
    // June solstice 2026 12:00 UTC: declination +23.44, sub-solar lon about 0.4 E (equation of time -1.8 min)
    sunline_subsolar(utc(2026,6,21,12,0), &lat, &lon);
    CHECK(fabsf(lat - 23.44f) < 0.3f, "June dec %.2f", lat);
    CHECK(fabsf(lon - 0.4f) < 1.0f, "June lon %.2f", lon);
    // December solstice 2026 18:00 UTC: dec -23.44, sub-solar lon -90 (+ eot +1.8 min -> about -90.5 .. -89)
    sunline_subsolar(utc(2026,12,21,18,0), &lat, &lon);
    CHECK(fabsf(lat + 23.44f) < 0.3f, "Dec dec %.2f", lat);
    CHECK(fabsf(lon + 90.0f) < 1.5f, "Dec lon %.2f", lon);
    // Spring equinox 2026-03-20 14:46 UTC: dec about 0
    sunline_subsolar(utc(2026,3,20,14,46), &lat, &lon);
    CHECK(fabsf(lat) < 0.3f, "Equinox dec %.2f", lat);
    // Terminator: under the sun's meridian it is on the far side of the pole; 90 deg away it crosses the equator.
    bool ns; float tl;
    tl = sunline_terminator_lat(23.44f, 0, 90, &ns);
    CHECK(fabsf(tl) < 0.01f && ns, "90 deg from sun lat %.2f ns %d", tl, ns);
    tl = sunline_terminator_lat(23.44f, 0, 0, &ns);       // noon meridian: night only beyond the north pole, so lat -66.56
    CHECK(fabsf(tl + 66.56f) < 0.05f, "noon meridian lat %.2f", tl);
    tl = sunline_terminator_lat(23.44f, 0, 180, &ns);     // midnight meridian: day only beyond lat +66.56 -> boundary +66.56, night south of it
    CHECK(fabsf(tl - 66.56f) < 0.05f && ns, "midnight meridian lat %.2f", tl);
    // Cross-check the boundary against the altitude formula at 50 points
    for (int i = 0; i < 50; i++) {
        float L = -180 + i * 7.3f, sl = 20.0f, so = 35.0f;
        float t2 = sunline_terminator_lat(sl, so, L, &ns);
        double H = (L - so) * M_PI / 180, la = t2 * M_PI / 180, d = sl * M_PI / 180;
        double s = sin(la) * sin(d) + cos(la) * cos(d) * cos(H);
        CHECK(fabs(s) < 1e-4, "alt at boundary lon %.1f = %g", L, s);
    }
    // NCDXF: at :00 of a 3-minute cycle 4U1UN is on 14.100; 10 s later VE8AT on 14.100 and 4U1UN on 18.110
    int left;
    int64_t t0 = 180 * 1000;
    CHECK(ncdxf_on_air(t0, 0, &left) == 0 && left == 10, "slot0 band0");
    CHECK(ncdxf_on_air(t0 + 10, 0, &left) == 1, "slot1 band0");
    CHECK(ncdxf_on_air(t0 + 10, 1, &left) == 0, "slot1 band1");
    CHECK(ncdxf_on_air(t0 + 10, 4, &left) == 15, "slot1 band4 wraps to LU4AA (%d)", ncdxf_on_air(t0 + 10, 4, &left));
    CHECK(ncdxf_on_air(t0 + 175, 0, &left) == 17 && left == 5, "last slot");
    CHECK(ncdxf_beacon(17) && ncdxf_beacon(18) == 0, "table bounds");
    printf(fails ? "sunline_harness: %d FAILED\n" : "sunline_harness: OK\n", fails);
    return fails != 0;
}
