// See cw_decode.h. The parser is deliberately free of ESP dependencies so
// test/cw_decode_harness.c can link the REAL function rather than a copy of it.

#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "cw_decode.h"

#include <string.h>
#include <ctype.h>

// ---------------------------------------------------------------------------
// The parser. Portable.
//
// Format, from the QMX CAT manual: TBtnns;
//   TB  the echoed command
//   t   0 = receiving; 1-9 = that many characters of a KY send still to go
//   nn  how many decoded characters follow, as two digits
//   s   the characters themselves
//   ;   terminator
//
// nn is trusted only as far as it agrees with what actually arrived: the count
// and the payload are two statements about the same thing, and a response that
// contradicts itself is not one to guess about. Decoded CW can legitimately
// contain punctuation the manual lists (? . , " ` ( ) + - : @ $ < ! >), so the
// payload is NOT filtered by character - only a NUL or the terminator ends it.
// ---------------------------------------------------------------------------
/* One parse attempt at the t/nn/payload fields, starting at p (the t-digit).
 * Shared by the normal alignment and the one-byte-shifted retry below, so the
 * two cannot drift into disagreeing about what "well-formed" means. */
static int try_parse_tb_fields(const char *p, char *out, size_t out_sz, int *t_out)
{
    if (!isdigit((unsigned char)p[0])) return -1;
    if (!isdigit((unsigned char)p[1]) || !isdigit((unsigned char)p[2])) return -1;

    int t  = p[0] - '0';
    int nn = (p[1] - '0') * 10 + (p[2] - '0');
    if (nn > CW_DECODE_MAX_CHUNK) return -1;    // longer than the radio's own buffer

    // The payload must be exactly nn characters and then the terminator. A
    // short one means the response was truncated in transit; taking what
    // arrived would silently drop characters and, worse, could swallow the
    // start of whatever came next.
    const char *payload = p + 3;
    for (int i = 0; i < nn; i++) {
        if (payload[i] == '\0' || payload[i] == ';') return -1;
    }
    if (payload[nn] != ';') return -1;

    size_t n = (size_t)nn;
    if (n > out_sz - 1) n = out_sz - 1;
    memcpy(out, payload, n);
    out[n] = '\0';
    *t_out = t;
    return (int)n;
}

int cw_decode_parse_tb(const char *resp, char *out, size_t out_sz, int *tx_pending)
{
    if (!resp || !out || out_sz == 0) return -1;
    out[0] = '\0';
    if (tx_pending) *tx_pending = 0;

    if (resp[0] != 'T' || resp[1] != 'B') return -1;

    int t = 0;
    int n = try_parse_tb_fields(resp + 2, out, out_sz, &t);
    if (n < 0 && resp[2] != '\0' && resp[2] != ';') {
        /* ⭐ MEASURED 2026-11-09: the FIRST "TB" reply after a KY send
         * consistently carries one spurious byte right after "TB" - e.g.
         * "TB0900;" is a clean "TB900;" (t=9, nn=0) with an extra '0'
         * inserted at this exact position. Confirmed across two independent
         * sends, same position, same shape both times - not random
         * corruption, and not this parser or the squelch: the transport
         * (USB/CDC, right where this reply butts up against the preceding
         * "KY0;" ack) is the source. Every send was losing its first 1-2
         * characters here, including the natural leading word-space - which
         * is also why back-to-back sends ran together with no gap on
         * screen (operator, 2026-11-09).
         *
         * Retry ONCE at resp+3 instead of resp+2, and accept it ONLY if it
         * is itself perfectly well-formed (right-length payload, clean
         * terminator) - a bounded resync for this one reproduced glitch,
         * never a loose guess at an otherwise-malformed frame. */
        n = try_parse_tb_fields(resp + 3, out, out_sz, &t);
    }
    if (n < 0) return -1;
    if (tx_pending) *tx_pending = t;
    return n;
}

