#include <stdint.h>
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

bool places_area_name(const char *grid, char *out, size_t sz)
{
    if (!grid || sz < 7) return false;
    size_t n = 0;
    for (const char *c = grid; *c && n < 6; c++, n++) {
        if (!((*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z'))) return false;
        out[n] = (char)((*c >= 'a' && *c <= 'z') ? *c - 32 : *c);
    }
    out[n] = '\0';
    return n >= 4;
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

// One UTF-8 code point; a stray byte counts as itself (Latin-1).
static uint32_t next_cp(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    int n = p[0] >= 0xF0 ? 3 : p[0] >= 0xE0 ? 2 : p[0] >= 0xC0 ? 1 : 0;
    uint32_t cp = n ? p[0] & (0x3F >> n) : p[0];
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *s += 1; return p[0]; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *s += n + 1;
    return cp;
}

// The byte a code point stood for before a second UTF-8 encoding (the data was
// read as Latin-1 or Windows-1252), or -1 if it cannot be a continuation byte.
static int second_byte(uint32_t cp)
{
    if (cp >= 0x80 && cp <= 0xBF) return (int)cp;
    static const uint16_t w[32] = {   // Windows-1252 0x80..0x9F
        0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
        0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };
    for (int i = 0; i < 32; i++)
        if (w[i] && w[i] == cp) return 0x80 + i;
    return -1;
}

void places_fold(char *dst, size_t sz, const char *utf8)
{
    // Letters outside the font (ASCII and Latin-1), written without the accent.
    static const struct { uint16_t cp; char out; } k[] = {
        {0x0101,'a'}, {0x0103,'a'}, {0x0105,'a'}, {0x0107,'c'}, {0x010C,'C'}, {0x010D,'c'},
        {0x010F,'d'}, {0x0111,'d'}, {0x0113,'e'}, {0x0119,'e'}, {0x011B,'e'}, {0x011F,'g'},
        {0x012B,'i'}, {0x0130,'I'}, {0x0131,'i'}, {0x0141,'L'}, {0x0142,'l'}, {0x0144,'n'},
        {0x0148,'n'}, {0x014D,'o'}, {0x0151,'o'}, {0x0159,'r'}, {0x0158,'R'}, {0x015A,'S'},
        {0x015B,'s'}, {0x015F,'s'}, {0x0160,'S'}, {0x0161,'s'}, {0x0165,'t'}, {0x016B,'u'},
        {0x016F,'u'}, {0x0171,'u'}, {0x017A,'z'}, {0x017B,'Z'}, {0x017C,'z'}, {0x017D,'Z'},
        {0x017E,'z'}, {0x0219,'s'}, {0x021B,'t'}, {0x2013,'-'}, {0x2014,'-'}, {0x2018,'\''},
        {0x2019,'\''}, {0x201C,'"'}, {0x201D,'"'},
    };
    size_t o = 0;
    if (!sz) return;
    while (*utf8 && o + 3 < sz) {
        uint32_t cp = next_cp(&utf8);
        if (cp >= 0xC2 && cp <= 0xC5 && *utf8) {   // encoded twice ("HÃ¸" for "Hø")
            const char *peek = utf8;
            int b = second_byte(next_cp(&peek));
            if (b >= 0) { cp = ((cp & 0x1F) << 6) | (uint32_t)(b & 0x3F); utf8 = peek; }
        }
        if (cp < 0x80) { dst[o++] = (char)cp; continue; }
        if (cp >= 0xA0 && cp <= 0xFF) {
            dst[o++] = (char)(0xC0 | (cp >> 6));
            dst[o++] = (char)(0x80 | (cp & 0x3F));
            continue;
        }
        char out = '?';
        for (size_t i = 0; i < sizeof k / sizeof *k; i++)
            if (k[i].cp == cp) out = k[i].out;
        dst[o++] = out;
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
