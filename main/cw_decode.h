// Decoded CW text from the QMX's OWN decoder, delivered over CAT.
//
// The radio already decodes CW in its microcontroller and will hand the text to
// a CAT host on request, so this costs the Tab5 no DSP at all - one more slot in
// a poll rotation that is already running. That matters here specifically:
// core 0 is the wall on this board (taskLVGL alone is 73.9% of it), and every
// previous attempt at doing audio work for CW ourselves ran into it. Suggested
// by Uwe DL8UG, who had already built it for himself.
//
// ⭐ `TB` is in the 1_03 CAT manual as well as 1_04, so this needs NO
// cat_qmx_fw_at_least() gate - unlike AM and SWR Tune. It works on the firmware
// people are already running.
//
// ⛔ THE RADIO'S BUFFER IS 40 CHARACTERS AND IT IS NOT CIRCULAR. The CAT manual
// is explicit: "When it fills up, it simply discards any new incoming
// characters." So TB; has to be polled at a steady cadence rather than read on
// demand - at 20 WPM the radio fills it in roughly 24 seconds, and text lost
// there is lost silently, with nothing in the response to say it happened.
//
// We do NOT enable the decoder over CAT. Its "Enable Rx"/"Enable Tx" parameters
// default to YES in the radio's own Decoder menu, so it is normally already on,
// and writing an MM path we have not verified against a radio is exactly the
// guessing CLAUDE.md keeps warning about.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Longest text one TB; response can carry (the radio's buffer is 40).
#define CW_DECODE_MAX_CHUNK 64

// ---- noise squelch ---------------------------------------------------------
//
// With no signal the radio's decoder chews on noise and emits a stream of E and
// T - "TTTTTTTTETTTTTTT" - because those are the two SHORTEST Morse symbols (a
// single dit and a single dah), so a random threshold crossing is far more
// likely to land on one of them than on anything longer. It is worst just after
// switching to CW, while the decoder's own amplitude tracking is still settling.
//
// So: hold a run of E/T back rather than printing it, and decide once something
// else arrives. A SHORT run was real text and is released intact; a long one was
// noise and is dropped. Spaces neither start nor break a run - noise produces
// plenty of them - but any other character ends it.
//
// ⭐ THE SAME VERDICT GOVERNS THE DECODER'S '*', and that is the whole point of
// routing both through one run counter. A SHORT run of '*' is the decoder
// losing a character inside real text, so ONE '*' is printed - the radio's own
// notation, which is what the operator reads on the QMX's LCD. A LONG run was
// the decoder chewing on noise and is dropped as before. So the screen stays
// consistent with the radio without taking back the 23.6%-of-everything flood
// that dropping '*' was measured to remove.
//
// This cannot make a wrong decision permanently: at most CW_SQUELCH_RUN
// characters are ever held, and a genuine "EEEE" (unusual in real CW) costs
// nothing but those characters.
#define CW_SQUELCH_RUN 5      // E/T in a row before a run is called noise
#define CW_SQUELCH_HOLD 24    // characters held while deciding

typedef struct {
    char pend[CW_SQUELCH_HOLD];
    int  n_pend;   // held, waiting on a verdict
    int  run;      // consecutive E/T AND '*' (may exceed CW_SQUELCH_RUN)
    int  emitted;  // anything released yet? - stops a leading space
    int  settled;  // last thing in was real text - only then may a stale E/T be released
} cw_squelch_t;

// Push one decoded character. Writes any characters that are now released to
// out and returns how many. PORTABLE; host-tested.
int cw_squelch_push(cw_squelch_t *st, char c, char *out, size_t out_sz);

// T141: force a release of whatever is pending, for a caller with its own
// clock to call once nothing new has arrived for a while - a real trailing
// E/T can otherwise sit unreleased forever on a band that goes quiet right
// behind it. Same run-length verdict cw_squelch_push would have applied: a
// short run is real text and comes out verbatim; a long run is still noise
// and is dropped. Writes to out (NUL-terminated) and returns how many
// characters were released. PORTABLE; host-tested.
int cw_squelch_flush_stale(cw_squelch_t *st, char *out, size_t out_sz);

// ---- speed estimate --------------------------------------------------------
//
// Words per minute from characters and elapsed time, on the PARIS convention of
// 5 characters to a word.
//
// ⚠ This is a THROUGHPUT figure, not the sender's keying speed. It counts the
// gaps between words and between overs, so it reads LOW during a real QSO and
// only approaches the true speed during continuous sending. A true keying speed
// needs element timing, and the radio hands us finished characters - the timing
// is gone by then. Returns 0 when there is not enough to say.
int cw_wpm_estimate(int chars, unsigned elapsed_ms);

