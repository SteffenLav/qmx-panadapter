#include "spot_match.h"
#include <string.h>

static char up(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static bool call_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/';
}

void spot_match_parse(const char *text, spot_match_list_t *out)
{
    memset(out, 0, sizeof *out);
    if (!text) return;
    const char *p = text;
    while (*p && out->n < SPOT_MATCH_MAX) {
        while (*p == ',' || *p == ';' || *p == ' ') p++;
        if (!*p) break;
        char tok[SPOT_MATCH_LEN];
        int len = 0;
        bool bad = false;
        for (; *p && *p != ',' && *p != ';' && *p != ' '; p++) {
            char c = up(*p);
            bool star = (c == '*') && len > 0 && (p[1] == '\0' || p[1] == ',' || p[1] == ';' || p[1] == ' ');
            if ((!call_char(c) && !star) || len >= SPOT_MATCH_LEN - 1) { bad = true; continue; }
            tok[len++] = c;
        }
        if (bad || len == 0) continue;
        tok[len] = '\0';
        memcpy(out->item[out->n++], tok, (size_t)len + 1);
    }
}

bool spot_match_call(const spot_match_list_t *l, const char *call)
{
    if (!call || !*call) return false;
    char c[24];
    size_t n = 0;
    for (; call[n] && n < sizeof c - 1; n++) c[n] = up(call[n]);
    c[n] = '\0';

    for (int i = 0; i < l->n; i++) {
        const char *it = l->item[i];
        size_t len = strlen(it);
        if (it[len - 1] == '*') {
            if (strncmp(c, it, len - 1) == 0) return true;
            continue;
        }
        if (strcmp(c, it) == 0) return true;
        for (const char *part = c; part; ) {
            const char *slash = strchr(part, '/');
            size_t plen = slash ? (size_t)(slash - part) : strlen(part);
            if (plen == len && strncmp(part, it, len) == 0) return true;
            part = slash ? slash + 1 : NULL;
        }
    }
    return false;
}
