#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

// Completed QSO record passed to adif_log_record().
typedef struct {
    const char *their_call;   // Their callsign (required)
    const char *my_call;      // Our callsign
    const char *my_grid;      // Our Maidenhead grid (4 or 6 char), may be NULL/empty
    const char *their_grid;   // Their grid (may be NULL/empty)
    uint32_t    freq_hz;      // VFO frequency in Hz
    const char *mode;         // "FT8"
    const char *rst_sent;     // Signal report sent (e.g. "-07" or "599")
    const char *rst_rcvd;     // Signal report received (e.g. "-10" or "599")
    time_t      qso_time;     // UTC unix timestamp at QSO completion
    // ARRL Field Day exchange (optional - NULL/empty when not a Field Day QSO).
    const char *my_arrl_class;    // our class, e.g. "16A"
    const char *my_arrl_section;  // our section, e.g. "EMA"
    const char *their_arrl_class; // their class, e.g. "3A"
    const char *their_arrl_section; // their section, e.g. "NNJ"
    // THEIR activation, when we are the chaser: the park/summit the station we
    // worked was activating. Written as SIG/SIG_INFO. NULL/empty for an
    // ordinary QSO. OUR OWN activation is NOT here on purpose - it comes from
    // settings inside adif_log_record(), so no caller can forget it.
    const char *their_sig;        // "POTA" / "SOTA"
    const char *their_sig_info;   // their reference, e.g. "DL-0123"
    // General contest exchange (any contest OTHER than ARRL Field Day, which
    // has its own dedicated class/section fields above and writes its own
    // CONTEST_ID - see adif_log_record()). NULL/empty for an ordinary QSO.
    const char *contest_name;     // CONTEST_ID, operator-set free text, e.g. "CQ WW CW"
    const char *stx_string;       // our sent exchange (e.g. a contest serial)
    const char *srx_string;       // their received exchange
    // What the operator was told on the air (Gyula HA3HZ, 2026-11-10): the
    // other operator's name, QTH and a free remark. NULL/empty = not written.
    // KEEP THEM SHORT - see ADIF_NAME_MAX below. Five readers hold a record
    // in a 512-byte buffer and adif_log_get_record() truncates without saying.
    const char *name;             // NAME
    const char *qth;              // QTH
    const char *comment;          // COMMENT
    // Their State/province as an ADIF STATE code ("NY", "ON", "01"). NULL =
    // ask the state hook below; nothing is written when neither has one.
    const char *their_state;
    // SUBMODE for a mode that has one the writer cannot derive ("OLIVIA 8/250",
    // F08). NULL = none.
    const char *submode;
} adif_qso_t;

// Where adif_log_record() gets STATE when the caller gave none: a callbook
// answer already held (net/state_lookup.c). Must not block or do network I/O.
// Returns true and writes the code when it has one.
typedef bool (*adif_state_fn)(const char *call, char *out, size_t out_sz);
void adif_log_set_state_hook(adif_state_fn fn);

// Byte caps for the three free-text fields, terminator included. Measured
// 2026-11-10: a plain record is 190 bytes; a contest QSO inside an activation
// that is also a chase reaches about 355. 24 + 24 + 60 and their tags add at
// most 134, which keeps the worst case under the 512-byte reader buffers
// (eQSL, LoTW, QRZ, the web editor, the Tab5 log viewer).
#define ADIF_NAME_MAX     25
#define ADIF_QTH_MAX      25
#define ADIF_COMMENT_MAX  61

// Mount SPIFFS and prepare the ADIF log file. Loads the worked-call cache.
// Call once at boot after NVS is initialised (does not depend on WiFi/CAT).
// ⛔ 0 IN EVERY RELEASE. 1 only for a bench build that tests the full-
// partition QSO path: it compiles webserver.c's spiffs_fill/spiffs_unfill.
#ifndef ADIF_BENCH_FILL
#define ADIF_BENCH_FILL 0
#endif

void adif_log_init(void);