// ---------------------------------------------------------------------------
// Noise squelch. Portable.
// ---------------------------------------------------------------------------
/* '*' is the decoder's marker for a symbol it could not resolve, not a
 * character: it appears nowhere in the CAT manual's list of what the QMX
 * decodes (? . , " ` ( ) + - : @ $ < ! > and the prosigns), and it cannot be
 * part of a callsign. Measured on the bench it was the SINGLE most common thing
 * arriving - 23.6% of 864 characters over 20 minutes on 20 m - which is what
 * "the line fills with rubbish" actually consisted of. E and T together were
 * only 8%, so the first version of this squelch was filtering the wrong thing.
 *
 * ⭐ 2026-11-02: IT IS NO LONGER DROPPED OUTRIGHT, and the reason the first
 * version gave - "there is no reading of 'the decoder could not tell what that
 * was' that is worth a column" - was wrong about what the column carries. It
 * carries the GAP. Dropping the symbol silently also dropped the word boundary,
 * so "CQ*DE*W1AW" reached the screen as "CQDEW1AW": measured on the host probe,
 * and reported by the operator as "several words get truncated into one long row
 * of letters". Welding two words into a plausible-looking one is worse than
 * admitting a character was lost.
 *
 * So it now goes through the SAME run verdict as E and T: a short run prints one
 * '*' (the radio's own notation - what the operator already reads on the QMX
 * LCD), a long run is still dropped as noise. The 23.6% measured below was
 * overwhelmingly long runs on a dead band, so collapsing a short run to a single
 * character does not bring the flood back. */
static int is_unresolved(char c) { return c == '*'; }

/* E and T are the two SHORTEST Morse symbols - one dit, one dah - so a random
 * threshold crossing lands on them more often than on anything longer. Unlike
 * '*' they ARE real letters, so they are only dropped as part of a long run. */
static int is_noise_char(char c) { return c == 'E' || c == 'T'; }

/* Copies pend verbatim into out (not NUL-terminated - callers add whatever
 * comes after) and clears n_pend/run. Shared by the "a settling character
 * arrived" path (cw_squelch_push) and the "nothing arrived for a while, the
 * caller's own clock says release it anyway" path (cw_squelch_flush_stale),
 * so the two cannot drift into disagreeing about what "released verbatim"
 * means. */
static int release_pending(cw_squelch_t *st, char *out, size_t out_sz)
{
    size_t n = 0;
    for (int i = 0; i < st->n_pend && n < out_sz - 1; i++) out[n++] = st->pend[i];
    st->n_pend = 0;
    st->run = 0;
    return (int)n;
}

int cw_squelch_push(cw_squelch_t *st, char c, char *out, size_t out_sz)
{
    if (!st || !out || out_sz == 0) return 0;

    // A space neither starts nor breaks a run: noise arrives as "T T E T" just
    // as often as "TTET", and letting a space end the run would release every
    // noise character one at a time.
    /* Unresolved symbols never reach the screen. They also COUNT toward the run,
     * so "T*T*E*T" is recognised as one stretch of the decoder struggling
     * rather than as text interrupted by noise. */
    /* '*' is HELD, exactly like a space or an E/T, rather than thrown away at
     * the door. Holding it is what keeps its POSITION: the first version of
     * this fix appended one '*' after the pending buffer had been released, so
     * it landed against the settling character - "CQ  *DE" instead of the
     * radio's "CQ * DE". Pending it needs no position bookkeeping at all. */
    if (is_unresolved(c) || c == ' ' || is_noise_char(c)) {
        if (is_unresolved(c) || is_noise_char(c)) st->run++;
        if (st->n_pend < CW_SQUELCH_HOLD) st->pend[st->n_pend++] = c;
        return 0;
    }

    // Anything else settles it.
    size_t n = 0;
    if (st->run < CW_SQUELCH_RUN) {
        // Short run - this was real text with some E/T in it. Release it.
        /* Released verbatim, '*' included and in the place it arrived - which
         * is what makes the Tab5 and the web read the same as the radio's own
         * LCD. CW_SQUELCH_RUN bounds it: at most 4 consecutive unresolved
         * symbols can ever reach the screen, because the 5th calls the run
         * noise and the branch below drops the lot. That is the bound which
         * keeps the measured 23.6% off the screen while still admitting that a
         * character was lost. */
        n = (size_t)release_pending(st, out, out_sz);
    } else {
        // A long run was the decoder chewing on noise, so it goes. But if the
        // operator stopped sending, the noise ran, and then sending resumed,
        // there WAS a gap - and dropping it wholesale welds the two words
        // together ("CQ TTTTTTTT DE" came out as "CQDE"). One space stands in
        // for whatever was thrown away. Not at the very start, where it would
        // just indent the first word.
        int had_space = 0;
        for (int i = 0; i < st->n_pend; i++) if (st->pend[i] == ' ') had_space = 1;
        st->n_pend = 0;
        st->run = 0;
        if (had_space && st->emitted && n < out_sz - 1) out[n++] = ' ';
    }
    if (n < out_sz - 1) out[n++] = c;
    out[n] = '\0';
    if (n > 0) st->emitted = 1;
    st->settled = 1;
    return (int)n;
}

