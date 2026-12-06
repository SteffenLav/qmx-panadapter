#pragma once

#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Look up the DXCC entity name for a callsign by prefix match.
// Returns a pointer to a static string (the entity name) or NULL
// when no prefix in the built-in table matches. The returned
// pointer is valid for the lifetime of the program.
//
// Limitations:
//   - Built-in table covers ~190 of the ~340 DXCC entities, focused on
//     active HF prefixes. Rare entities will miss and return NULL.
//   - Slashed calls are reduced by dxcc_location_part() first.
//   - No date-range exceptions (e.g. former entities).
const char *dxcc_lookup(const char *callsign);
// Same, and *match_len = length of the prefix that matched (0 if none).
const char *dxcc_lookup_n(const char *callsign, int *match_len);
// True when some row of the table answers with exactly this name. country.c
// uses it so geo_coords.c's answer takes dxcc.c's spelling of the same entity.
bool dxcc_has_name(const char *name);

// Copy into out the part of a slashed callsign that names the station's
// location: "VP2V/WE9G" -> "VP2V", "G0XYZ/W3" -> "W3", "AD8LV/P" -> "AD8LV".
// An unslashed call is copied whole. The rule is written at the function
// (issue #32). geo_coords.c uses it too, so the country name, the map
// position and the CQ DX check can never pick different halves.
void dxcc_location_part(const char *callsign, char *out, size_t cap);

// Same lookup, returning a compact 3-letter code (ISO 3166-1 alpha-3 where
// the entity has one, a recognizable 3-letter tag otherwise) for the decode
// list's narrow CTY column. NULL if the callsign has no match.
const char *dxcc_lookup_alpha3(const char *callsign);

#ifdef __cplusplus
}
#endif
