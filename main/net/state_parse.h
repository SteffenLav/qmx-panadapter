// Parsers for the State/province callbook answers (net/state_lookup.c).
// Pure C, no ESP-IDF: tested on the host (tools/state_host).
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    SP_RETRY = -1,   // not an answer (UPDATING, truncated, garbage): ask again later
    SP_NONE  = 0,    // an answer, but no state in it (INVALID call, no address)
    SP_FOUND = 1,
} sp_result_t;

// callook.info /CALL/json. The state is the "ST" in address.line2
// ("NEWINGTON, CT 06111"); there is no state field of its own.
sp_result_t state_parse_callook(const char *json, char *st, size_t st_sz);

// The text of the first <tag>...</tag> in a flat XML answer (HamQTH).
bool state_parse_xml_tag(const char *xml, const char *tag, char *out, size_t out_sz);