/* T141: on a quiet band the squelch can hold a genuinely real trailing E/T
 * forever, because nothing short of a non-E/T settling character ever
 * releases it - "CQ TTTTTTTT DE" (measured on the host probe) renders "CQ D",
 * the final E of "DE" never shown, because the band went quiet right behind
 * it. cw_squelch_push() cannot fix this itself: it is portable and has no
 * clock, so a caller with ITS OWN clock calls this once it decides enough
 * time has passed with nothing new arriving.
 *
 * Same run-length verdict as a settling character would have gotten: a short
 * pending run was real text and is released verbatim (the T141 case); a long
 * run is still a noise stretch that just never got a letter after it either,
 * and is dropped with the same single-space-for-a-real-gap rule - staleness
 * does not make noise stop being noise. PORTABLE; host-tested. */
int cw_squelch_flush_stale(cw_squelch_t *st, char *out, size_t out_sz)
{
    if (!st || !out || out_sz == 0) return 0;
    if (st->n_pend == 0) { out[0] = '\0'; return 0; }

    /* Silence must not turn noise into text. On a dead band (dummy load,
     * 2026-12-23) the radio sends a lone " T" every few seconds; each one was a
     * "short run" here and was printed, a whole line of T T T. So only what is
     * still attached to real text comes out: the E/T before the first space, and
     * only when nothing has been flushed since the last real character. */
    size_t n = 0;
    int had_space = 0, i = 0;
    if (st->settled && st->run < CW_SQUELCH_RUN)
        while (i < st->n_pend && st->pend[i] != ' ' && n < out_sz - 1) out[n++] = st->pend[i++];
    for (; i < st->n_pend; i++) if (st->pend[i] == ' ') had_space = 1;
    if (st->settled && had_space && (st->emitted || n > 0) && n < out_sz - 1) out[n++] = ' ';
    st->n_pend = 0;
    st->run = 0;
    st->settled = 0;
    out[n] = '\0';
    if (n > 0) st->emitted = 1;
    return (int)n;
}

// ---------------------------------------------------------------------------
// Speed. Portable.
// ---------------------------------------------------------------------------
int cw_wpm_estimate(int chars, unsigned elapsed_ms)
{
    if (chars <= 0 || elapsed_ms < 1000) return 0;   // too little to say anything
    // PARIS: five characters to a word.
    unsigned wpm = ((unsigned)chars * 60000u) / (5u * elapsed_ms);
    if (wpm > 99) wpm = 99;     // beyond any real sending speed - do not print it
    return (int)wpm;
}

// ---------------------------------------------------------------------------
// The scrollback (ESP side).
// ---------------------------------------------------------------------------
#ifdef ESP_PLATFORM

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include <time.h>       /* transcript timestamps (#323) */
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
/* snprintf, in sd_transcript_putc(). It compiled on the device only because an
   IDF header above happens to pull stdio in; built against a host shim the
   declaration was missing and gcc fell back to the implicit int. Named here
   rather than relied on from a neighbour. */
#include <stdio.h>

// A CW QSO's worth of text and then some. PSRAM: nothing here is hot, and
// internal RAM is the scarce resource on this board.
#define CW_RING_CAP 4096

// Speed estimate: arrival times of accepted characters. 30 s is long enough to
// ride out the gaps between words, short enough to follow an operator who
// changes speed. MIN_CHARS stops a couple of stray characters producing a
// confident-looking number.
#define CW_STAMP_CAP       256
#define CW_WPM_WINDOW_MS   30000u
#define CW_WPM_MIN_CHARS   12

static cw_squelch_t     s_squelch;
/* T141: last time any character (pending or released) was pushed into the
 * squelch - cw_decode_flush_stale() is the clock cw_squelch_push() itself
 * cannot have. */
static uint32_t         s_squelch_touch_ms;
/* The TB t-field from the PREVIOUS response - see cw_decode_feed()'s use of
 * it for why the terminal chunk of a send needs it. */
