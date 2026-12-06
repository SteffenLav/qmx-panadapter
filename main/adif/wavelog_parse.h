// Streaming reader for Wavelog's POST /index.php/api/get_contacts_adif reply
// (issue 25, Dan AD8LV: the roster's confirmations pulled from his logbook).
//
// Pure C, no IDF: tools/wavelog_host tests it on the PC.
//
// The reply is one JSON object, in one of two shapes:
//   * output_format "json" with "fields" (newer Wavelog):
//       {"status":"successful",...,"qsos":[{"DXCC":"291","BAND":"20m",...},...]}
//     The server drops rows whose requested fields are all equal, so a whole
//     log comes back as a few thousand short rows.
//   * the ADIF shape - what a Wavelog that does not know output_format sends:
//       {"status":"successful",...,"adif":"<escaped ADIF text>"} or "adif":null
// Both become plain ADIF text handed to `sink` in pieces: each qsos row is
// written as one record "<DXCC:3>291<BAND:3>20m...<EOR>\n", and the adif
// string is un-escaped as it streams. The ADIF parser (award_idx.c) then
// reads either the same way. Values never need to be held whole: a 6 MB adif
// string costs no more memory than a 300-row reply.
//
// Errors arrive as {"status":"failed","reason":"..."}; status, reason and
// message are kept (first 95 chars) for the operator.
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef void (*wavelog_sink_fn)(void *ctx, const char *text, size_t n);

typedef struct {
    // caller sets
    wavelog_sink_fn sink;
    void *ctx;
    // results
    char status[16];
    char reason[96];         // "reason" (failure) or "message" (success)
    int  rows;               // qsos objects seen
    bool saw_qsos;           // a "qsos" array was present
    bool saw_adif;           // an "adif" string (not null) was present
    bool bad;                // not JSON of the expected shape
    // private
    int  depth;              // 0 outside the root object
    unsigned arr;            // bit d-1 set = the container at depth d is an array
    bool scalar;             // inside a bare number / null / true / false
    int  str;                // 0 none, 1 key, 2 value
    int  esc;                // 0, 1 after '\', 2..5 inside \uXXXX
    unsigned u;              // \u code being read
    unsigned hs;             // a high surrogate waiting for its low half, or 0
    int  role;               // what the current value is (see .c)
    int  in_qsos;            // depth of the qsos array, 0 if not in it
    char key[24];            // current key (truncated)
    int  klen;
    char val[64];            // current short value
    int  vlen;
    bool vtrunc;
    bool after_colon;        // the next token is a value
    char out[1024];          // pending sink text
    int  olen;
    char rec[512];           // the row being built
    int  rlen;
} wavelog_parse_t;

void wavelog_parse_begin(wavelog_parse_t *p, wavelog_sink_fn sink, void *ctx);
void wavelog_parse_feed(wavelog_parse_t *p, const char *data, size_t n);
// Flushes pending sink text. Returns false if the reply was not a complete
// JSON object.
bool wavelog_parse_end(wavelog_parse_t *p);
