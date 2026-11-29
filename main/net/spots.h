#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

// Live spots on the spectrum: stations currently on the air, drawn at their
// frequency under the trace so you can see who is where without leaving the
// radio.
//
// Source-agnostic by design. POTA (api.pota.app, a plain JSON GET) is the
// first source; the display layer never has to know where a spot came from,
// so a misbehaving source can be dropped without losing the feature.
//
// ⭐ 2026-11-06: RBN and the DX cluster moved OFF their own persistent telnet
// sockets (the old net/rbn.c and net/dxcluster.c, now deleted) and onto
// periodic HTTP polls of spothole.app, same as SOTA already did - one fewer
// class of fragile long-lived connection on this board's WiFi link, and one
// server (politely polled, see spots.c) instead of three. Both still publish
// into this same store under their own spot_source_t; nothing downstream of
// spots_get()/spots_get_in_range() changed. The one capability lost: RBN's
// telnet feed carried a per-spot dB SNR, which spothole's API does not expose
// at all (no field for it, anywhere) - every RBN/cluster spot through here
// now has no usable signal strength. If that turns out to matter more than
// expected, net/rbn.c's telnet client is still in git history to bring back
// for self-spotting alone (see spot_t.rbn_confirmed's old comment and
// rbn_self_spot_t below) while leaving the general lane on spothole.
//
// Threading: one background fetch task (PSRAM stack, low priority) owns the
// network side and publishes into a mutex-protected store. The UI reads a
// snapshot from the LVGL thread and never blocks on the network.

typedef enum {
    SPOT_SRC_POTA = 0,
    SPOT_SRC_RBN,
    SPOT_SRC_CLUSTER,   // human DX-cluster spots - the only source of PHONE
    SPOT_SRC_SOTA,      // SOTA summit activations, via spothole.app
} spot_source_t;

typedef enum {
    SPOT_MODE_OTHER = 0,
    SPOT_MODE_CW,
    SPOT_MODE_SSB,
    SPOT_MODE_DIGI,      // FT8/FT4/digital
} spot_mode_t;

// Both widths below were measured against live feeds, and both were too small
// before 2026-08-10 - silently, since a truncated callsign still draws and a
// truncated reference still logs.
//
//   call: HB0/HB9BXQ/P is 12 characters, so it needs 13 bytes. A SOTA activator
//         working a summit in another DXCC routinely looks like this, and the
//         DX cluster has been able to produce such calls all along - this was
//         already truncating there, not just for SOTA.
//   ref:  a SOTA summit is association/region-number, up to EA1/AT-125 = 10
//         characters, needing 11. At ref[10] that logged EA1/AT-12, i.e. a
//         DIFFERENT summit - the one failure mode worth widening for.
//
// Sized with a little headroom rather than exactly, since the cost is 8 bytes
// per entry in a 200-entry PSRAM table.
typedef struct {
    char          call[16];   // the station on the air
    char          ref[12];    // POTA park ("US-1211") or SOTA summit ("G/LD-049"), "" if none
    uint32_t      freq_hz;
    spot_mode_t   mode;
    spot_source_t source;
    int64_t       heard_unix; // when it was spotted (UTC seconds)
    // Set on an ACTIVATION spot (POTA/SOTA) when the RBN independently heard
    // the same callsign on the same frequency. Two different things are true
    // of such a spot: it is not a duplicate to be drawn twice, and it is
    // corroborated - somebody's receiver actually copied it just now, rather
    // than it being a self-spot typed in an hour ago. Set by the read path,
    // never by a producer; see spots_get_in_range().
    bool          rbn_confirmed;
    // The feed said "RTTY" (R006). mode stays SPOT_MODE_DIGI, so every
    // existing filter is unchanged; the RTTY page keeps only these.
    bool          rtty;

    // Real position, when the source feed happens to carry one - POTA and
    // SOTA do (see parse_pota()/parse_sota() in spots.c), RBN and the DX
    // cluster do not and leave has_pos false here (see net/rbn.c's own
    // self-spot store instead, which DOES resolve a position - that is a
    // different, much smaller set of callsigns: whoever heard US, not every
    // station in the lane). Nothing currently reads this field - it is free
    // to populate (POTA/SOTA already send it in the feed, no lookup needed)
    // and here for whenever the spot lane or a future feature wants it.
    float         lat, lon;
    bool          has_pos;
} spot_t;

// Headroom, not a measurement: the live POTA feed returned 94 spots one day and
// 96 the next, and the first cap here WAS 96 - i.e. it was already silently
// truncating on day two. RBN is meant to feed the same store later, so this has
// to hold both sources at once. At ~48 bytes per entry the whole table is under
// 10 KB of PSRAM, so there is no reason to run it tight.
#define SPOTS_MAX 200