static int              s_last_tx_pending;
#define CW_SQUELCH_STALE_MS 1500u   /* ~1.5 TB; polls (poll runs at ~1 Hz) */
/* The buffer is always the MAXIMUM, CW_LINE_ROWS rows. Only the part in use is
 * written, copied and drawn - see s_rows. Sizing it to the current choice
 * would mean a reallocation on a settings change for no gain; 288 bytes is
 * not worth that. */
static char             s_line[CW_GRID_CELLS];
/* ⭐ WHICH CELLS ARE OUR OWN TRANSMISSION. Sam W7STF (T06): "transmitted morse
 * in its own colour".
 *
 * The radio already tells us. TB's t-field is the number of characters of a KY
 * send still to go, so a response carrying t > 0 arrived while the QMX was
 * keying - and what it decoded in that same response is its own sidetone. The
 * flag was parsed and thrown away: cw_decode_feed() passed NULL for it.
 *
 * ⚠ ATTRIBUTION IS APPROXIMATE AT THE SEAM, by one or two characters. The last
 * characters of a send can land in the response where t has already fallen to
 * 0, so they read as received. Better than not marking TX at all, and the
 * alternative - tracking our own KY text and matching it against the decode -
 * would be a second model that can disagree with the radio. */
static uint8_t          s_line_tx[CW_GRID_CELLS];
static int              s_line_col;             /* where the next character lands */
/* How many of those rows are IN USE. Bryan N0LUF, 2026-10-16: "Maybe an option
 * to select 2 or 4 lines as well?" - four rows cover about 66 px more of the
 * waterfall than two, and not everyone wants to spend it.
 *
 * ⛔ This is the WRAP MODULUS, not just a draw count. If the text kept
 * wrapping over four rows while two were drawn, half of every pass would be
 * decoded into rows nobody can see and the visible half would jump. So it
 * lives here, with the write position, and not in either screen. */
static int              s_rows = CW_LINE_ROWS;
/* ⛔ AND THE COLUMN COUNT IS A WRAP MODULUS TOO, for exactly the reason given
 * above about the rows. It became runtime on 2026-11-02 because the two screens
 * that draw this grid are not the same width: the panadapter has the whole
 * 1280 px and fits CW_LINE_COLS (70) columns of qmx_mono_25 (15 px advance), while the CW
 * page's ticker sits to the right of a 320 px pane and fits 60. Before this
 * they could not share the grid at all - the CW page kept its own 512-byte
 * ring and its own squelch instance, which is two models of one stream and the
 * fault that file's own comment warns about one layer up. */
static int              s_cols = CW_LINE_COLS;

/* Cells currently in use. Not a macro: s_rows changes at run time. */
static inline int grid_cells(void) { return s_rows * s_cols; }
static uint32_t        *s_stamp;
static int              s_stamp_head, s_stamp_count;
static char            *s_ring;
static size_t           s_head;      // next write position
static size_t           s_count;     // characters held (<= CW_RING_CAP)
static unsigned         s_total;     // ever decoded - the change detector
static SemaphoreHandle_t s_lock;

/* ---- microSD transcript (#323, Michael KZ4LY) ------------------------------
 *
 * "Having embedded timestamps would be great for going back to resolve busts
 * from flaky logging afterward, especially when operating disconnected from
 * any network." So the text has to have been written BEFORE he knows he wants
 * it - it runs automatically whenever a card is mounted, like the diag log,
 * with no setting to have forgotten to turn on.
 *
 * This side only stages the bytes; sd_archive.c owns every actual SD write,
 * because the SD-during-WiFi path is the wedge-prone one and it already holds
 * the lock/pause discipline for it. A full buffer DROPS rather than blocking
 * the CAT poll task that feeds us - a missed transcript line is not worth a
 * stalled radio poll.
 *
 * ⚠ The transcript can only ever be as complete as the radio's own decoder:
 * the QMX's 40-character buffer is not circular and silently discards anything
 * that overflows it, so gaps are expected and the file must not be read as a
 * verbatim record of everything sent. The header written by sd_archive says so.
 */
#define CW_SD_PENDING_CAP  2048
#define CW_SD_LINE_MAX     72     /* wrap a transcript line at this many chars */
#define CW_SD_GAP_MS       15000  /* silence this long starts a fresh stamped line */

