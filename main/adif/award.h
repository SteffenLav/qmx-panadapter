// DXCC worked / confirmed state for the FT8 roster - issue 25, slice 1.
//
// Two award_idx_t tables, queried as one:
//   * OWN: built from the Tab5's own worked-call cache (adif_log). Never
//     confirmed - the own log carries no QSL fields. Kept current in small
//     time-bounded steps (award_tick), never in one long pass.
//   * REF: from an uploaded LoTW QSL report or a Wavelog / logger export.
//     Saved to SPIFFS (7.3 KB + header), read back at boot. The upload is
//     parsed in pieces: the file itself is never stored.
// Both also hold worked / confirmed per State/province (subdiv.h).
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

// The roster tag for one decode row - ONE function for the Tab5 list and the
// web list, so the two screens cannot disagree about a station.
// band_mode false = Mixed. dial_hz = the band the row was HEARD on; 0 = unknown,
// which falls back to Mixed.
typedef enum {
    ROSTER_UNKNOWN = 0,     // no entity for the call: never judged, never hidden
    ROSTER_NEW_ENTITY,      // entity never worked on any band
    ROSTER_NEW_BAND,        // worked, but not on this band (band mode only)
    ROSTER_WORKED,          // worked, not confirmed (on this band in band mode)
    ROSTER_CONFIRMED,
} roster_tag_t;
// Does NOT advance the OWN table: call award_tick() once per redraw first.
// Returns ROSTER_UNKNOWN until the OWN table has caught up with the log.
roster_tag_t award_roster_tag(const char *call, uint32_t dial_hz, bool band_mode);
// The State/province tag for one decode row (subdiv.h), with the same meaning:
// NEW_ENTITY = a subdivision never worked, NEW_BAND = not on this band.
// sub_groups: bit g = chase subdivision group g (bit 0 = US). grid: the grid
// in the decode, "" if none. *sub_out (may be NULL) = the subdivision or -1.
// ROSTER_UNKNOWN when the group is not chased, the subdivision is not known
// (a callbook lookup is asked for then), OWN has not caught up, or the
// reference was saved without states (load it again).
roster_tag_t award_roster_sub_tag(const char *call, const char *grid, uint32_t dial_hz,
                                  bool band_mode, uint8_t sub_groups, int *sub_out);
// Called with a call whose subdivision is not known, from the roster path only
// (never from an import): the callbook lookup queues it. Must not block.
typedef void (*award_sub_want_fn)(uint16_t dxcc, const char *call);
void award_set_sub_want_hook(award_sub_want_fn fn);

// wanted: 0 = new entity / new band, 1 = anything not confirmed.
// UNKNOWN is always wanted: a station we cannot place is never hidden.
bool award_roster_wanted(roster_tag_t t, uint8_t wanted);
// The more wanted of two tags (NEW_ENTITY > NEW_BAND > WORKED > CONFIRMED);
// UNKNOWN gives way to the other. The COUNTRY cell's colour with a State.
roster_tag_t award_roster_more_wanted(roster_tag_t a, roster_tag_t b);
// "new", "band", "wkd", "cfm" or "" - the web list's field value.
const char *award_roster_tag_name(roster_tag_t t);

// The roster filters, applied by ONE function for the Tab5 list and the web
// list (slice 2). Callers exempt the QSO partner and anyone calling us first.
typedef struct {
    bool    only_wanted;   // hide what is not wanted
    uint8_t wanted;        // 0 new entity / new band, 1 not confirmed
    bool    band_mode;     // Count: This band
    bool    new_calls;     // a call never worked on any band is also wanted
    bool    lotw_only;     // hide calls with no LoTW upload in 183 days -
                           // except a new entity / new band (DXpeditions)
    uint8_t sub_groups;    // States: bit g = a wanted subdivision of group g
                           // is wanted too (same Wanted / Count rules); 0 = off
} roster_filter_t;
// dial_hz = the band the row was heard on (0 = unknown). Never hides on what
// is not known: no entity, OWN not caught up, LoTW list not loaded.
// grid = the grid in the decode ("" or NULL if none), for the States rule.
// A station whose subdivision is not known is judged on its entity alone.
bool award_roster_shown(const char *call, const char *grid, uint32_t dial_hz,
                        const roster_filter_t *f);

// "CQ only" with "RR73 as CQ": a CQ, or - when rr73_as_cq - a sign-off
// "DEST SRC RR73|RRR|73", which says SRC is free again (Dan's GridTracker
// setting). The row's call is SRC: ft8_screen_extract_call() keys by sender.
bool award_roster_calling(const char *text, bool rr73_as_cq);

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
    bool     ref_has_sub;      // reference carries states (saved by this table)
    int      sub_worked[SUBDIV_GROUPS], sub_confirmed[SUBDIV_GROUPS];  // merged
    int      ref_sub_state;    // reference records whose STATE gave the subdivision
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
