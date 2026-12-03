#pragma once
#include <stdint.h>
#include <stdbool.h>

/* WSPR spot store - the data layer behind the Phase 3 UI.
 *
 * Deliberately NOT modelled on ft8_screen.c's call table, and the difference is
 * the protocol's, not a preference:
 *
 *   FT8's table is keyed by CALLSIGN and merged, because its list answers "who
 *   is on frequency right now" and a station heard five times is still one row.
 *
 *   A WSPR store is a LOG. Spots arrive in a burst every two minutes and the
 *   same station heard in six consecutive cycles at six different SNRs is the
 *   entire point - that sequence IS the propagation measurement. Merging it
 *   away would delete the information the mode exists to produce.
 *
 * So this is a ring of individual spots, newest first, never merged.
 *
 * ⛔ The backing store lives in PSRAM and callers must NOT put a snapshot on
 * the stack - the same rule ft8_screen.h carries, for the same reason (see the
 * v0.20.1 pounce crash: an 11 KB stack array on an LVGL callback). Use
 * wspr_spots_count() when only the number is wanted, and copy at most a screen
 * full when rendering.
 */

#define WSPR_SPOT_CALL_MAX  11   /* WSPR type-1 callsigns, plus room for NUL */
#define WSPR_SPOT_GRID_MAX   5   /* 4-character Maidenhead field + NUL */
#define WSPR_SPOT_CTY_MAX    4   /* DXCC alpha-3, as the FT8 list uses */
#define WSPR_SNR_UNKNOWN     (-32768)  /* see snr_db below */
#define WSPR_DRIFT_UNKNOWN   (-32768)  /* likewise - 0 Hz is a REAL reading */
#define WSPR_DT_UNKNOWN     ((int16_t)-32768)  /* dt not measured (pre-field spot) */
#define WSPR_SPOT_RING       256 /* ~8 cycles of a busy band, ~10 KB in PSRAM */

typedef struct {
    char     call[WSPR_SPOT_CALL_MAX];
    char     grid[WSPR_SPOT_GRID_MAX];
    char     cty[WSPR_SPOT_CTY_MAX];
    int64_t  cycle_utc;     /* start of the even minute this was heard in */
    float    freq_hz;       /* audio offset inside the 200 Hz window */
    /* WSPR_SNR_UNKNOWN until something actually measures it. NEVER a stand-in
     * value: this project deleted the ADIF "599" placeholder for exactly this
     * reason - an unmeasured number displayed as a measurement is a fabricated
     * one, and a missing field is honest where a wrong one is not. */
    int16_t  snr_db;
    /* km came from a COUNTRY CENTROID, not from the station's grid. Spots with
     * no grid used to show "--"; geo_coords can place the callsign's country,
     * which is worth having for sorting and a rough heading - but a whole
     * country collapses to one point (~2,000 km from either US coast), so the
     * view prefixes such a distance with "~". An unmarked estimate would be a
     * measurement we did not make, which is the rule that deleted the "599". */
    bool     km_approx;
    /* WSPR_DRIFT_UNKNOWN until measured. Note 0 is a genuine and common value -
     * fifty stations reported drift 0 for our own transmission - so a default of
     * 0 would be indistinguishable from a real clean reading. That is precisely
     * why it needs a sentinel rather than a "harmless" zero. */
    /* DT - how far into the two-minute cycle the transmission actually
     * started, in tenths of a second, signed (Samuel W7STF asked for it:
     * "is there a reason why you are not displaying the DT").
     *
     * The decoder already searches for this - it is `best_dt_samples` in
     * wspr_decode_result_t, the offset that best aligned the sync vector - it
     * simply was never carried out here. Nominal is +1.0 s, because a WSPR
     * transmission starts one second into its even minute; a value far from
     * that means the sender's clock is off, which is exactly what the column
     * is worth reading for.
     *
     * Tenths, not float: the struct sits in a 256-entry ring and one decimal
     * is all any WSPR tool shows. WSPR_DT_UNKNOWN for a spot that predates
     * this field, so an old spot cannot print a fabricated 0.0. */
    int16_t  dt_tenths;
    int16_t  drift_hz;
    int16_t  power_dbm;     /* as REPORTED by that station - never inferred */
    /* ⭐ THE DIAL THIS SPOT WAS HEARD ON. freq_hz above is only the audio offset
     * inside the 200 Hz window, so with band hopping on there was no way at all
     * to tell which band a spot came from - Roy KI0ER, 2026-08-31: "there's no
     * good way to know what band a particular spot came from."
     *
     * Not a band LABEL: the dial is the honest record and a label derives from
     * it, whereas "20m" throws away which WSPR sub-band it was and cannot be
     * re-derived. 0 means unknown - spots already in the ring when this landed
     * have no dial, and a blank is honest where a guess is not. */
    uint32_t dial_hz;
    int32_t  km;            /* -1 when the grid gives no answer */
    int16_t  bearing_deg;   /* -1 when unknown */
    /* Set once this spot has been accepted by wsprnet. Lives in the ring so a
     * failed upload is retried and Flush drops unsent spots with the list.
     * (It was also needed for the heard-twice gate, removed 2026-12-03.) */
    uint8_t  sent;
} wspr_spot_t;