static EXT_RAM_BSS_ATTR char     s_sd_pend[CW_SD_PENDING_CAP];
static size_t   s_sd_pend_len;
static int      s_sd_line_len;    /* chars on the transcript line being built */
static uint32_t s_sd_last_ms;     /* when the last character was appended */
static bool     s_sd_dropped;     /* buffer overflowed - say so once, in the file */

/* Append one raw byte to the pending buffer; silently drops when full. */
static void sd_pend_putc(char c)
{
    if (s_sd_pend_len >= CW_SD_PENDING_CAP) { s_sd_dropped = true; return; }
    s_sd_pend[s_sd_pend_len++] = c;
}

static void sd_pend_puts(const char *s)
{
    while (*s) sd_pend_putc(*s++);
}

/* One decoded character, on its way to the card. Caller holds s_lock. */
static void sd_transcript_putc(char c)
{
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    bool gap = (s_sd_line_len > 0) && (now_ms - s_sd_last_ms > CW_SD_GAP_MS);

    if (s_sd_line_len == 0 || gap || s_sd_line_len >= CW_SD_LINE_MAX) {
        if (s_sd_line_len > 0) sd_pend_puts("\r\n");
        // Stamp carries the time of the line's FIRST character - that is the
        // moment being reconstructed later, not whenever the line happened to
        // fill up.
        time_t    t  = time(NULL);
        struct tm tmv;
        gmtime_r(&t, &tmv);
        char stamp[64];
        snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02dZ  ",
                 tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                 tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
        sd_pend_puts(stamp);
        if (s_sd_dropped) {
            sd_pend_puts("[... transcript bytes lost - buffer full ...]\r\n");
            s_sd_dropped = false;
            sd_pend_puts(stamp);
        }
        s_sd_line_len = 0;
    }
    sd_pend_putc(c);
    s_sd_line_len++;
    s_sd_last_ms = now_ms;
}

size_t cw_decode_pending_len(void)
{
    if (!s_lock) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = s_sd_pend_len;
    xSemaphoreGive(s_lock);
    return n;
}