// PORTABLE, no ESP dependencies, host-tested by test/cw_decode_harness.c.
//
// Parse a "TBtnns;" response. Writes the decoded characters to out (always
// NUL-terminated) and, if tx_pending is non-NULL, the 't' field: 0 means the
// radio is receiving, 1-9 means that many characters of a KY send remain.
//
// Returns the number of characters written, or -1 if resp is not a well-formed
// TB response. A well-formed response carrying no text returns 0 - that is the
// normal idle case, not an error.
int cw_decode_parse_tb(const char *resp, char *out, size_t out_sz, int *tx_pending);

// ---- the running text (ESP side) -------------------------------------------

// Allocate the scrollback ring. Safe to call more than once.
void cw_decode_init(void);

// Append one TB; response. Ignores a malformed one rather than polluting the
// text with it. Safe from the CAT poll task.
void cw_decode_feed(const char *resp);

// Copy the most recent characters into out (NUL-terminated) - what the
// panadapter's one-line strip shows. Returns the number of characters copied.
size_t cw_decode_tail(char *out, size_t out_sz);

// Copy the whole scrollback, oldest first - what the CW page shows.
size_t cw_decode_snapshot(char *out, size_t out_sz);

// Total characters ever decoded (after squelch). A cheap change-detector for a
// UI that only wants to repaint when something arrived.
unsigned cw_decode_total(void);

// ---- the one-line display ---------------------------------------------------
//
// A fixed grid of columns that WRAPS and overwrites itself, the way the QMX's
// own scroll line does, rather than scrolling text leftwards. Nothing moves, so
// a callsign you are half-way through reading stays where it is; only the
// oldest end is replaced.
//
// ⭐ It lives HERE rather than in the UI because BOTH screens draw it - the
// Tab5's panadapter and the browser's. Two copies of "where does the next
// character go" would drift the moment one of them changed, and the operator
// asked for them to be identical.
//
// 70 columns: what the Tab5 has left after the green "CW ~08wpm:" header at
// 15 px per character, ending clear of the watermark. The browser uses the same number so the
// two wrap in the same places.
//
// 71 until the header lost its space before "wpm" (operator, 2026-09-06). This
// is NOT a free choice: ui.c static-asserts that the header width and this add
// up to the 84 columns the display has, so narrowing the header WIDENS the
// line by the same column. That assert is what caught it.
// ⛔ 72 -> 70 on 2026-11-12: at 72 the line ran to x 1264, through the
// operator watermark at x 1251 (operator). The constraint is now that
// static assert in ui.c, against UI_WATERMARK_X - not "84 columns".
#define CW_LINE_COLS 70

/* FOUR display lines (Sam W7STF; two since 2026-09-07). Text fills the first, then
 * wraps DOWN to the second; when that is full it starts overwriting the first
 * again, exactly as the single line used to overwrite itself.
 *
 * So the grid is one buffer of CW_LINE_ROWS * CW_LINE_COLS and the write
 * position runs straight through it - the row boundary is not a special case,
 * which is what keeps the cursor, the two-column gap and the pass colouring
 * working across it without a second rule.
 *
 * ⛔ The SECOND line must be indented to the width of the "CW ~20wpm:" prefix
 * on the first, or the two grids do not line up and the wrap reads as a jump.
 * Both screens do that; see CW_PREFIX_COLS in ui.c and #cw-line in index.html. */
/* ✅ 2 -> 4 on 2026-10-15, Sam W7STF. Nothing else had to change: the grid is
 * one buffer, the write position runs straight through it, and both surfaces
 * now build their rows FROM this number rather than naming them - ui.c in one
 * loop, index.html from a rows-long template. Raising it again is this line.
 *
 * ⚠ THE STRIP GROWS UPWARD over the waterfall - the bottom edge, just above
 * the band plan, is fixed. Four rows cover about 66 px more of it than two. */
/* ⚠ 2026-10-17: this is now the MAXIMUM, not the count. How many are actually
 * in use is a setting - cw_decode_rows() below - and the buffer stays this
 * size whatever it says. Raising this line still raises the ceiling. */
#define CW_LINE_ROWS 4
#define CW_GRID_CELLS (CW_LINE_ROWS * CW_LINE_COLS)

// Copy the line as it should be DRAWN: the grid, with two blank columns laid
// over it at the write position. After the line has wrapped that gap is the
// only thing separating what has just been decoded from what is about to be
// overwritten. Always NUL-terminated; returns the number of columns written.
size_t cw_decode_line(char *out, size_t out_sz);

