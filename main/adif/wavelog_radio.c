// F43: see wavelog_radio.h.
#include "wavelog_radio.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32                       /* host test on Windows only */
#define gmtime_r(t, r) (gmtime_s((r), (t)) == 0 ? (r) : NULL)
#endif

const char *wavelog_radio_mode(const char *m)
{
    if (!m) return "USB";
    if (!strcmp(m, "LSB") || !strcmp(m, "USB") || !strcmp(m, "CW") ||
        !strcmp(m, "FM") || !strcmp(m, "AM")) return m;
    if (!strcmp(m, "CW-R")) return "CWR";
    if (!strcmp(m, "DiGi")) return "PKTUSB";
    if (!strcmp(m, "DiGi-R")) return "PKTLSB";
    return "USB";
}

/* JSON string body: key and radio name may hold a quote or backslash. */
static size_t esc(const char *s, char *d, size_t cap)
{
    size_t o = 0;
    for (; *s && o + 7 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { d[o++] = '\\'; d[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(d + o, 7, "\\u%04X", c);
        else d[o++] = (char)c;
    }
    d[o] = 0;
    return o;
}

int wavelog_radio_body(char *out, size_t cap, const char *key, const char *radio,
                       unsigned hz, const char *mode, long utc_secs)
{
    char k[160], r[48];
    esc(key ? key : "", k, sizeof k);
    esc(radio ? radio : "", r, sizeof r);
    time_t t = (time_t)utc_secs;
    struct tm tmv;
    char ts[24] = "";
    if (utc_secs > 1000000000L && gmtime_r(&t, &tmv)) strftime(ts, sizeof ts, "%Y/%m/%d %H:%M", &tmv);
    int n = snprintf(out, cap, "{\"key\":\"%s\",\"radio\":\"%s\",\"frequency\":%u,\"mode\":\"%s\"%s%s%s}",
                     k, r, hz, mode ? mode : "USB",
                     ts[0] ? ",\"timestamp\":\"" : "", ts, ts[0] ? "\"" : "");
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}