/* How long a spot lives with no fresher report: the store drops it, a fetch
 * does not take it in, and both lanes (spots_lane.c and the web page's
 * SPOT_GONE_S) fade it out by then. ONE number for all of them, so the Tab5
 * and every other screen show the same lane. 10 minutes - operator, 2026-11-29,
 * after measuring 20 m: POTA/cluster 97 spots -> 31 left at 10 min (26 at 5,
 * 90 at the old 30), RBN unaffected. Was 1800 s. */
#define SPOT_MAX_AGE_S 600

// Start the background fetcher. Safe to call once at boot; does nothing until
// WiFi is up and the feature is enabled in settings.
void spots_init(void);

// Copy up to max spots into out, newest first. Returns the count written.
// Cheap and lock-bounded - safe from the LVGL thread.
int  spots_get(spot_t *out, int max);

// Copy only the spots whose frequency falls inside [lo_hz, hi_hz] - what the
// spectrum lane needs. Newest first, so a caller that runs out of label room
// keeps the freshest.
int  spots_get_in_range(spot_t *out, int max, uint32_t lo_hz, uint32_t hi_hz);

// As spots_get_in_range, but bounded by wait_ms on the store lock and returning
// -1 (not 0) when the lock could not be taken. The LVGL thread uses this: a
// missed refresh should leave the previous picture on screen, whereas a 0 would
// blank the lane for a tick. Never wait long here - a stalled LVGL thread is a
// dropped display frame.
int  spots_get_in_range_wait(spot_t *out, int max, uint32_t lo_hz, uint32_t hi_hz,
                             int wait_ms);

// Bumped once per successful store replacement. Lets the UI decide whether
// anything actually changed without copying the table first.
uint32_t spots_version(void);

/* The radio's CAT mode string as the spot store classifies modes.
 *
 * Shared so the Tab5's lane and the web page's array are filtered by ONE rule.
 * It lived privately in spots_lane.c, and the browser therefore had no filter at
 * all: with "Mode filter the spots" on, the Tab5 dropped every spot that was not
 * your mode while the page still drew all of them, so the two screens showed
 * visibly different lanes from the same setting (operator, 2026-09-07).
 *
 * Returns SPOT_MODE_OTHER for anything unrecognised, which the filter reads as
 * "do not filter" - failing OPEN on purpose. A mode we do not know about should
 * show you every spot, not hide the band. */
spot_mode_t spot_mode_from_cat(const char *cat_mode);

// Replace every spot belonging to `src` with `list`, leaving the other sources'
// entries alone. This is how a second producer joins the store: POTA and RBN
// each own their slice and neither can wipe the other's. `list` must not point
// into the store itself.
void spots_publish(spot_source_t src, const spot_t *list, int n);

// Seconds since the last successful fetch, or -1 if none yet. Drives the
// "spots are stale" state in the UI.
int  spots_age_s(void);

// Look up the park/summit reference a station was spotted activating, so a
// completed QSO can be logged as a chase (ADIF SIG/SIG_INFO). Matches on
// callsign and, if freq_hz is non-zero, requires the spot to be within the
// same duplicate tolerance used for collapsing the lane - a station spotted
// on 40 m says nothing about a contact made on 20 m.
//
// Returns true and fills ref_out (+ sig_out with "POTA"/"SOTA") only for a
// source that actually carries a reference; an RBN spot never does. Deliberately
// a lookup at QSO time rather than something cached per decode: the reference
// has to be right in the log, and the spot may have aged out by the time the
// contact completes - so the caller resolves it while the contact is fresh.
bool spots_activation_for_call(const char *call, uint32_t freq_hz,
                               char *sig_out, size_t sig_sz,
                               char *ref_out, size_t ref_sz);

// True when ANY source (POTA, RBN, DX cluster) is enabled. The display gates on
// this rather than on spots_en, so no single source checkbox silently blanks
// the lane for the others.
bool spots_any_source_enabled(void);

// Ask for a refresh now (e.g. the operator just enabled the feature or
// changed band). Coalesced with the periodic cycle.
void spots_request_refresh(void);

/* ---- the spot the operator last chose to work -------------------------
 *
 * Tapping a callsign in the spots lane tunes the radio AND sets the mode, so
 * from that moment the device knows who is being worked - but nothing kept it,
 * and the manual log window went on asking the operator to type a callsign
 * that was on screen a second earlier (operator, 2026-10-27).
 *
 * ⚠ THE DIAL IS THE EXPIRY, NOT A TIMER. spots_last_pick() answers only while
 * the radio is still within `tol_hz` of where the tap put it. Turn the dial
 * away and the pick stops being the station you are working, however recent it
 * was - which is exactly the case where pre-filling a callsign would put the
 * wrong one in the log. `max_age_s` is a second bound for the operator who
 * leaves the radio parked on a frequency all afternoon.
 */
