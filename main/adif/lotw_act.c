// LoTW user activity: pure parser and lookup. See lotw_act.h.
#include "lotw_act.h"

#include <stdlib.h>
#include <string.h>
#include <ctype.h>

// Base 38: 0 = end, 1..10 = '0'..'9', 11..36 = 'A'..'Z', 37 = '/'.
// 38^12 = 9.0e18 < 2^64, so 12 chars fit. Most significant char first, so
// the packed order is a stable order (not ASCII order: the list is re-sorted).
static int code38(int c)
{
    c = toupper((unsigned char)c);
    if (c >= '0' && c <= '9') return 1 + (c - '0');
    if (c >= 'A' && c <= 'Z') return 11 + (c - 'A');
    if (c == '/') return 37;
    return -1;
}

static uint64_t pack_n(const char *s, size_t n)
{
    if (n == 0 || n > 12) return 0;
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        int k = code38(s[i]);
        if (k < 0) return 0;
        v = v * 38 + (uint64_t)k;
    }
    // Pad to 12 so "K1" and "K10" differ (a shorter call is not a prefix value).
    for (size_t i = n; i < 12; i++) v *= 38;
    return v;
}

uint64_t lotw_act_pack(const char *call)
{
    return call ? pack_n(call, strlen(call)) : 0;
}

void lotw_act_parse_begin(lotw_act_parse_t *p, int cutoff, lotw_act_realloc_fn ra)
{
    memset(p, 0, sizeof *p);
    p->cutoff = cutoff;
    p->ra = ra;
}


// "CALL,YYYY-MM-DD,HH:MM:SS"
static void take_line(lotw_act_parse_t *p, const char *s, size_t n)
{
    p->lines++;
    const char *comma = memchr(s, ',', n);
    if (!comma) { if (n) p->bad++; return; }
    size_t cn = (size_t)(comma - s);
    const char *d = comma + 1;
    size_t dn = n - cn - 1;
    if (dn < 10 || d[4] != '-' || d[7] != '-') { p->bad++; return; }
    int date = 0;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) continue;
        if (d[i] < '0' || d[i] > '9') { p->bad++; return; }
        date = date * 10 + (d[i] - '0');
    }
    if (date < p->cutoff) return;
    uint64_t v = pack_n(s, cn);
    if (!v) { p->too_long++; return; }
    if (p->n == p->cap) {
        size_t nc = p->cap ? p->cap * 2 : 81920;   // 66,560 measured: one block
        uint64_t *nv = p->ra ? p->ra(p->calls, nc * sizeof *nv)
                             : realloc(p->calls, nc * sizeof *nv);
        if (!nv) { p->oom = true; return; }
        p->calls = nv;
        p->cap = nc;
    }
    p->calls[p->n++] = v;
    p->kept++;
}

void lotw_act_parse_feed(lotw_act_parse_t *p, const char *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char c = data[i];
        if (c == '\n' || c == '\r') {
            if (!p->line_long && p->line_n) take_line(p, p->line, p->line_n);
            p->line_n = 0;
            p->line_long = false;
            continue;
        }
        if (p->line_long) continue;
        if (p->line_n >= sizeof p->line) { p->line_long = true; p->bad++; continue; }
        p->line[p->line_n++] = c;
    }
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

bool lotw_act_parse_end(lotw_act_parse_t *p)
{
    if (p->line_n && !p->line_long) take_line(p, p->line, p->line_n);
    p->line_n = 0;
    if (p->oom) return false;
    if (p->n) qsort(p->calls, p->n, sizeof *p->calls, cmp_u64);
    size_t w = 0;
    for (size_t i = 0; i < p->n; i++)
        if (w == 0 || p->calls[w - 1] != p->calls[i]) p->calls[w++] = p->calls[i];
    p->n = w;
    return true;
}

static bool has(const uint64_t *a, size_t n, uint64_t v)
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (a[mid] < v) lo = mid + 1; else hi = mid;
    }
    return lo < n && a[lo] == v;
}

bool lotw_act_list_contains(const uint64_t *calls, size_t n, const char *call)
{
    if (!calls || !n || !call || !call[0]) return false;
    uint64_t v = lotw_act_pack(call);
    if (v && has(calls, n, v)) return true;
    // Base call: the longest '/'-part that holds a digit.
    const char *best = NULL;
    size_t best_n = 0;
    const char *s = call;
    while (*s) {
        const char *e = strchr(s, '/');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        bool digit = false;
        for (size_t i = 0; i < len; i++) if (isdigit((unsigned char)s[i])) digit = true;
        if (digit && len > best_n) { best = s; best_n = len; }
        if (!e) break;
        s = e + 1;
    }
    if (!best || best_n == strlen(call)) return false;
    uint64_t b = pack_n(best, best_n);
    return b && has(calls, n, b);
}

static int days_in_month(int y, int m)
{
    static const int D[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return D[m - 1];
}

int lotw_act_days_before(int y, int m, int d, int days)
{
    while (days-- > 0) {
        if (--d < 1) {
            if (--m < 1) { m = 12; y--; }
            d = days_in_month(y, m);
        }
    }
    return y * 10000 + m * 100 + d;
}