// Append one completed QSO to the ADIF file.
// Thread-safe. Blocks briefly while writing (~1-2 ms on SPIFFS).
// Returns true only when the record is on flash. False means it was NOT
// logged (storage full or unavailable) and the operator has already been
// toasted - a caller must never report it as logged.
bool adif_log_record(const adif_qso_t *qso);

// Number of QSOs in the log (in-memory counter, no I/O).
int adif_log_count(void);

// Absolute path to the ADIF file on SPIFFS (e.g. "/spiffs/qso.adi").
const char *adif_log_file_path(void);

// True if `call` appears in any previously logged QSO (ANY band).
// Uses an in-memory (callsign, band) cache in PSRAM, loaded at init and grown
// on demand to hold a full SPIFFS log. O(n) linear scan over a uint32 hash,
// so a string is only compared on a hash hit.
bool adif_log_contains_call(const char *call);

// True if `call` was previously logged ON THE BAND that contains freq_hz.
// The same station on a different band is NOT "worked before" (it's a new
// band-slot), so the auto-answer worked-before filter uses this, not the
// any-band variant above. freq_hz is mapped to an ADIF band internally.
bool adif_log_contains_call_on_band(const char *call, uint32_t freq_hz);

// Worked pairs, read in pieces without holding the log lock for the whole
// table (issue 25 roster: award.c turns them into a DXCC index). Copies up to
// max pairs from index start and returns how many. *epoch changes whenever the
// table changed in any way other than an append - start again from 0 then.
// state/grid: the pair's STATE and 4-char GRIDSQUARE when its first record had them.
typedef struct { char call[16]; char band[6]; char state[4]; char grid[5]; } adif_worked_pair_t;
int adif_log_worked_snapshot(int start, adif_worked_pair_t *out, int max, uint32_t *epoch);

// Erase all logged QSOs and reset the worked-call cache.
void adif_log_clear(void);

// Delete the idx-th QSO record (0-based, log order) - rewrites the file
// without that line, decrements any QRZ/eQSL/LoTW upload cursor that had
// already advanced past it (they are counts into the record sequence, so
// later records would otherwise shift under them), and rebuilds the count +
// worked-call cache. Returns false if idx is out of range or I/O fails.
bool adif_log_delete_record(int idx);

// Delete every record want_gone() returns true for, in ONE file rewrite.
// Returns the number removed, or -1 on failure (log left untouched).
//
// ⛔ Use this for any multi-record delete. Looping adif_log_delete_record() is
// O(N²) - each call rewrites the whole file - and measured 0.25 deletions/s
// with 525 records, i.e. half an hour to clear 500 (#325).
// ⚠ Not for taskLVGL: one rewrite of a large log takes hundreds of ms.
int adif_log_delete_matching(bool (*want_gone)(int idx, const char *raw, void *ctx),
                             void *ctx);

// Replace, add or remove one field in one record. value NULL/"" removes the
// field, which is the honest representation of "never exchanged" - so an
// operator can get a report back to absent, not only to a different number.
// Does NOT touch upload cursors: the remote copy of an already-uploaded QSO is
// unchanged, and rewinding a cursor would re-upload the whole log.
bool adif_log_set_field(int idx, const char *field, const char *value);

// How many logged QSOs carry this MY_SIG_INFO - i.e. how many contacts the
// current activation has. POTA wants 10 for a valid activation, so this is the
// number an activator is actually counting in the field. One pass over the
// file; case-insensitive on the reference.
int adif_log_count_activation(const char *sig_info);

/* Write TODAY's contacts for one MY_SIG_INFO to their own file on the SD
 * card, named <REF>-<YYYYMMDD>.adi, and copy the full path into out_path.
 * Returns the number of records written, or -1 (no card, nothing matching,
 * or the write failed - no partial file is left behind).
 *
 * Called when an activation is stopped: an activator working two parks in a
 * day needs one file per park, and splitting the combined log afterwards is
 * work the device can do at the moment it has the answer.
 * ⚠ Does file I/O on both SPIFFS and FatFs - not for a fast path. */
int adif_log_export_activation(const char *sig_info, char *out_path, size_t out_sz);

