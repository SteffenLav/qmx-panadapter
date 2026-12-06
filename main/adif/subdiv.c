// State / province table and rules - see subdiv.h.
#include "subdiv.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

#include "subdiv_data.inc"

_Static_assert(SUBDIV_COUNT <= SUBDIV_MAX, "SUBDIV_MAX too small for the generated table");

int subdiv_count(void) { return SUBDIV_COUNT; }
uint32_t subdiv_table_id(void) { return SUBDIV_TABLE_ID; }

int subdiv_group_of_dxcc(uint16_t dxcc)
{
    switch (dxcc) {
    case 291: case 6: case 110: return 0;
    case 1:   return 1;
    case 150: return 2;
    case 339: return 3;
    case 54: case 15: return 4;
    case 318: return 5;
    case 50:  return 6;
    case 230: return 7;
    default:  return -1;
    }
}

const char *subdiv_group_name(int group)
{
    return group >= 0 && group < SUBDIV_GROUPS ? SUBDIV_GROUP_NAME[group] : "";
}

void subdiv_groups_format(uint8_t mask, char *out, size_t out_sz)
{
    if (!out || !out_sz) return;
    out[0] = '\0';
    size_t n = 0;
    for (int g = 0; g < SUBDIV_GROUPS; g++) {
        if (!(mask & (1u << g))) continue;
        size_t l = strlen(SUBDIV_GROUP_NAME[g]);
        if (n + (n ? 1 : 0) + l + 1 > out_sz) break;
        if (n) out[n++] = ',';
        memcpy(out + n, SUBDIV_GROUP_NAME[g], l + 1);
        n += l;
    }
}

uint8_t subdiv_groups_parse(const char *s)
{
    uint8_t mask = 0;
    while (s && *s) {
        char w[8];
        size_t n = 0;
        for (; *s && *s != ','; s++)
            if (!isspace((unsigned char)*s) && n < sizeof w - 1) w[n++] = (char)toupper((unsigned char)*s);
        w[n] = '\0';
        if (*s == ',') s++;
        for (int g = 0; g < SUBDIV_GROUPS; g++)
            if (strcmp(w, SUBDIV_GROUP_NAME[g]) == 0) mask |= (uint8_t)(1u << g);
    }
    return mask;
}

int subdiv_group_size(int group)
{
    int n = 0;
    for (int i = 0; i < SUBDIV_COUNT; i++) n += SUBDIV_TABLE[i].group == group;
    return n;
}

int subdiv_group(int idx)
{
    return idx >= 0 && idx < SUBDIV_COUNT ? SUBDIV_TABLE[idx].group : -1;
}

const char *subdiv_code(int idx)
{
    return idx >= 0 && idx < SUBDIV_COUNT ? SUBDIV_TABLE[idx].code : "";
}

const char *subdiv_name(int idx)
{
    return idx >= 0 && idx < SUBDIV_COUNT ? SUBDIV_TABLE[idx].name : "";
}

static int find(int group, const char *code)
{
    for (int i = 0; i < SUBDIV_COUNT; i++)
        if (SUBDIV_TABLE[i].group == group && strcmp(SUBDIV_TABLE[i].code, code) == 0)
            return i;
    return -1;
}

int subdiv_index(uint16_t dxcc, const char *code)
{
    int g = subdiv_group_of_dxcc(dxcc);
    if (g < 0 || !code) return -1;
    char c[8];
    size_t n = 0;
    for (const char *p = code; *p && n < sizeof c - 1; p++)
        if (!isspace((unsigned char)*p)) c[n++] = (char)toupper((unsigned char)*p);
    c[n] = '\0';
    if (n == 0) return -1;
    if (g == 3 && n == 1 && isdigit((unsigned char)c[0])) { c[1] = c[0]; c[0] = '0'; c[2] = '\0'; }
    if (g == 4) {
        // Merged into Irkutsk (2008) and Krasnoyarsk (2007); LoTW still files
        // old QSOs under the old codes.
        if (strcmp(c, "OB") == 0) strcpy(c, "IR");
        else if (strcmp(c, "TM") == 0) strcpy(c, "KK");
    }
    return find(g, c);
}

