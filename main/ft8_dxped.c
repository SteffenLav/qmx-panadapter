#include "ft8_dxped.h"

#include <stdio.h>
#include <string.h>

/* Copy the next space-delimited token into out (if non-NULL). Returns a pointer
 * past it, or NULL if there was no token or it did not fit. */
static const char *next_tok(const char *p, char *out, size_t out_sz)
{
    while (*p == ' ') p++;
    const char *s = p;
    while (*p && *p != ' ') p++;
    size_t n = (size_t)(p - s);
    if (n == 0) return NULL;
    if (out) {
        if (n >= out_sz) return NULL;
        memcpy(out, s, n);
        out[n] = '\0';
    }
    return p;
}

bool ft8_dxped_split(const char *msg,
                     char *c1, size_t c1_sz, char *c2, size_t c2_sz,
                     char *c3, size_t c3_sz, char *rpt, size_t rpt_sz)
{
    if (!msg) return false;
    char t[5][24];
    const char *p = msg;
    for (int i = 0; i < 5; i++) {
        p = next_tok(p, t[i], sizeof t[i]);
        if (!p) return false;
    }
    while (*p == ' ') p++;
    if (*p) return false;                              // exactly five tokens
    if (strcmp(t[1], "RR73;") != 0) return false;
    const char sign = t[4][0];
    if ((sign != '+' && sign != '-') || !t[4][1]) return false;
    for (const char *q = t[4] + 1; *q; q++)
        if (*q < '0' || *q > '9') return false;
    char *outs[4]  = { c1, c2, c3, rpt };
    size_t szs[4]  = { c1_sz, c2_sz, c3_sz, rpt_sz };
    const int src[4] = { 0, 2, 3, 4 };
    for (int i = 0; i < 4; i++) {
        if (!outs[i]) continue;
        if (strlen(t[src[i]]) >= szs[i]) return false;
        strcpy(outs[i], t[src[i]]);
    }
    return true;
}

bool ft8_dxped_normalise(const char *msg, const char *my_call,
                         char *out, size_t out_sz)
{
    char c1[24], c2[24], c3[24], rpt[8];
    if (!ft8_dxped_split(msg, c1, sizeof c1, c2, sizeof c2, c3, sizeof c3,
                         rpt, sizeof rpt)) return false;
    int w;
    if (my_call && my_call[0] && strcmp(c1, my_call) == 0)
        w = snprintf(out, out_sz, "%s %s RR73", c1, c3);
    else
        w = snprintf(out, out_sz, "%s %s %s", c2, c3, rpt);
    return w > 0 && (size_t)w < out_sz;
}
