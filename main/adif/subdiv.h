// State / province ("primary administrative subdivision") - issue 25 roster.
//
// Pure C, no ESP-IDF: tested on the host (tools/subdiv) against a LoTW report.
//
// The roster tracks the subdivisions of eight groups, with their ADIF codes:
//   US (291 + Alaska 6 + Hawaii 110: 51 for WAS + DC), CA, AU, JA, RU (54 + 15
//   as one group), CN, MX, DE.
// Index = row of the generated table (subdiv_data.inc), 0..SUBDIV_COUNT-1.
//
// Where a subdivision comes from, best first:
//   1. the STATE field of a logged or confirmed QSO;
//   2. the call, where the call area IS the subdivision (Canada, Australia);
//   3. a 4-character grid that lies in one subdivision only (US, CA, AU, MX, DE);
//   4. a callbook lookup (net/state_lookup.c).
// Every function answers -1 rather than guess.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define SUBDIV_GROUPS 8
#define SUBDIV_MAX    320    // array size for per-subdivision tables; >= SUBDIV_COUNT

typedef struct {
    uint8_t     group;       // 0..SUBDIV_GROUPS-1
    uint16_t    dxcc;        // the entity ADIF lists the code under
    char        code[4];     // ADIF STATE value, e.g. "NY", "CMX", "01"
    const char *name;
} subdiv_row_t;

int         subdiv_count(void);
uint32_t    subdiv_table_id(void);       // changes when the table changes

// Group of a DXCC entity, or -1 when the roster tracks none for it.
int         subdiv_group_of_dxcc(uint16_t dxcc);
const char *subdiv_group_name(int group);        // "US", "CA", ...
int         subdiv_group_size(int group);

int         subdiv_group(int idx);
const char *subdiv_code(int idx);                // "" for a bad index
const char *subdiv_name(int idx);

// From an ADIF STATE value. Case and blanks ignored; "1" reads as Japan "01";
// two merged Russian regions LoTW still sends (OB, TM) read as their new ones.
int         subdiv_index(uint16_t dxcc, const char *code);

// From a grid (4 characters or more; only the first 4 are used).
int         subdiv_from_grid(uint16_t dxcc, const char *grid);

// From the call, where the call area decides it (Canada, Australia, China).
int         subdiv_from_call(uint16_t dxcc, const char *call);

// A group mask (bit g = group g) as "US,CA" and back, for the config file.
// Parse ignores case, blanks and unknown names; "" or "none" is 0.
void        subdiv_groups_format(uint8_t mask, char *out, size_t out_sz);
uint8_t     subdiv_groups_parse(const char *s);