void spots_note_pick(const char *call, uint8_t mode, uint32_t freq_hz);

/* Fills call_out and *mode_out from the last pick and returns true, or returns
 * false and empties call_out. Pass 0 for either bound to skip that check. */
bool spots_last_pick(char *call_out, size_t call_sz, uint8_t *mode_out,
                     uint32_t dial_hz, uint32_t tol_hz, int max_age_s);

/* Forget it - the operator has logged this contact, so the next one starts
 * from an empty field rather than re-offering a station already in the log. */
void spots_clear_pick(void);

/* ---- RBN self-spotting (ui/spot_map_view.c) ----------------------------
 *
 * Moved here from the deleted net/rbn.c 2026-11-06 - same names, same
 * contract, so spot_map_view.c needed only an #include change. Originally
 * "the SAME feed also tells us who is HEARING us" (the live telnet stream
 * spotted our own CQ like any other station's); now a second, separate
 * spothole.app query (?dx_call_includes=<our call>, source=RBN), fetched by
 * the same task as the general RBN/cluster lane. Gated on the SAME rbn_en
 * toggle the lane uses - the operator asking for RBN is asking to be seen by
 * it too, not two separate switches for one feed.
 *
 * ⛔ NO SNR HERE ANY MORE - spothole's API has no dB field, full stop (see
 * spots.h's own header comment). Every entry's snr_db is 0, not a real
 * measurement; the SelfSpotter map's SNR column will read 0 for all of them.
 */
typedef struct {
    char     skimmer[16];   // the station that heard us
    uint32_t freq_hz;
    int      snr_db;        // always 0 now - spothole has no SNR field (see above)
    int64_t  heard_unix;
    float    lat, lon;
    bool     has_pos;
} rbn_self_spot_t;

// Copies up to max entries, in no particular order. Returns the count copied.
int rbn_self_spots_get(rbn_self_spot_t *out, int max);

// Manual Flush (ui/spot_map_view.c's sidebar button). New self-spots keep
// arriving afterward as normal.
void rbn_self_spots_clear(void);

/* ---- scheduled events (T116) ------------------------------------------
 *
 * ⭐ ONE ENDPOINT ANSWERS BOTH QUESTIONS. spothole's /alerts aggregates the
 * ?OTA schedules (POTA, SOTA, WWFF, BOTA, WOTA) AND the contest calendars
 * (WA7BNM, RSGB HF, RSGB VHF) and NG3K's DXpeditions - checked against its own
 * /options alert_providers list, not assumed. So "what activations are coming
 * up" and "what contest is on tonight" are the same fetch.
 *
 * ⚠ FETCHED ON DEMAND, NEVER POLLED. The spots feeds run for ever and their
 * cost is already measured and argued about in spots.c; this is a pane the
 * operator opens occasionally, and a schedule that changes over hours does not
 * deserve a standing fetch on a goodwill server or on the SDIO link. Opening
 * the pane requests one if the data is older than SCHED_TTL_S.
 */
#define SCHED_MAX     40
#define SCHED_TTL_S   900          /* 15 min - a calendar does not move faster */

typedef struct {
    char    what[44];     /* contest name, or the activator's callsign */
    char    ref[16];      /* activation reference, "" for a contest */
    char    src[18];      /* "POTA", "SOTA", "WA7BNM Contest Calendar", ... */
    int64_t start_unix;   /* 0 when the feed gave no usable time */
    int64_t end_unix;
    bool    is_contest;
} sched_event_t;

/* Ask for a refresh. Returns false when one is pointless (no WiFi). The fetch
 * happens on the spots task - never on the caller's - so this returns at once
 * and the pane redraws when sched_events_version() changes. */
bool sched_events_request(bool force);

/* Copy up to `max` events, soonest first, already filtered to those that have
 * not ended. Returns how many were written. */
int  sched_events_get(sched_event_t *out, int max);

/* The feed's source name, shortened for a column ("WA7BNM Contest Calendar"
 * -> "WA7BNM"). Returns a pointer into `src` or a literal - never allocates. */
const char *sched_src_short(const char *src);

/* Bumped on every successful fetch, so a pane can tell "nothing yet" from
 * "nothing scheduled". 0 = never fetched. */
uint32_t sched_events_version(void);

/* Seconds since the last SUCCESSFUL fetch, or -1 if there has never been one. */
int  sched_events_age_s(void);

/* True while a fetch is in flight, for a "checking..." line that is honest
 * about the difference between slow and empty. */
bool sched_events_busy(void);
