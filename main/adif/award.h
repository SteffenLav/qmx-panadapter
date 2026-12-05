// DXCC worked / confirmed state for the FT8 roster - issue 25, slice 1.
//
// Two award_idx_t tables, queried as one:
//   * OWN: built from the Tab5's own worked-call cache (adif_log). Never
//     confirmed - the own log carries no QSL fields. Kept current in small
//     time-bounded steps (award_tick), never in one long pass.
//   * REF: from an uploaded LoTW QSL report or a Wavelog / logger export.
//     Saved to SPIFFS (4.8 KB + header), read back at boot. The upload is
//     parsed in pieces: the file itself is never stored.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "award_idx.h"

void award_init(void);

// Fold new pairs of the own log into the OWN table, for at most budget_us.
// Returns true when the OWN table is caught up with the log.
bool award_tick(int64_t budget_us);

// Band index for a dial frequency (Hz), or AWARD_BAND_ANY when unknown.
int award_band_for_hz(uint32_t hz);

// State of the call's entity: REF and OWN merged. band = AWARD_BAND_ANY for
// Mixed. Runs a short award_tick() first, so the OWN table catches up while
// the roster is on screen. *dxcc_out (may be NULL) = entity, 0 if unknown.
award_state_t award_state_for_call(const char *call, int band, uint16_t *dxcc_out);

typedef struct {
    bool     own_ready;        // OWN caught up with the log
    int      own_pairs;        // pairs folded into OWN so far
    bool     ref_loaded;
    uint32_t ref_flags;        // AWARD_CFM_* used for the reference
    int      ref_records;
    int      ref_added;
    int      ref_confirmed;    // records that counted as confirmed
    int64_t  ref_time;         // unix time of the import, 0 unknown
    int      worked, confirmed;          // merged, for the band asked
    int      ref_worked, ref_confirmed_e; // reference alone, same band
} award_summary_t;
void award_summary(int band, award_summary_t *out);

// Reference import, in pieces (one HTTP body). begin -> feed* -> end.
// feed returns false when one record is larger than the window (not ADIF).
// end parses the last piece, saves the table and makes it live; on failure the
// previous reference stays. abort drops an import that was begun.
typedef struct award_import award_import_t;
award_import_t *award_import_begin(unsigned cfm_flags);
bool award_import_feed(award_import_t *im, const char *data, size_t n);
bool award_import_end(award_import_t *im, award_parse_stats_t *stats, char *err, size_t err_sz);
void award_import_abort(award_import_t *im);

// Forget the reference (deletes the file).
void award_ref_clear(void);
