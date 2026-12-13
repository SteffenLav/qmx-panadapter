#include "self_spot_msg.h"
#include <stdio.h>
#include <string.h>

const char *self_spot_mode(const char *page, const char *cat)
{
    if (page && *page) return page;
    if (!cat) return "";
    if (!strcmp(cat, "USB") || !strcmp(cat, "LSB")) return "SSB";
    if (!strncmp(cat, "CW", 2)) return "CW";
    return cat;
}

// Copy src into a JSON string body: upper-case on request, stop at any char in
// `stop`, escape quote and backslash, drop control characters.
static void json_str(char *dst, size_t sz, const char *src, bool upper, const char *stop)
{
    size_t o = 0;
    for (size_t i = 0; src && src[i] && o + 3 < sz; i++) {
        unsigned char c = (unsigned char)src[i];
        if (stop && strchr(stop, c)) break;
        if (c < 0x20) continue;
        if (upper && c >= 'a' && c <= 'z') c = (unsigned char)(c - 32);
        if (c == '"' || c == '\\') dst[o++] = '\\';
        dst[o++] = (char)c;
    }
    dst[o] = '\0';
}

bool self_spot_json(char *out, size_t sz, const char *call, const char *reference,
                    uint32_t hz, const char *mode, const char *comment)
{
    char c[24], r[24], m[16], t[128];
    json_str(c, sizeof c, call, true, " ");
    json_str(r, sizeof r, reference, true, ", ");
    json_str(m, sizeof m, mode, false, NULL);
    json_str(t, sizeof t, comment, false, NULL);
    if (!c[0] || !r[0] || hz == 0) return false;
    int n = snprintf(out, sz,
        "{\"activator\":\"%s\",\"spotter\":\"%s\",\"reference\":\"%s\","
        "\"frequency\":\"%lu.%lu\",\"mode\":\"%s\",\"comments\":\"%s\","
        "\"source\":\"QMX Panadapter\"}",
        c, c, r, (unsigned long)(hz / 1000), (unsigned long)((hz % 1000) / 100), m, t);
    return n > 0 && (size_t)n < sz;
}