/* The TX mask for that same grid, cell for cell: 1 where the character was our
 * own transmission rather than something received. Sam W7STF (T06) asked for
 * transmitted morse in its own colour, and the radio already supplies the
 * answer - TB's t-field counts the characters of a KY send still to go, so a
 * response with t > 0 carries the QMX decoding its own keying.
 *
 * ⚠ Approximate at the seam by a character or two: the tail of a send can
 * arrive in the response where t has already reached 0, and reads as received.
 * Pass out_sz >= CW_GRID_CELLS; returns the number of cells written. */
size_t cw_decode_line_tx(uint8_t *out, size_t out_sz);

/* The write position within that line, in columns: everything BEFORE it was
 * written on the current pass, everything after it survives from the previous
 * one. Both screens colour the two runs differently so the boundary shows where
 * the text is being overwritten (Samuel W7STF). */
int cw_decode_line_col(void);

// Estimated speed of what is being received, words per minute, over the last
// few tens of seconds. 0 means "not enough to say" - which is the honest answer
// on a quiet band and is what the UI should show rather than a stale number.
int cw_decode_wpm(void);

// Forget everything (mode change, or the operator clearing the window).
void cw_decode_clear(void);

/* How many of the CW_LINE_ROWS rows are in use, and setting it.
 *
 * Bryan N0LUF, 2026-10-16: "Maybe an option to select 2 or 4 lines as well?"
 * Four rows cover about 66 px more of the waterfall than two.
 *
 * ⛔ THIS IS THE WRAP MODULUS, not a draw count, which is why it lives with
 * the write position and not in either screen. Drawing two rows while the text
 * still wrapped over four would decode half of every pass into rows nobody can
 * see. Both screens ask for this number; neither decides it.
 *
 * ⛔ Changing it WIPES the grid - see the note at the definition. */
int  cw_decode_rows(void);
void cw_decode_set_rows(int rows);

/* How many COLUMNS the grid wraps at. The panadapter fits 70 of qmx_mono_25
 * (CW_LINE_COLS) clear of the watermark; the CW page's ticker beside its 320 px
 * pane fits CW_TICKER_COLS (60).
 * Whichever screen is up sets it, and like a row change the grid is wiped
 * rather than re-wrapped - see the definition for why that is the honest
 * choice while the ring cannot carry the TX mask. Clamped to [8, CW_LINE_COLS];
 * the backing buffer is always the maximum, so this never reallocates. */
void cw_decode_set_cols(int cols);

/* What it is now - a renderer needs it to slice the grid into rows. */
int cw_decode_cols(void);

/* Feed DECODED TEXT straight into the one model - squelch, ring, grid, speed
 * stamps and the microSD transcript - for text that never arrived as a "TB...;"
 * frame. The CW simulator is the caller that needs it: its phantom QSOs are
 * generated locally, so without this they would reach cw_qso's capture logic
 * and never the screen.
 *
 * is_tx = the operator's own keying coming back through the decoder. The
 * simulator passes false; its phantoms are received text. */
void cw_decode_feed_text(const char *text, int n, bool is_tx);

// Bytes currently staged for the microSD transcript, without copying any of
// them - for logging/diagnostics only (e.g. "N bytes still waiting" on a
// backed-off SD write). Cheap: no buffer, just the staged length under lock.
size_t cw_decode_pending_len(void);

// Copy the decoded text waiting to be written to the microSD transcript
// (#323), WITHOUT removing it - see cw_decode_commit_pending() below for why
// this is peek/commit rather than a single destructive take (2026-09-08).
// Already formatted - timestamped lines with CRLF - so the caller only
// appends bytes and never has to know how a line is shaped. Returns 0 when
// there is nothing pending, which is the normal case on a quiet band. Called
// by sd_archive.c, which owns every SD write.
size_t cw_decode_peek_pending(char *out, size_t out_sz);

// Remove the first n bytes of what cw_decode_peek_pending() last returned -
// call ONLY after the SD write of those bytes has actually succeeded.
//
// ⚠ Split from the peek on 2026-09-08 (#323 hardware verification): the
// original cw_decode_take_pending() drained the staging buffer BEFORE the
// caller knew whether the write would succeed, so any transient SD I/O error
// (measured on this board - `SDFAIL[slowopen] err=0x5`, the same SD-vs-WiFi-
// SDIO contention #153 documents for the diag log) silently discarded that
// text forever with no retry. The diag mirror never has this problem because
// it advances its own cursor only on success; this makes the CW transcript do
// the same. A run of failures now genuinely fills CW_SD_PENDING_CAP and hits
// the existing "[... transcript bytes lost - buffer full ...]" notice in the
// file - the mechanism that already existed for exactly this, but which the
// old take-then-maybe-write order never let fire.
void cw_decode_commit_pending(size_t n);

#ifdef __cplusplus
}
#endif
