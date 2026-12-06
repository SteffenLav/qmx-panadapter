// See state_parse.h.
#include "state_parse.h"

#include <ctype.h>
#include <string.h>

// The string value of "key" after `from`, or NULL. Enough for callook's flat,
// fixed answer; not a JSON parser.
static const char *json_str(const char *from, const char *key, char *out, size_t out_sz)
{
    char pat[32];
    size_t kl = strlen(key);
    if (kl + 3 > sizeof pat) return NULL;
    pat[0] = '"';
    memcpy(pat + 1, key, kl);
    pat[kl + 1] = '"';
    pat[kl + 2] = '\0';
    const char *p = strstr(from, pat);
    if (!p) return NULL;
    p += kl + 2;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return NULL;
    p++;
    size_t n = 0;
    while (*p && *p != '"' && n + 1 < out_sz) out[n++] = *p++;
    out[n] = '\0';
    return *p == '"' ? p + 1 : NULL;
}

sp_result_t state_parse_callook(const char *json, char *st, size_t st_sz)
{
    if (st && st_sz) st[0] = '\0';
    if (!json || !st || st_sz < 3) return SP_RETRY;
    char status[16];
    if (!json_str(json, "status", status, sizeof status)) return SP_RETRY;
    if (strcmp(status, "INVALID") == 0) return SP_NONE;
    if (strcmp(status, "VALID") != 0) return SP_RETRY;   // "UPDATING": daily at 11:00 ET
    const char *addr = strstr(json, "\"address\"");
    char line2[96];
    if (!addr || !json_str(addr, "line2", line2, sizeof line2)) return SP_NONE;
    // "CITY, ST 12345" or "CITY, ST 12345-6789": the two letters after the
    // LAST ", ", followed by a blank or the end.
    const char *c = NULL;
    for (const char *p = line2; (p = strstr(p, ", ")) != NULL; p += 2) c = p + 2;
    if (!c || !isupper((unsigned char)c[0]) || !isupper((unsigned char)c[1]) ||
        (c[2] != ' ' && c[2] != '\0')) return SP_NONE;
    st[0] = c[0];
    st[1] = c[1];
    st[2] = '\0';
    return SP_FOUND;
}

bool state_parse_xml_tag(const char *xml, const char *tag, char *out, size_t out_sz)
{
    if (!out || !out_sz) return false;
    out[0] = '\0';
    if (!xml || !tag) return false;
    char open[32], close[34];
    size_t tl = strlen(tag);
    if (tl + 4 > sizeof open) return false;
    open[0] = '<';
    memcpy(open + 1, tag, tl);
    open[tl + 1] = '>';
    open[tl + 2] = '\0';
    close[0] = '<';
    close[1] = '/';
    memcpy(close + 2, tag, tl);
    close[tl + 2] = '>';
    close[tl + 3] = '\0';
    const char *s = strstr(xml, open);
    if (!s) return false;
    s += tl + 2;
    const char *e = strstr(s, close);
    if (!e) return false;
    size_t n = (size_t)(e - s);
    if (n >= out_sz) n = out_sz - 1;
    memcpy(out, s, n);
    out[n] = '\0';
    // Trim blanks.
    while (n && isspace((unsigned char)out[n - 1])) out[--n] = '\0';
    size_t lead = 0;
    while (out[lead] && isspace((unsigned char)out[lead])) lead++;
    if (lead) memmove(out, out + lead, n - lead + 1);
    return true;
}
