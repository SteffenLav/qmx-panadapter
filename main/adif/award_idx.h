// Worked / confirmed index per DXCC entity and band - issue 25 (roster), slice 1.
//
// Pure C, no ESP-IDF: it builds on the host (tools/award_host) so it is
// tested against real logs before it is flashed.
//
// One entry per DXCC entity number (0..AWARD_DXCC_MAX-1): a bitmask of bands
// worked and a bitmask of bands confirmed. 2 x 32 bits x 600 = 4.8 KB.
// "Mixed" (Dan AD8LV runs mix band only) is the OR of all bits, so a per-band
// award needs no second table.
//
// Fed from any ADIF text: the Tab5's own log (no DXCC or QSL fields - the
// entity comes from the prefix), a LoTW QSL report, or a Wavelog export.
//
// CONFIRMED means, by default, LoTW or paper QSL (Dan, 2026-11-25). eQSL is
// opt-in through the flags. A QSO is "confirmed" only from fields IN the
// record - the Tab5 never asks a service whether a QSO is confirmed.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AWARD_DXCC_MAX 600      // ADIF DXCC numbers run 0..522 (2026)

typedef struct {
    uint32_t wkd[AWARD_DXCC_MAX];   // bit = band index (award_band_index)
    uint32_t cfm[AWARD_DXCC_MAX];
} award_idx_t;

// Which received-QSL fields count as a confirmation.
#define AWARD_CFM_LOTW  0x01    // LOTW_QSL_RCVD = Y/V
#define AWARD_CFM_QSL   0x02    // QSL_RCVD = Y/V (paper; LoTW's own report also uses it)
#define AWARD_CFM_EQSL  0x04    // EQSL_QSL_RCVD = Y/V
#define AWARD_CFM_DEFAULT (AWARD_CFM_LOTW | AWARD_CFM_QSL)
// Not a confirmation rule: where the reference came from, kept in the saved
// header's flags so the roster can say "Wavelog" rather than "LoTW report".
#define AWARD_SRC_WAVELOG 0x100

typedef enum {
    AWARD_UNKNOWN = 0,   // no entity for this call (prefix not matched)
    AWARD_NEW,           // entity never worked (on this band, or at all)
    AWARD_WORKED,        // worked, not confirmed
    AWARD_CONFIRMED,
} award_state_t;

#define AWARD_BAND_ANY (-1)   // "Mixed": any band

// Band index (0..31) from an ADIF BAND value ("20m", "70CM"), or -1.
int award_band_index(const char *band);
// Band index from a frequency in MHz (ADIF FREQ), or -1.
int award_band_from_mhz(double mhz);
const char *award_band_name(int idx);

void award_idx_clear(award_idx_t *ix);

// One QSO. dxcc 0 = unknown (ignored). band -1 = unknown: counts for Mixed
// only, so it is stored on a reserved bit.
void award_idx_add(award_idx_t *ix, uint16_t dxcc, int band, bool confirmed);

typedef struct {
    int records;        // <EOR> seen
    int added;          // records with an entity
    int no_entity;      // no DXCC field and no prefix match
    int dxcc_field;     // entity from the record's own DXCC field
    int dxcc_prefix;    // entity from the callsign prefix
    int dxcc_disagree;  // record had DXCC AND the prefix gave a different one
    int confirmed;      // records that counted as confirmed
} award_parse_stats_t;

// Parse ADIF text (header optional, any field order, any tag case, records on
// one line or many) and add every record. cfm_flags: AWARD_CFM_*. stats may be
// NULL. Returns the number of records added.
//
// dxcc_for_call: how a record WITHOUT a DXCC field gets its entity. Passed in
// so the host harness can use the firmware's table and the firmware is not
// tied to one lookup.
typedef uint16_t (*award_dxcc_fn)(const char *call);
int award_idx_parse_adif(award_idx_t *ix, const char *text, size_t len,
                         unsigned cfm_flags, award_dxcc_fn dxcc_for_call,
                         award_parse_stats_t *stats);

// The same, for a file read in pieces (a LoTW report is several MB; the Tab5
// never holds it whole). stats is NOT cleared: it accumulates across pieces.
// *consumed = bytes up to and including the last <EOR> or <EOH>; the caller
// keeps text[*consumed..len) and puts it in front of the next piece, so a
// record split across two pieces is read once, whole. Returns records added.
int award_idx_parse_part(award_idx_t *ix, const char *text, size_t len,
                         unsigned cfm_flags, award_dxcc_fn dxcc_for_call,
                         award_parse_stats_t *stats, size_t *consumed);

// Merge src into dst (OR). Used to keep the reference log (LoTW, Wavelog) and
// the Tab5's own log in separate tables and query them as one.
void award_idx_merge(award_idx_t *dst, const award_idx_t *src);

award_state_t award_idx_state(const award_idx_t *ix, uint16_t dxcc, int band);

// Entity counts, for the summary line and for the host test against a
// reference count. band = AWARD_BAND_ANY for Mixed.
void award_idx_counts(const award_idx_t *ix, int band, int *worked, int *confirmed);