size_t cw_decode_peek_pending(char *out, size_t out_sz)
{
    if (!out || out_sz == 0 || !s_lock) return 0;
/* A mutex that does not exist yet is not a reason to kill the device.
 * xSemaphoreTake(NULL) asserts inside FreeRTOS (queue.c:1709), which is an
 * abort() - and it fires from the HTTP task, because a browser that is already
 * open starts polling the moment the server binds, which can be before some
 * subsystem's init has run. Observed 7 times in this bench's capture history,
 * most recently 2026-09-06 about 100 ms after "HTTP server started".
 *
 * Failing safe is not merely tolerable here, it is CORRECT: if the mutex has
 * not been created then no other task can be inside the critical section
 * either, so running unlocked cannot race anything. spots.c, psk_rx.c,
 * update_check.c and ft8_status.c already guard this way; these did not. */
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = s_sd_pend_len;
    if (n > out_sz) n = out_sz;
    memcpy(out, s_sd_pend, n);
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

void cw_decode_commit_pending(size_t n)
{
    if (n == 0 || !s_lock) return;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    if (n > s_sd_pend_len) n = s_sd_pend_len;   // caller's copy may be stale
    if (n < s_sd_pend_len) {
        memmove(s_sd_pend, s_sd_pend + n, s_sd_pend_len - n);
        s_sd_pend_len -= n;
    } else {
        s_sd_pend_len = 0;
    }
    if (s_lock) xSemaphoreGive(s_lock);
}

void cw_decode_init(void)
{
    if (s_ring) return;
    s_lock = xSemaphoreCreateMutex();
    s_ring = heap_caps_malloc(CW_RING_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_stamp = heap_caps_malloc(CW_STAMP_CAP * sizeof(uint32_t),
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_head = s_count = 0;
    s_stamp_head = s_stamp_count = 0;
    s_total = 0;
    memset(&s_squelch, 0, sizeof(s_squelch));
    s_squelch_touch_ms = 0;
    memset(s_line, ' ', sizeof(s_line));
    memset(s_line_tx, 0, sizeof(s_line_tx));
    s_line_col = 0;
    s_last_tx_pending = 0;
}

/* The text-level entry: squelch it, then into the ring, the grid, the speed
 * stamps and the microSD transcript. Split out of cw_decode_feed() on
 * 2026-11-02 so there is ONE model of the decode stream.
 *
 * ⛔ WHY THE SPLIT EXISTS, because it is not tidiness. The CW page used to keep
 * its OWN 512-byte ring and its OWN squelch instance, fed by
 * cw_screen_feed_decoded() - two models of one stream, which is the fault that
 * file's own comment already warned about for the squelch alone. Moving its
 * renderer onto this grid would have silently broken CW SIMULATION MODE: the
 * phantom QSOs in cw_qso.c reach the screen through cw_screen_feed_decoded()
 * and never through cw_decode_feed(), which only takes a raw "TB...;" frame.
 * So the grid needed a way in for text that never came off the wire.
 *
 * is_tx marks the operator's own keying coming back through the radio's
 * decoder. The simulator passes false: its phantoms are received text, and
 * painting them in the TX colour would say the operator sent them. */

/* One released character's path into the ring, the wrapping line, the speed
 * stamps and the microSD transcript - shared by cw_decode_feed_text()'s loop
 * and cw_decode_flush_stale()'s single release, so the T141 flush path is
 * the SAME sink rather than a second copy that could drift. Caller holds
 * s_lock. */
static void sink_released_char(char c, uint8_t tx, uint32_t now_ms)
{
    s_ring[s_head] = c;
    s_head = (s_head + 1) % CW_RING_CAP;
    if (s_count < CW_RING_CAP) s_count++;
    /* ...and into the wrapping line both screens draw from. */
    s_line[s_line_col]    = c;
    s_line_tx[s_line_col] = tx;
    s_line_col = (s_line_col + 1) % grid_cells();
    // Timestamp every accepted character for the speed estimate. Noise
    // never reaches here, so it cannot drag the figure around.
    s_stamp[s_stamp_head] = now_ms;
    s_stamp_head = (s_stamp_head + 1) % CW_STAMP_CAP;
    if (s_stamp_count < CW_STAMP_CAP) s_stamp_count++;
    /* ...and into the microSD transcript (#323). Squelched noise and
       the radio's '*' never reach here, so the file holds what the
       screen showed, not the raw stream. */
    sd_transcript_putc(c);
}

void cw_decode_feed_text(const char *text, int n, bool is_tx)
{
    if (!s_ring || !text || n <= 0) return;
    const uint8_t tx = is_tx ? 1u : 0u;

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_squelch_touch_ms = (uint32_t)(esp_timer_get_time() / 1000);
    for (int i = 0; i < n; i++) {
        char rel[CW_SQUELCH_HOLD + 2];
        int m = cw_squelch_push(&s_squelch, text[i], rel, sizeof(rel));
        for (int k = 0; k < m; k++) sink_released_char(rel[k], tx, s_squelch_touch_ms);
        s_total += (unsigned)m;
    }
    if (s_lock) xSemaphoreGive(s_lock);
}

/* T141: called on every IDLE TB; poll (nothing decoded this cycle) - the
 * ~1 Hz poll cat.c already runs is this module's clock, so no new timer is
 * needed. If something has sat in the squelch for CW_SQUELCH_STALE_MS with
 * nothing new arriving to settle it, release it now. is_tx is unknown here
 * (nothing came off the wire this cycle to carry a t-field), so a flushed
 * character is marked received - the stale case is specifically a quiet
 * band, never mid-KY-send. */
static void cw_decode_flush_stale(void)
{
    if (!s_ring) return;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_squelch.n_pend > 0 && s_squelch_touch_ms &&
        (now - s_squelch_touch_ms) >= CW_SQUELCH_STALE_MS) {
        char rel[CW_SQUELCH_HOLD + 2];
        int m = cw_squelch_flush_stale(&s_squelch, rel, sizeof(rel));
        for (int k = 0; k < m; k++) sink_released_char(rel[k], 0, now);
        s_total += (unsigned)m;
        s_squelch_touch_ms = now;   // don't re-fire every idle poll after this
    }
    if (s_lock) xSemaphoreGive(s_lock);
}

void cw_decode_feed(const char *resp)
{
    if (!s_ring) return;
    char chunk[CW_DECODE_MAX_CHUNK + 1];
    int tx_pending = 0;
    int n = cw_decode_parse_tb(resp, chunk, sizeof(chunk), &tx_pending);
    if (n <= 0) {
        if (n == 0) cw_decode_flush_stale();   // valid idle poll, nothing decoded
        return;                                 // n < 0: malformed, ignore
    }
    /* t > 0 means a KY send is still running, so this payload is our own
     * keying coming back through the radio's decoder - see s_line_tx.
     *
     * ⭐ MEASURED 2026-11-09: the LAST chunk of every send arrives in the
     * SAME TB response that reports t=0 - keying has already finished by
     * the time the radio answers that poll, so tx_pending reads 0 for text
     * we just sent, and it rendered received (cyan) instead of TX (orange)
     * every time (operator: "last character is always cyan"). Trace that
     * found it: KY AGN AGN BK -> ...TB102 B; (t=1) -> TB001K; (t=0) - the
     * final K arrives with the OLD state still t=1 one poll earlier, which
     * is what it actually belongs to. Carrying the PREVIOUS t forward one
     * response catches exactly that terminal chunk without reclassifying
     * anything genuinely received afterward - the next idle poll has t==0
     * on both sides, so it is unaffected. */
    bool is_tx = (tx_pending > 0) || (s_last_tx_pending > 0);
    s_last_tx_pending = tx_pending;
    cw_decode_feed_text(chunk, n, is_tx);
}

/* Where the next character will land - i.e. the cursor, in grid columns.
 *
 * Exposed so both screens can COLOUR the line either side of it. Samuel W7STF:
 * "I wish the current cursor position was more clearly indicated as the
 * over-writing continues" - a wrap-around line that overwrites in place gives
 * the reader no way to tell the newest character from the oldest, which is the
 * one thing that makes it readable. The operator's idea, and it needs no cursor
 * glyph at all: draw what this pass has written in one colour and what survives
 * from the previous pass in the other, and the BOUNDARY between them is the
 * cursor. */
int cw_decode_line_col(void)
{
    if (!s_ring) return 0;
    int c;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    c = s_line_col;
    if (s_lock) xSemaphoreGive(s_lock);
    return c;
}

size_t cw_decode_line(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return 0;
    out[0] = '\0';
    /* ⛔ BEFORE cw_decode_init() THE WHOLE BUFFER IS BLANKED, not just out[0].
     * ui_init() runs ~200 lines before cw_decode_init() in app_main, so a CW
     * page restored from settings ticks in that window. Its caller reads every
     * cell (`disp[g] ? disp[g] : ' '`), so an empty string left the rest of an
     * uninitialised stack buffer on screen: "0 &", "Ad !j", "<{k" - characters
     * the radio never sends (0 of 113082 TB frames in capture-bench1 had '{',
     * '&' or lower case). Seen on the Tab5 briefly at boot, and for as long
     * as boot stalled (2026-11-15). */
    if (!s_ring) {
        size_t n = out_sz - 1 < CW_GRID_CELLS ? out_sz - 1 : CW_GRID_CELLS;
        memset(out, ' ', n);
        out[n] = '\0';
        return n;
    }

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = (size_t)grid_cells();
    if (n > out_sz - 1) n = out_sz - 1;
    memcpy(out, s_line, n);
    /* Two blank columns at the write position - see the header. Applied to the
     * COPY, so the grid itself keeps the characters that are about to be
     * overwritten and nothing is lost early.
     *
     * Wrapped over the WHOLE grid, so the gap crosses the row boundary with the
     * text instead of stopping at the end of the first line. */
    for (int i = 0; i < 2; i++) {
        size_t idx = (size_t)((s_line_col + i) % grid_cells());
        if (idx < n) out[idx] = ' ';
    }
    out[n] = '\0';
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

/* The TX mask for the same grid cw_decode_line() returns, cell for cell: 1
 * where the character was our own transmission. A separate call rather than a
 * second out-parameter, because both surfaces want the mask and neither wants
 * to re-copy the text to get it.
 *
 * The two-column gap cw_decode_line() lays over the write position is NOT
 * applied here. A blank cell has no colour, so it cannot matter, and leaving
 * the mask alone keeps this a pure read of the model. */
size_t cw_decode_line_tx(uint8_t *out, size_t out_sz)
{
    if (!out || out_sz == 0) return 0;
    if (!s_ring) { memset(out, 0, out_sz); return 0; }   /* as cw_decode_line(): no stale cells */

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = (size_t)grid_cells();
    if (n > out_sz) n = out_sz;
    memcpy(out, s_line_tx, n);
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

// Speed over the characters still inside CW_WPM_WINDOW_MS. Anything older is
// ignored, so the figure fades to "nothing to say" on a quiet band instead of
// standing at whatever the last burst measured.
int cw_decode_wpm(void)
{
    if (!s_ring) return 0;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    int      in_window = 0;
    uint32_t oldest    = now;
    for (int i = 0; i < s_stamp_count; i++) {
        int idx = (s_stamp_head + CW_STAMP_CAP - 1 - i) % CW_STAMP_CAP;
        uint32_t t = s_stamp[idx];
        if (now - t > CW_WPM_WINDOW_MS) break;
        in_window++;
        oldest = t;
    }
    if (s_lock) xSemaphoreGive(s_lock);

    if (in_window < CW_WPM_MIN_CHARS) return 0;
    return cw_wpm_estimate(in_window, now - oldest);
}

// Copy the newest characters, oldest-first within the copied span.
size_t cw_decode_tail(char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return 0;
    out[0] = '\0';
    if (!s_ring) return 0;

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t want = out_sz - 1;
    if (want > s_count) want = s_count;
    size_t start = (s_head + CW_RING_CAP - want) % CW_RING_CAP;
    for (size_t i = 0; i < want; i++) out[i] = s_ring[(start + i) % CW_RING_CAP];
    out[want] = '\0';
    if (s_lock) xSemaphoreGive(s_lock);
    return want;
}

size_t cw_decode_snapshot(char *out, size_t out_sz)
{
    return cw_decode_tail(out, out_sz);   // the ring IS the scrollback
}

unsigned cw_decode_total(void)
{
    return s_total;
}

void cw_decode_clear(void)
{
    if (!s_ring) return;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_head = s_count = 0;
    s_stamp_head = s_stamp_count = 0;
    memset(&s_squelch, 0, sizeof(s_squelch));
    s_squelch_touch_ms = 0;
    memset(s_line, ' ', sizeof(s_line));
    memset(s_line_tx, 0, sizeof(s_line_tx));
    s_line_col = 0;
    s_last_tx_pending = 0;
    if (s_lock) xSemaphoreGive(s_lock);
}

int cw_decode_rows(void)
{
    return s_rows;
}

/* ⛔ CHANGING THE COUNT WIPES THE GRID, and that is the honest behaviour, not
 * laziness. Going 4 -> 2 leaves text in rows 3 and 4 that nothing can ever
 * reach again, and a write position that may already be past the new modulus;
 * going 2 -> 4 leaves two rows of whatever the last 4-row pass left there,
 * presented as if it were current. Either way the operator would be reading a
 * line that is partly a ghost. Wiping says what happened. */
void cw_decode_set_rows(int rows)
{
    if (rows < 1) rows = 1;
    if (rows > CW_LINE_ROWS) rows = CW_LINE_ROWS;
    if (rows == s_rows) return;

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_rows = rows;
    memset(s_line, ' ', sizeof(s_line));
    memset(s_line_tx, 0, sizeof(s_line_tx));
    s_line_col = 0;
    if (s_lock) xSemaphoreGive(s_lock);
}

/* Same shape as set_rows above, and the same cost: the grid is WIPED rather
 * than re-wrapped, so switching pages clears the visible pane.
 *
 * ⚠ That is deliberate and it is the conservative choice, not the nice one.
 * s_ring still holds the history, so a re-wrap IS possible - but s_ring holds
 * characters only, never the TX flags, so re-wrapping would repaint our own
 * keying as received text. Showing the operator's own sending in the colour
 * that means "the other station said this" is a worse fault than a cleared
 * pane, so until the mask can be carried too this wipes, exactly as a row
 * change already did. */
void cw_decode_set_cols(int cols)
{
    if (cols < 8) cols = 8;
    if (cols > CW_LINE_COLS) cols = CW_LINE_COLS;
    if (cols == s_cols) return;

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_cols = cols;
    memset(s_line, ' ', sizeof(s_line));
    memset(s_line_tx, 0, sizeof(s_line_tx));
    s_line_col = 0;
    if (s_lock) xSemaphoreGive(s_lock);
}

int cw_decode_cols(void) { return s_cols; }

#endif /* ESP_PLATFORM */