int subdiv_from_grid(uint16_t dxcc, const char *grid)
{
    int g = subdiv_group_of_dxcc(dxcc);
    if (g < 0 || !grid) return -1;
    int a = toupper((unsigned char)grid[0]) - 'A';
    int b = a >= 0 ? toupper((unsigned char)grid[1]) - 'A' : -1;
    if (a < 0 || a >= 18 || b < 0 || b >= 18 ||
        !isdigit((unsigned char)grid[2]) || !isdigit((unsigned char)grid[3])) return -1;
    unsigned key = (unsigned)(a * 18 + b) * 100 + (unsigned)(grid[2] - '0') * 10 + (unsigned)(grid[3] - '0');
    int lo = 0, hi = SUBDIV_GRIDS - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (SUBDIV_GRID_KEY[mid] == key) {
            int idx = SUBDIV_GRID_IDX[mid];
            // A square near the border can sit in another country's table;
            // it only counts for the entity the call belongs to.
            return SUBDIV_TABLE[idx].group == g ? idx : -1;
        }
        if (SUBDIV_GRID_KEY[mid] < key) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

// The call area digit, after a prefix of letters (and digits, as in "9A"), for
// a call with no "/" other than an all-letter suffix (/P, /M, /QRP).
static int area_digit(const char *call, char *prefix, size_t psz)
{
    char c[16];
    size_t n = 0;
    for (const char *p = call; *p && *p != '/' && n < sizeof c - 1; p++)
        c[n++] = (char)toupper((unsigned char)*p);
    c[n] = '\0';
    const char *slash = strchr(call, '/');
    if (slash) {
        for (const char *p = slash + 1; *p; p++)
            if (!isalpha((unsigned char)*p)) return -1;   // VE3/K1ABC, VE3ABC/7: no
    }
    // The digit is the last digit followed by a letter, i.e. the one before
    // the suffix (handles both "VE3ABC" and "VA2ABC").
    int at = -1;
    for (size_t i = 1; i + 1 < n; i++)
        if (isdigit((unsigned char)c[i]) && isalpha((unsigned char)c[i + 1])) at = (int)i;
    if (at < 1) return -1;
    size_t pl = (size_t)at < psz - 1 ? (size_t)at : psz - 1;
    memcpy(prefix, c, pl);
    prefix[pl] = '\0';
    return c[at] - '0';
}

int subdiv_from_call(uint16_t dxcc, const char *call)
{
    if (!call) return -1;
    char pfx[8];
    int d = area_digit(call, pfx, sizeof pfx);
    if (d < 0) return -1;
    if (dxcc == 1) {
        static const char *const CA_AREA[10] = {
            NULL, "NS", "QC", "ON", "MB", "SK", "AB", "BC", "NT", "NB" };
        const char *code;
        if (strcmp(pfx, "VO") == 0)      code = (d == 1 || d == 2) ? "NL" : NULL;
        else if (strcmp(pfx, "VY") == 0) code = d == 0 ? "NU" : d == 1 ? "YT" : d == 2 ? "PE" : NULL;
        else                             code = CA_AREA[d];
        return code ? find(1, code) : -1;
    }
    if (dxcc == 150) {
        static const char *const AU_AREA[10] = {
            NULL, "ACT", "NSW", "VIC", "QLD", "SA", "WA", "TAS", "NT", NULL };
        return AU_AREA[d] ? find(2, AU_AREA[d]) : -1;
    }
    if (dxcc == 318) {
        // China: the area digit plus the FIRST letter of the suffix select the
        // province (BG4ABC: area 4, "A" = Shanghai). Measured on a LoTW report
        // 2026-12-06: 68 of 71 confirmed STATEs right, the 3 wrong ones are
        // operators who moved and kept the call. 23 of the 31 provinces were in
        // that sample; AH FJ HE HI LN NM QH SN were not measured.
        typedef struct { char lo, hi; const char *code; } cn_t;
        static const cn_t CN[10][4] = {
            [1] = {{'A','Z',"BJ"}},
            [2] = {{'A','H',"HL"}, {'I','P',"JL"}, {'Q','X',"LN"}},
            [3] = {{'A','F',"TJ"}, {'G','L',"NM"}, {'M','R',"HE"}, {'S','X',"SX"}},
            [4] = {{'A','H',"SH"}, {'I','P',"SD"}, {'Q','X',"JS"}},
            [5] = {{'A','H',"ZJ"}, {'I','P',"JX"}, {'Q','X',"FJ"}},
            [6] = {{'A','H',"AH"}, {'I','P',"HA"}, {'Q','X',"HB"}},
            [7] = {{'A','H',"HN"}, {'I','P',"GD"}, {'Q','X',"GX"}, {'Y','Z',"HI"}},
            [8] = {{'A','F',"SC"}, {'G','L',"CQ"}, {'M','R',"GZ"}, {'S','X',"YN"}},
            [9] = {{'A','F',"SN"}, {'G','L',"GS"}, {'M','R',"NX"}, {'S','X',"QH"}},
            [0] = {{'A','F',"XJ"}, {'G','L',"XZ"}},
        };
        if (pfx[0] != 'B' || strlen(pfx) > 2) return -1;
        // The suffix's first letter follows the digit.
        const char *p = call;
        while (*p && !(*p >= '0' && *p <= '9')) p++;
        char s = *p ? (char)toupper((unsigned char)p[1]) : 0;
        for (int i = 0; i < 4 && CN[d][i].code; i++)
            if (s >= CN[d][i].lo && s <= CN[d][i].hi) return find(5, CN[d][i].code);
        return -1;
    }
    return -1;
}