/* #263 "check my log" - one pass over the file reporting what records are
 * missing. ONE walk, shared by GET /api/adif/check and the Tab5's Activation
 * modal: two walks is how two answers to "is my log ready" come to disagree.
 *
 * ⛔ It can only say records are not OBVIOUSLY incomplete - see adif_check.h.
 *
 * `activating` makes a record with no MY_SIG_INFO a problem; off for an
 * ordinary log, where its absence is correct. `problems` is filled with up to
 * `max_problems` entries (pass 0/NULL for counts only) - a list of 300
 * identical complaints is not more useful than 20. */
typedef struct {
    int      idx;               // record index in the file
    char     call[16];
    uint32_t flags;             // ADIF_CHK_* bitmask
} adif_log_problem_t;

typedef struct {
    int total;                  // records in the log
    int checked;                // records this pass looked at
    int with_problems;
    int listed;                 // how many landed in the caller's array
    uint32_t all_flags;         // union of every problem seen
} adif_log_check_t;

void adif_log_check(bool activating, adif_log_check_t *out,
                    adif_log_problem_t *problems, int max_problems);

// Read the idx-th completed QSO record (0-based, in log order) as a single
// ADIF line with no trailing newline. Returns false if idx is out of range
// or the file can't be read. out must be sized generously - a record line
// is normally well under 256 bytes.
bool adif_log_get_record(int idx, char *out, size_t out_sz);

// Extract an ADIF field value (<FIELD:len>value) from a single record line as
// returned by adif_log_get_record(). Returns false if the field is absent or
// doesn't fit in out_sz. The "<FIELD:" tag is '<'-anchored, so e.g. "CALL"
// never matches inside "STATION_CALLSIGN".
bool adif_log_extract_field(const char *line, const char *field,
                            char *out, size_t out_sz);

// Merge records from a raw ADIF file (any standard export - WSJT-X,
// ADIFMaster, or our own earlier "ADIF download") into the log. Normalises
// each pretty-printed multi-line record to our own one-line-per-record
// convention, skips a record already present (same CALL+QSO_DATE+TIME_ON -
// re-importing the same file twice is a no-op), and updates the count and
// worked-call cache exactly as adif_log_record() would. Does NOT touch
// upload cursors - the caller decides whether these are already-uploaded
// history or fresh records to send.
// Returns the number of records actually added (0 on an all-duplicate
// import), or -1 if the file could not be written at all.
int adif_log_import(const char *adif_text);

// What an import actually did. "added" alone cannot tell a caller whether an
// import of 0 means "every one of these was already logged" or "not one of them
// could be read", and reporting the first when the second happened is how a
// user ends up trusting a restore that never restored anything. The config
// import next door already carries a comment about exactly this mistake.
typedef struct {
    int found;      // blocks terminated by <EOR> seen in the input
    int added;      // written to the log
    int duplicate;  // already present (same CALL+QSO_DATE+TIME_ON)
    int unreadable; // no CALL, or too long for one record - could not be used
    int replaced;   // stale versions removed so a corrected record could land
                    // (update mode only; 0 for a plain add-only import)
} adif_import_result_t;

// As adif_log_import(), but also reports what happened to every record. *res is
// zeroed first and is filled in even when the return value is -1.
int adif_log_import_ex(const char *adif_text, adif_import_result_t *res);

