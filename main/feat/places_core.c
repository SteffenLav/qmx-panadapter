#include "places_core.h"
#include <stdio.h>
#include <string.h>

#define HALF_DEG 0.99

const char *const places_cat_name[CAT_COUNT] = {
    "POTA", "WWFF", "SOTA", "GMA", "IOTA", "LLOTA", "ARLHS", "WCA",
    "WWBOTA", "BOTA", "MOTA", "Towers", "HOTA", "SIOTA", "PARC", "PPOTA", "BIWOTA", "Railways", "Toilets", "Other"
};
const char *const places_cat_word[CAT_COUNT] = {
    "Parks", "Nature", "Summits", "Mountains", "Islands", "Lakes", "Lights", "Castles",
    "Bunkers", "Beaches", "Mills", "", "History", "Silos", "Areas", "Towns", "Waterways", "", "", ""
};

static const char *const k_cat[CAT_COUNT] = {
    [CAT_POTA]   = "POTA",   [CAT_WWFF]   = "WWFF",   [CAT_SOTA]  = "SOTA",
    [CAT_GMA]    = "GMA",    [CAT_IOTA]   = "IOTA",   [CAT_LLOTA] = "LLOTA",
    [CAT_ARLHS]  = "ARLHS",  [CAT_WCA]    = "WCA",    [CAT_WWBOTA] = "WWBOTA",
    [CAT_BOTA]   = "BOTA",   [CAT_MOTA]   = "MOTA",   [CAT_TOWERS] = "Towers",
    [CAT_HOTA]   = "HOTA",   [CAT_SIOTA]  = "SIOTA",  [CAT_PARC]  = "PARC",   [CAT_PPOTA] = "PPOTA",
    [CAT_BIWOTA] = "BIWOTA", [CAT_RAILWAYS] = "Railways", [CAT_TOILETS] = "Toilets",
    [CAT_OTHER]  = "KRMNPA,SANPCPA,WZP,HEMA,WOTA,WVA,VCAN,DVI,"
                   "COTA,DCE,DFCF,DFH,WLA,IWI,BIWOTA,UKCOTA,"
                   "WLOTA,ILLW,WAIL,DFB,FEA,PFFP,"
                   "DIA,CIA,DIB,DIE,DIEI,IOCA,IIA,PIP,USI,SPI,RRA,"
                   "WAP,WHOTA,ZLOTA,WAO,AGS,DME,DRES,DRI,WXM",
};

int places_category(const char *sig)
{
    size_t n = strlen(sig);
    for (int c = 0; n && c < CAT_COUNT; c++) {
        for (const char *p = k_cat[c]; (p = strstr(p, sig)) != NULL; p += n)
            if ((p == k_cat[c] || p[-1] == ',') && (p[n] == ',' || p[n] == '\0')) return c;
    }
    return CAT_OTHER;
}

void places_all_sigs(char *out, size_t sz)
{
    size_t o = 0;
    if (sz) out[0] = '\0';
    for (int c = 0; c < CAT_COUNT && o < sz; c++)
        o += (size_t)snprintf(out + o, sz - o, "%s%s", c ? "," : "", k_cat[c]);
}

void places_bbox(double lat, double lon, char *out, size_t sz)
{
    double s = lat - HALF_DEG, n = lat + HALF_DEG;
    if (s < -90) s = -90;
    if (n > 90) n = 90;
    snprintf(out, sz, "%.2f,%.2f,%.2f,%.2f", lon - HALF_DEG, s, lon + HALF_DEG, n);
}

const char *places_compass(float deg)
{
    static const char *const k[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    int i = (int)((deg + 22.5f) / 45.0f);
    return k[((i % 8) + 8) % 8];
}

void places_insert(place_t *list, int *n, int cap, const place_t *p)
{
    int i = *n;
    while (i > 0 && list[i - 1].km > p->km) i--;
    if (i >= cap) return;
    int move = (*n < cap ? *n : cap - 1) - i;
    if (move > 0) memmove(&list[i + 1], &list[i], (size_t)move * sizeof *list);
    list[i] = *p;
    if (*n < cap) (*n)++;
}

void places_fold(char *dst, size_t sz, const char *utf8)
{
    static const struct { const char *in, *out; } k[] = {
        {"æ","ae"}, {"ø","oe"}, {"å","aa"}, {"Æ","Ae"}, {"Ø","Oe"}, {"Å","Aa"},
        {"ä","ae"}, {"ö","oe"}, {"ü","ue"}, {"Ä","Ae"}, {"Ö","Oe"}, {"Ü","Ue"},
        {"é","e"}, {"è","e"}, {"á","a"}, {"í","i"}, {"ó","o"}, {"ú","u"},
        {"ñ","n"}, {"ç","c"}, {"ß","ss"},
    };
    size_t o = 0;
    if (!sz) return;
    while (*utf8 && o + 3 < sz) {
        unsigned char c = (unsigned char)*utf8;
        if (c < 0x80) { dst[o++] = *utf8++; continue; }
        size_t i = 0;
        for (; i < sizeof k / sizeof *k; i++)
            if (!strncmp(utf8, k[i].in, strlen(k[i].in))) break;
        if (i < sizeof k / sizeof *k) {
            for (const char *p = k[i].out; *p; p++) dst[o++] = *p;
            utf8 += strlen(k[i].in);
        } else {
            dst[o++] = '?';
            utf8++;
            while (((unsigned char)*utf8 & 0xC0) == 0x80) utf8++;
        }
    }
    dst[o] = '\0';
}

void json_split_init(json_split_t *s, char *buf, size_t cap,
                     void (*cb)(const char *obj, void *arg), void *arg)
{
    memset(s, 0, sizeof *s);
    s->buf = buf; s->cap = cap; s->cb = cb; s->arg = arg;
}

static void keep(json_split_t *s, char c)
{
    if (s->len + 1 < s->cap) s->buf[s->len++] = c;
    else s->over = true;
}

void json_split_feed(json_split_t *s, const char *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char c = data[i];
        if (!s->depth) {                      // between objects
            if (c == '[' && !s->closed) s->array = true;
            else if (c == ']') s->closed = true;
            else if (c == '{' && s->array && !s->closed) {
                s->depth = 1; s->len = 0; s->over = false; keep(s, c);
            }
            continue;
        }
        keep(s, c);
        if (s->in_str) {
            if (s->esc) s->esc = false;
            else if (c == '\\') s->esc = true;
            else if (c == '"') s->in_str = false;
        } else if (c == '"') s->in_str = true;
        else if (c == '{') s->depth++;
        else if (c == '}' && --s->depth == 0 && !s->over) {
            s->buf[s->len] = '\0';
            s->cb(s->buf, s->arg);
        }
    }
}

bool json_split_done(const json_split_t *s) { return s->array && s->closed; }