void wspr_spots_init(void);

/* Add one spot. Called from the decode task, once per successful decode. */
void wspr_spots_add(const wspr_spot_t *spot);

/* Copy up to `max` spots, newest first, into `out`. Returns the number written.
 * Takes the mutex internally. */
int wspr_spots_get(wspr_spot_t *out, int max);

/* How many spots are held, without needing a snapshot buffer - so a caller on
 * taskLVGL that only wants a count never has to allocate one. */
int wspr_spots_count(void);

/* Spots ever ADDED, monotonic. ⛔ Use this, not wspr_spots_count(), to decide
 * whether a view needs repainting: the count saturates at WSPR_SPOT_RING and
 * then never changes again, which froze the Tab5 decode list for five hours of
 * an overnight run while the receiver was working perfectly. */
uint32_t wspr_spots_seq(void);

/* Distinct callsigns currently held. This is the number an operator actually
 * reads as "how am I doing" - 40 spots from 6 stations is a different night
 * from 40 spots from 40 stations. */
int wspr_spots_unique_calls(void);

/* The furthest station held, by km. Returns 0 if nothing has a distance yet.
 *
 * ⛔ AN ACCESSOR, NOT A SNAPSHOT, ON PURPOSE. The ring is 256 spots of 40
 * bytes; a caller on taskLVGL that copied it to find one maximum would put
 * 10 KB on a stack CLAUDE.md keeps a list of crashes for (the v0.20.1 pounce
 * crash was an 11 KB array on exactly that task). This walks under the mutex
 * and returns one struct. Same reasoning as wspr_spots_unique_calls(). */
int wspr_spots_best_dx(wspr_spot_t *out);

/* Distinct callsigns heard MORE THAN ONCE. Until 2026-12-03 this was the
 * wsprnet publication gate; it is now a statistic only, kept because /api/wspr
 * reports it as net.confirmed and forks read that field. */
int wspr_spots_repeat_calls(void);

void wspr_spots_clear(void);

/* ---- wsprnet upload support ------------------------------------------
 *
 * Spots not yet sent, newest first. EVERY decode is published, as WSJT-X does.
 *
 * Until 2026-12-03 a callsign had to be heard MORE THAN ONCE first, on the
 * argument that WSPR has no CRC and a false decode does not repeat. That cost
 * real reports - with band hopping about 75 % of them (Bryan N0LUF) - and the
 * argument applies to wsprd just as much, which publishes every decode.
 * MEASURED 2026-12-03 before the gate was removed: every one of 5568 on-air
 * decodes in bench1's capture (v1.12.4..v1.26.3, 340 call+grid pairs, 80 of
 * them heard only once) is a station wspr.live shows transmitting with that
 * call AND grid - 0 fabrications. The audit was mutation-tested (740UIU,
 * C28K and a real call with a wrong grid were all flagged). On host, under
 * 0-20 dB of added noise, wsprd and this decoder both produced 0 decodes
 * outside the clean-file truth; the one 'fabrication' on record, 5B4AHZ in
 * 260824_1914, is a real station (KM65 23 dBm, ~100 spotters per cycle).
 * The decoder's own guards (callsign shape, power <= 43 dBm, unmeasured SNR
 * or drift) still stand; those are what keep a fabrication off wsprnet now.
 *
 * Does NOT mark anything: a spot is only marked once the server has accepted
 * it, so a failed upload is retried rather than silently dropped. */
int wspr_spots_pending_upload(wspr_spot_t *out, int max);

/* Mark one spot sent, identified the way the uploader knows it. */
void wspr_spots_mark_sent(int64_t cycle_utc, const char *call);