// Import, and let an incoming record REPLACE the one already logged under the
// same CALL+QSO_DATE+TIME_ON instead of being counted as a duplicate.
//
// ⛔ WHY THIS EXISTS. Plain import deduplicates on exactly the three fields a
// correction does NOT change, so a record fixed in an external logger is by
// construction a "duplicate" and is skipped - the wrong version stays and the
// report says "duplicate", which reads like "already fine". Gyula HA3HZ hit
// this twice: first the restore direction did not exist at all, then it existed
// and silently refused his corrections ("The corrected file cannot be
// installed, the previous incorrect version remains"). An import that cannot
// carry a correction is not a way to fix a log.
//
// ⚠ Three consequences, all deliberate and all stated to the operator:
//  - The match key is CALL+QSO_DATE+TIME_ON, so those three can never be
//    corrected this way. A record with a wrong date is a different record.
//  - Replaced records move to the END of the file. Records are only ever
//    appended, so a rewrite in place would be new machinery for a cosmetic
//    property; the log viewer sorts on the columns anyway.
//  - Upload cursors step back past the removed records, so a corrected QSO is
//    sent to QRZ/eQSL/LoTW again. That is the right direction - the remote copy
//    is the one carrying the wrong grid - and all three dedupe server-side.
//
// Two passes, both O(N): one adif_log_delete_matching() rewrite to take the
// stale versions out (which is what keeps the cursors honest), then the normal
// append. Never loop a per-record delete here - see #325.
int adif_log_import_update(const char *adif_text, adif_import_result_t *res);

// Restore the QSO log from the copy the SD auto-archive already keeps on the
// card (/sdcard/qmx-panadapter/qso.adi). Same merge semantics as
// adif_log_import() - existing contacts are skipped, so running it twice is
// harmless - so this is a safe thing to offer as a plain button.
//
// This exists because the backup was previously one-way. Gyula HA3HZ lost his
// log to a clean reinstall with 432 QSOs mirrored on the card and no way to
// reach them without a PC; recovering it needed a file transfer, a browser and
// the knowledge that the file was there. A backup you cannot restore from the
// device is not a backup.
//
// Returns records added, -1 if the card could not be read (no card, no file, a
// read error), or -1 with res->found > 0 if the log could not be written.
int adif_log_import_from_sd(adif_import_result_t *res);

// ---- Older records on the SD card (docs/qso-log-rotation-design.md) -------
// adif_log_count() is the DEVICE log - every index above, and every upload
// cursor, refers to it. Records moved to the card are counted here.
int      adif_log_archived_count(void);
uint32_t adif_log_archive_bytes(void);   // the archive size this log owns; 0 = none

// Take over a card archive the operator placed there by hand, after they have
// said yes to the offer. Refuses if this log already owns an archive. Rewrites
// the log's header only - no record is copied into SPIFFS.
bool     adif_log_adopt_card_archive(uint32_t records, uint32_t bytes);
long     adif_log_records_bytes(void);   // device log size minus its header line
bool     adif_log_was_lost(void);        // log missing at boot on a unit that had one

// Held by the upload task for a whole batch: a rotation shifts every index.
void adif_log_upload_lock(void);
void adif_log_upload_unlock(void);

// sd_archive's task only, card mounted, in the boot burst:
// move the oldest records to arc_path once the log is over its cap. Returns
// records moved (0 also when there was nothing to do or it was refused).
int  adif_log_rotate(const char *arc_path);
// Load the card's worked-before index and add the archive's newer pairs.
void adif_log_worked_index_sync(const char *idx_path, const char *arc_path);
// Restore a log lost at boot from the card (outside the SD lock), or say once
// that there was no card to restore from.
void adif_log_restore_lost_from_sd(void);
void adif_log_report_lost_no_card(void);

// The ADIF BAND string this module would log for a frequency ("20M", "40M"...),
// or "" if it falls outside every known band. Exposed so callers comparing two
// frequencies "same band?" use the same table the log itself is written from -
// a private copy could disagree with the records it's reasoning about. Returns a
// pointer to static storage; do not free.
const char *adif_log_band_for_freq(uint32_t hz);

// R030. Calls cb(call, band) for every record in the DEVICE log whose
// CONTEST_ID is `contest` (and MODE is `mode`, when given). Returns how many.
// The card archive is read separately (adif_log_scan_contest_file). Used for
// the RTTY contest dupe list. Reads SPIFFS - LVGL task only
// at contest start, never per frame.
int adif_log_scan_contest(const char *contest, const char *mode,
                          void (*cb)(const char *call, const char *band, void *ctx), void *ctx);
// The same for any one-record-per-line ADIF file (the card archive).
int adif_log_scan_contest_file(const char *path, const char *contest, const char *mode,
                               void (*cb)(const char *call, const char *band, void *ctx), void *ctx);
