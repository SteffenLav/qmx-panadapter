#include "webserver_ws.h"
#include "webserver.h"   // WEB_WS_PUSH_STACK_SIZE - sized and justified there
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR

#include <string.h>
#include <math.h>        // lroundf - the S-meter trailer
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"   // setsockopt / SO_SNDTIMEO on the WS fd

#include "cat.h"
#include "dsp.h"
#include "ui.h"          // ui_pan_view_current - the viewport carried in the frame
#include "rx_audio.h"    // the demodulated audio this stream carries to the browser
#include "util/webaudio_codec.h"   // mu-law, shared with test/webaudio_codec_harness.c

#define WS_FRAME_TYPE_SPECTRUM  0x01
// Sent to a client that is about to be displaced by a newer one, so it can stop
// reconnecting and say what happened instead of flapping. There is only ever ONE
// live spectrum client - see the takeover note in ws_uri_handler().
#define WS_FRAME_TYPE_TAKEOVER  0x02
/* Demodulated receiver audio, mu-law, mono, RX_AUDIO_WEB_RATE_HZ.
 * ⛔ 0x03 AND NOT THE 0x02 docs/web-audio-feasibility.md SPECIFIES - that doc
 * predates the takeover notice, which took 0x02 first. A browser that predates
 * this type ignores any first byte that is not WS_FRAME_TYPE_SPECTRUM, so old
 * pages keep working; one that knows 0x02 as "you were displaced" would have
 * disconnected itself on the first audio frame. */
#define WS_FRAME_TYPE_AUDIO     0x03
/* The same frame, STEREO: interleaved left-ear/right-ear mu-law pairs, sent
 * only while the panoramic (binaural) CW split is on. A new type and not a
 * flag in 0x03's reserved byte: a client that predates it ignores an unknown
 * first byte (silence in binaural), where one reading 0x03 would play the
 * pairs as mono at twice the rate. */
#define WS_FRAME_TYPE_AUDIO_ST  0x04
/* ⛔ THE CEILING IS TCP_SND_BUF, AND IT IS 2880 BYTES ON THIS DEVICE.
 *
 * Everything that has ever worked on this socket fits under it: the spectrum
 * frame is 1054 bytes on the wire and has been reliable for months. A frame
 * LARGER than the socket's send buffer cannot leave in one write, and this
 * stream's contract is all-or-nothing per frame - once any byte is out, the
 * frame must be finished or the session killed - so an oversized frame turns
 * ordinary back-pressure into an ABANDONED frame, and everything after it is
 * parsed as garbage.
 *
 * Measured on the bench, three sizes, one evening:
 *   1800 samples = 1810 B on the wire : 1279 frames, zero gaps. Fine.
 *   3600 samples = 3610 B             : "Invalid frame header", ~200 frames.
 *   12000 samples = 12010 B           : "Invalid frame header" immediately.
 * RSSI was -41 dBm and the partial-write counter read 1, so this was never
 * link quality - it is arithmetic against a constant that is written down in
 * sdkconfig and that I changed a frame size without reading.
 *
 * TCP_SND_BUF was deliberately shrunk 11520 -> 2880 in v0.20.0 for internal
 * DMA-heap headroom. Raising it again re-opens that trade and needs its own
 * soak; until then this is the ceiling, and the assert below is what stops
 * the next person (me) from walking into it a third time.
 *
 * The cost of 1800 is that a 500 ms SD hold takes three or four ticks to
 * clear instead of one, which the browser's 0.9 s buffer covers in silence. */
#define WS_AUDIO_MAX_SAMPLES    1800
/* ⛔ 1800 IS THE ONLY SIZE WITH EVIDENCE BEHIND IT. 2800 samples is 2814 B on
   the wire, comfortably under the 2880 B TCP_SND_BUF, and it STILL produced
   "Invalid frame header" within a minute. So the usable ceiling is lower than
   the configured buffer - lwip's accounting is not simply payload bytes - and
   the honest conclusion is that the number cannot be derived from the config,
   only measured. 1800 (1810 B) ran 1279 frames with zero gaps; 2800, 3600 and
   12000 all broke. Do not raise this without a listening test; the assert
   below is a floor, not a licence. */
#define WS_AUDIO_HDR_LEN        6

// ~10 fps. NOTE (2026-07-14): halving this to 5 fps was tried as a fix for a
// browser-stream stutter + a core-0-saturation reboot, on the theory that the
// WS TX path (httpd_ws_send_frame_async → LWIP/esp_hosted, core 0) dominated
// core 0. MEASURED WRONG: at 5 fps core-0 idle was unchanged (~12%). The real
// core-0 load is the audio→FFT→render→LVGL-rotation pipeline, which is active
// whenever the QMX streams audio (idle0 56%→12% coincides with USB-audio
// connect, NOT with a browser connecting). The WS rate is a minor contributor;
// reverted to 10 fps so the browser view isn't needlessly choppy. The core-0
// saturation (with core 1 ~94% idle) is the thing to fix — by rebalancing to
// core 1 / cutting the rotation cost — not here.
//
// ⚠ "NOT with a browser connecting" IS STALE, AND RX AUDIO IS WHY (2026-09-22).
// That was measured 2026-07-14, before Tab5-native RX audio existed, when core 0
// still had ~12% idle to give. With the radio streaming it now runs at 0.0-0.2%
// idle, so the browser is no longer a minor contributor - it is the last straw,
// and a page left open AUDIBLY BREAKS THE AUDIO. The operator A/B'd it on the
// bench (closing the browser: idle0 0.1% -> 2.9%, fps and invalidation
// unchanged), and Gyula HA3HZ had already told the groups.io list to close the
// page to get working audio. Do not re-derive "the browser doesn't matter" from
// the paragraph above without re-measuring WITH audio enabled.
#define WS_PUSH_PERIOD_MS       100        // ~10 fps
// ⛔ AN ADAPTIVE FRAME RATE WAS TRIED HERE AND REMOVED (#232, 2026-08-21). It
// raised the period when a frame needed more than one socket write and lowered
// it again when frames went cleanly. Recorded rather than forgotten, because it
// is an obvious idea to have twice:
//   * it NEVER ENGAGED - its own telemetry reported "target 10.0" throughout
//     the period the operator described the display as "very erratic".
//   * its premise was a WRONG NUMBER. It was built on a measured "~12.7 KB/s
//     link", of which 1026 B x 10 fps looked like 79%. That figure was taken
//     while the page was still uncompressed AND WiFi power save was still on.
//     Re-measured after both were fixed: six identical 86 KB fetches ran at min
//     9.9, median 32.5, max 74.7 KB/s. The stream is 13% of the good case, and
//     the 7.5x spread on IDENTICAL work says the link is LOSSY, not narrow.
//     Rate control cannot help a link that is dropping packets.
//   * its first form made things visibly worse, backing off x1.5 on a single
//     hard frame and swinging 10 fps -> 3 fps and back within seconds.
// Before reaching for this again, measure the SPREAD: a bandwidth ceiling gives
// consistent throughput, and this link does not.
/* ⭐ THE FRAME CARRIES THE STATE IT WAS CAPTURED WITH (#298 phase 5).
 *
 * The viewport and the dial used to reach the browser only through /api/status
 * at 1 Hz, while frames arrive at 10. So for up to a second after the radio
 * moved, every frame was located with a stale dial: the spectrum slid by the
 * pending delta and - since each waterfall row carried a different stale value
 * - the history smeared into a diagonal. Two channels describing one instant
 * cannot be kept in step by hoping.
 *
 * byte[1] already worked this way for the payload layout, and the reasoning is
 * the same: a frame that describes itself cannot be raced by its own data.
 *
 * Header, little-endian:
 *   [0]      frame type
 *   [1]      zoom decimation (1 = raw base bins, >1 = fftshifted zoom FFT)
 *   [2..5]   dial Hz            - what the radio was on for THIS capture
 *   [6..9]   view_lo Hz         - left edge of what is drawn
 *   [10..13] span Hz
 *   [14..17] cap_lo Hz          - what the radio can hear
 *   [18..21] cap_hi Hz
 *   [22..23] if_offset Hz       - signed, fits comfortably in 16 bits
 * 22 extra bytes on a 1026-byte frame, 10 times a second: 1.8 kbit/s. */
#define WS_HEADER_LEN           24
#define WS_PAYLOAD_LEN          DSP_FFT_SIZE

/* S-meter TRAILER - two bytes AFTER the spectrum bins, not in the header.
 *
 *   [WS_HEADER_LEN + WS_PAYLOAD_LEN .. +1]  signal dBm x10, int16 little-endian
 *                                           (0x8000 = no reading)
 *
 * ⛔ It goes at the END on purpose. Growing the HEADER would move the payload,
 * and a browser still running a cached index.html with the old HEADER_LEN
 * passes its own length check, then reads the bins two bytes off and draws a
 * shifted spectrum. Appending instead leaves every existing offset alone: the
 * old page's `buf.length < HEADER_LEN + SPEC_W` still passes, its
 * subarray(HEADER_LEN, HEADER_LEN + SPEC_W) is unchanged, and the two extra
 * bytes are simply never looked at.
 *
 * Why it is here at all: the browser's S-meter was drawn from the 1 Hz
 * /api/status tick, which undersamples a fluctuating signal and reads low -
 * signal_handler's own comment says so. A faster /api/signal poller was tried
 * and jammed httpd with extra connections, so it was reverted. This frame is
 * already going out 10 times a second; two more bytes on 1026 is 1.6 kbit/s
 * and costs no new connection. */
/* VIEW SEQUENCE - one more trailer byte, appended for the same reason the
 * S-meter was: the header is full at 24 and growing it would shift the payload
 * under any cached page.
 *
 *   [WS_HEADER_LEN + WS_PAYLOAD_LEN + 2]    view sequence, uint8, wraps
 *
 * ⛔ WHY IT EXISTS. The browser's right-drag previews the pan locally and has
 * to drop that preview on the exact frame whose bins were captured AFTER the
 * pan was applied. Six attempts to infer that moment from the browser alone
 * failed in front of the operator, because above zoom x1 the frame carries no
 * viewport (span = 0, the zoom-FFT path) and there is nothing in it to compare.
 * Correlating the bins was tried and the band was noise.
 *
 * The device knows the answer exactly and costs one byte to say it: this
 * counter steps every time the view actually moves. A frame whose sequence
 * differs from the one the browser saw at release is, by construction, the
 * first frame drawn on the new window. No inference, no tolerance, works at
 * every zoom.
 *
 * uint8 and wrapping is deliberate - the browser only ever asks "is this
 * different from the one I held", never "how many", so 256 is ample and a
 * wrap costs nothing. */
/* THE LIVE VIEWPORT - eight more trailer bytes, and the reason the right-drag
 * preview can stop guessing.
 *
 *   [WS_HEADER_LEN + WS_PAYLOAD_LEN + 3 .. +6]   view_lo Hz, int32 LE
 *   [WS_HEADER_LEN + WS_PAYLOAD_LEN + 7 .. +10]  view_span Hz, uint32 LE
 *   [WS_HEADER_LEN + WS_PAYLOAD_LEN + 11 .. +14] pan offset Hz, int32 LE
 *
 * ⛔ THESE ARE VALID ON BOTH FFT PATHS, and that is the whole point. The
 * header's own view_lo/span at [6..13] come from ui_pan_view_current(), which
 * declines while the zoom FFT drives the display, so above zoom x1 every
 * header field is zero. The page's only other source for the viewport is the
 * 1 Hz /api/status poll, so at the zoom the operator actually uses it was
 * drawing a pan up to a second late and could not see its own pan land at all.
 *
 * ui_screen_view_hz() is the part that is always knowable - "whichever FFT is
 * driving the display", its own words - while which BIN a frequency lands in
 * is not, because dsp_set_zoom() has mixed the pan target to DC. So the
 * viewport goes out every frame on every path and the bin mapping stays
 * conditional, exactly the split /api/status already makes.
 *
 * ⭐ WHAT IT BUYS. The browser previews a right-drag by translating its
 * canvases, and then has to get rid of that translate without a visible step.
 * Every attempt to pick the INSTANT to drop it failed, because there is no
 * single instant: the device pans, the EMA crossfades, the waterfall reframes.
 * With the viewport on every frame the translate is no longer a flag at all -
 * it is DERIVED, each frame, as the difference between where the view was
 * asked to go and where this frame says it is. It starts at the drag distance
 * and reaches zero when the device arrives, by arithmetic rather than by
 * timing, and any partial or multi-stage move is tracked instead of guessed.
 *
 * Appended, not in the header, for the reason stated above: the header is full
 * at 24 and growing it shifts the payload under a cached page. */
#define WS_TRAILER_LEN          15
#define WS_SIGNAL_NONE          ((int16_t)0x8000)
#define WS_FRAME_LEN            (WS_HEADER_LEN + WS_PAYLOAD_LEN + WS_TRAILER_LEN)

static inline void ws_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

// Quantization range: -130 dBm (q=0) .. -30 dBm (q=255). ~0.39 dB/step.
// The quantisation window for the spectrum bytes. The FLOOR matters more than it
// looks: everything below it arrives as byte 0, and the browser's waterfall tracks a
// per-bin noise floor out of these bytes exactly as render_waterfall.c does out of
// floats. At -130 a QUARTER of the band was pinned at 0 on a quiet 20 m (measured
// 2026-08-11: 24.7 % of bins at exactly 0, 44.7 % below byte 10), because -130 dBm
// is where this receiver's own noise floor sits - see DSP_DB_CALIBRATION_OFFSET. A
// floor tracker cannot find a floor it cannot see, so the browser's black level had
// nothing to gate against and the waterfall came out as blue speckle where the Tab5
// showed black.
//
// -150 puts 20 dB of headroom under the noise. The cost is resolution, 0.39 -> 0.47
// dB per count, which is invisible next to a 24 dB contrast span - and the EMA the
// browser applies before colouring interpolates between counts anyway.
//
// ⚠ WIRE FORMAT. The browser derives its own counts-per-dB from these two numbers
// (WS_DB_MIN/WS_DB_MAX in index.html) - change one side and you must change the
// other, or every dB figure in the browser is silently wrong.
#define WS_DB_MIN   (-150.0f)
#define WS_DB_MAX   (-30.0f)

// Must match IF_OFFSET_HZ inside main/ui/ui.c (QMX dial sits at +12 kHz baseband).
/* WS_IF_OFFSET_HZ is gone with the rotation - the browser gets if_offset_hz
 * from /api/status now, which also carries the CW pitch and the per-unit trim
 * that this constant never did. */

static const char *TAG = "ws";

// Shared state between the URI handler and the push task. The URI handler
// captures (server, fd) on handshake and returns immediately so the httpd
// worker is free to serve /api/status while a WS session is active.
//
// Async sends MUST use static (non-stack) frame storage -- the v0.8.x lesson
// was that httpd_ws_send_frame_async with a stack-local frame struct silently
// drops frames and returns ESP_OK.
static httpd_handle_t volatile s_server   = NULL;
static int            volatile s_ws_fd    = -1;
static volatile bool           s_session_active = false;

/* PSRAM: 4 KB of internal .bss for the spectrum the WebSocket pushes at a
 * handful of frames a second. Written and read only by the push path -
 * no DMA, no ISR. */
static EXT_RAM_BSS_ATTR float s_spec[DSP_FFT_SIZE];

// WS wire buffer: the RFC 6455 header is built directly IN FRONT of the payload
// so header and body leave as ONE contiguous send. A split between them is one of
// the two ways the stream can desynchronise (see ws_send_all below).
// Layout: [0..3] = 4-byte header for a 126-length frame, [4..] = our payload.
#define WS_WIRE_HDR_LEN 4
static uint8_t        s_txbuf[WS_WIRE_HDR_LEN + WS_FRAME_LEN];
static uint8_t *const s_payload = s_txbuf + WS_WIRE_HDR_LEN;

/* Audio goes out as its OWN frame, not appended to the spectrum frame: a
 * browser that does not understand it must be able to drop it whole, and the
 * spectrum frame's length is parsed by every page already in the field. PSRAM
 * like s_spec - written once per 100 ms, handed to lwip which copies it. */
static EXT_RAM_BSS_ATTR uint8_t s_audio_txbuf[WS_WIRE_HDR_LEN + WS_AUDIO_HDR_LEN +
                                              WS_AUDIO_MAX_SAMPLES];
static EXT_RAM_BSS_ATTR int16_t s_audio_pcm[WS_AUDIO_MAX_SAMPLES];
/* The whole frame, RFC 6455 header included, must fit in one TCP send buffer -
   see the note by WS_AUDIO_MAX_SAMPLES for what happens when it does not. This
   assert is the only thing that will catch it next time; the symptom at the
   far end is "Invalid frame header" and a page that reconnects for ever. */
_Static_assert(WS_WIRE_HDR_LEN + WS_AUDIO_HDR_LEN + WS_AUDIO_MAX_SAMPLES
                   <= CONFIG_LWIP_TCP_SND_BUF_DEFAULT,
               "audio frame is larger than TCP_SND_BUF");
static uint16_t s_audio_seq = 0;
static uint32_t s_audio_frames = 0;   /* audio frames sent, for the fps line */
/* Samples drained from the ring and then NOT sent - a congested link. Reported
   next to the device-side drop count so the two causes stay distinguishable:
   this one is the WiFi link, rx_audio_web_dropped() is the device. */
static uint32_t s_audio_tx_lost = 0;


// Frames that needed more than one send() to go out, i.e. instances of the
// partial write that used to silently corrupt the stream. Reported on the fps
// line. This is the ONLY evidence that the fix is doing something: before it,
// these were indistinguishable from healthy sends (IDF returned ESP_OK), which
// is the same trap #189 documents for the silent USB patches.
static uint32_t       s_partial_writes = 0;
// #217 (Samuel W7STF): he reports occasional 3-6 s PSD stalls after the #193
// fix and is careful to say it may be his PC. It might well be - but nobody
// could tell, because every number that would settle it lived in a periodic
// LOG LINE the operator never sees. These are reported in /api/status so a
// stall becomes attributable instead of arguable: if a stall lines up with a
// teardown the device caused it, and if these do not move during one, it is
// the network or the browser.
static uint32_t       s_sessions   = 0;   // WS sessions accepted
static uint32_t       s_takeovers  = 0;   // a new client displacing a stale one
static uint32_t       s_closes     = 0;   // sessions ended device-side

static TaskHandle_t   s_push_task = NULL;

// When a network transfer (QRZ/eQSL upload, ADIF/diag download) is in flight,
// the push task suspends the ~10 fps spectrum stream so the transfer gets the
// WiFi TX path to itself. The stream is bandwidth-heavy; sharing the single
// SDIO->C6 link with an outbound TLS connect stalls both (the connect times
// out, the WS sends back up with EAGAIN). Paused = behave like idle.
static volatile bool s_ws_paused = false;

/* ⭐ HOW LONG IS THE SPECTRUM ACTUALLY OFF? Sam W7STF and Bryan N0LUF,
 * 2026-10-04/05: a web waterfall that stalls, and "short pauses every 2-3
 * rows".
 *
 * Measured from Bryan's logs first: the background feeds pause this stream at
 * a MEDIAN OF 34 s apart (466 intervals), and POTA alone pulls ~48 KB about
 * every 61 s with SOTA ~26 KB a few seconds behind. What his log cannot say is
 * how LONG each pause lasts, and that is the number that decides whether this
 * is invisible, his jitter, or his multi-minute stall.
 *
 * ⛔ The absence of evidence that found this: "ws: tx N fps" appears 7067
 * times in a bench capture and ZERO times in ~5 hours of his. That line prints
 * after a successful send once a 60 s window closes, and the window is reset by
 * every pause - so pauses more often than 60 s make it unprintable. A silent
 * instrument read exactly like a healthy quiet system.
 *
 * Logged only when a browser was actually watching, because a pause nobody saw
 * cost nobody anything. */
void webserver_ws_set_paused(bool paused)
{
    static TickType_t paused_at;
    static bool       watched;

    if (paused && !s_ws_paused) {
        paused_at = xTaskGetTickCount();
        watched   = (s_session_active && s_ws_fd >= 0);
    } else if (!paused && s_ws_paused && watched) {
        unsigned ms = (unsigned)((xTaskGetTickCount() - paused_at) *
                                 portTICK_PERIOD_MS);
        /* ~3 frames at the 100 ms push period - below that nobody can see it. */
        if (ms >= 300)
            ESP_LOGI(TAG, "spectrum stream was paused %u ms (%u frames lost)",
                     ms, ms / WS_PUSH_PERIOD_MS);
    }
    s_ws_paused = paused;
}

bool webserver_ws_is_paused(void) { return s_ws_paused; }

/* Is a browser actually watching the spectrum right now? Not the same question
 * as "is the stream paused": the pause is a shared boolean with ~29 callers,
 * so a background feed holding it says nothing about whether anyone is looking.
 *
 * sd_archive.c asks this before its 30 s background card writes, because those
 * writes take SECONDS on this board (measured 2026-09-10: the diag mirror held
 * the stream 3.1, 9.8 and 14.8 s for 4 KB) and the browser is frozen for every
 * one of them. Nobody watching, nothing to freeze. */
bool webserver_ws_client_streaming(void)
{
    return s_session_active && s_ws_fd >= 0 && !s_ws_paused;
}

// ---------------------------------------------------------------------------
// Sending a WS frame WITHOUT the partial-write bug in IDF's own helper.
//
// ⛔ Do NOT go back to httpd_ws_send_frame_async() for the spectrum stream.
// Verified by reading the PINNED IDF v5.4.4 source
// (components/esp_http_server/src/httpd_ws.c), not inferred: it sends the header
// and the payload with two BARE calls to sess->send_fn() and checks only "< 0".
// httpd_default_send() is a single send() that RETURNS A BYTE COUNT, and a short
// count is not negative - so a PARTIAL TCP WRITE IS REPORTED TO US AS ESP_OK.
// The ordinary HTTP path does not have this bug: it uses httpd_send_all(), which
// loops until the buffer is drained. The WS path simply never got that loop.
//
// This bites here harder than it would anywhere else, because ws_uri_handler()
// deliberately sets SO_SNDTIMEO to 400 ms (so a stuck send cannot freeze the
// single httpd worker - the 2026-07-14 fix). A send timeout on a socket that has
// already queued some bytes is EXACTLY how a short count arises, so on a
// congested link the partial write is not a rare edge case, it is the expected
// outcome. The freeze fix and this bug are the same line of code.
//
// The consequence is not a dropped frame, it is a CORRUPT STREAM. The browser has
// been told to expect WS_FRAME_LEN payload bytes; it gets fewer, so it consumes
// the NEXT frame's header as the tail of this one and every frame afterwards is
// misparsed. The browser then sees a protocol violation and closes the socket -
// which is why the symptom is "the panadapter freezes for a few seconds and then
// comes back", not "one glitchy frame".
//
// MEASURED on a 9.6 h capture of v1.8.6-7-g7f387ab, before this fix:
//   * 545 session teardowns, median 14.4 s apart
//   * each costing the browser a median 2.2 s (p90 4.5 s) blackout while it
//     reconnected - matching Samuel W7STF's "several seconds later it begins to
//     animate again" (#177196)
//   * feed activity enriched in the 2 s before a teardown: RBN 8.4x, DX cluster
//     8.6x, TLS handshake 5.7x, SDIO recovery 4.6x, against an 8.1 % base rate
// Socket exhaustion was TESTED AND FALSIFIED as the cause (0 accept/ENFILE
// errors), so do not go looking there again.
// ---------------------------------------------------------------------------
typedef enum {
    WS_TX_OK = 0,    // the whole frame reached the socket
    WS_TX_SKIPPED,   // nothing was sent; frame abandoned cleanly, stream still in sync
    WS_TX_DEAD,      // session gone, or the frame could not be completed
} ws_tx_result_t;

// Send every byte or report why not. The invariant this exists to keep: once ANY
// byte of a frame is on the wire we are committed - abandoning it mid-frame is
// what desynchronises the stream, so the only honest outcomes from that point are
// "finished it" or "closed the session".
static ws_tx_result_t ws_send_all(httpd_handle_t hd, int fd,
                                  const uint8_t *buf, size_t len,
                                  uint32_t budget_ms)
{
    size_t     off   = 0;
    int        sends = 0;
    TickType_t start = xTaskGetTickCount();

    while (off < len) {
        int r = httpd_socket_send(hd, fd, (const char *)buf + off, len - off, 0);
        if (r > 0) {
            off += (size_t)r;
            sends++;
            continue;
        }
        // The session has already been removed from httpd's table. This is not a
        // transient condition and never becomes one, so waiting on it is pure
        // added blackout - close now. (Same reading as httpd_ws_send_frame_async
        // returning ESP_ERR_INVALID_ARG, which is what we used to burn 15
        // attempts on.)
        if (r == HTTPD_SOCK_ERR_INVALID) return WS_TX_DEAD;
        if (r == HTTPD_SOCK_ERR_FAIL)    return WS_TX_DEAD;

        // HTTPD_SOCK_ERR_TIMEOUT (EAGAIN: the TCP send buffer is full).
        // Nothing sent yet => the stream is still perfectly in sync, so dropping
        // this frame is free and the session survives the congestion.
        if (off == 0) return WS_TX_SKIPPED;

        // Committed mid-frame. Keep trying inside a bounded budget rather than
        // leaving the browser parsing garbage.
        if ((uint32_t)((xTaskGetTickCount() - start) * portTICK_PERIOD_MS) >= budget_ms)
            return WS_TX_DEAD;
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (sends > 1) s_partial_writes++;   // would have been silent corruption before
    return WS_TX_OK;
}

// Build an unmasked binary frame header in front of `payload_len` bytes that are
// already sitting at buf + WS_WIRE_HDR_LEN, then send the lot in one go.
static ws_tx_result_t ws_send_binary(httpd_handle_t hd, int fd,
                                     uint8_t *buf, size_t payload_len,
                                     uint32_t budget_ms)
{
    // ⛔ RFC 6455 §5.2 requires the MINIMAL length encoding: the 7-bit field for
    // 0..125, and the 126 + 16-bit form ONLY for 126..65535. The old code used
    // the 16-bit form unconditionally under the comment "126 is valid for
    // anything <= 65535" - which is wrong, and it mattered for exactly one
    // frame: the 1-byte TAKEOVER notice.
    //
    // That notice exists so a displaced browser can stand down instead of
    // retrying, and the ping-pong it prevents is documented right where it is
    // sent (340 takeovers in one session). But the notice itself was malformed,
    // so a strict client - i.e. every browser - failed the connection rather
    // than reading it, reconnected, and took the slot straight back. The cure
    // was re-creating the disease.
    //
    // Measured on the bench 2026-08-20 with two tabs open: 19 sessions and
    // **16 takeovers** in about ten seconds, each costing the displaced tab a
    // reconnect. That is very likely the residual "PSD stalls for 3-6 s" report
    // (#217, Samuel W7STF) whenever a second browser or phone is left open.
    //
    // The header is still built IN FRONT of the payload so the two can never be
    // split across sends (the #193 rule); a 2-byte header simply starts two
    // bytes later in the same buffer.
    uint8_t *frame;
    size_t   hdr;
    if (payload_len <= 125) {
        hdr   = 2;
        frame = buf + WS_WIRE_HDR_LEN - hdr;
        frame[1] = (uint8_t)payload_len;
    } else {
        hdr   = 4;
        frame = buf;
        frame[1] = 126;
        frame[2] = (uint8_t)((payload_len >> 8) & 0xFF);
        frame[3] = (uint8_t)(payload_len & 0xFF);
    }
    frame[0] = 0x80 | HTTPD_WS_TYPE_BINARY;    // FIN + opcode 0x2
    return ws_send_all(hd, fd, frame, hdr + payload_len, budget_ms);
}

// ⛔ THE fd IS OURS ONLY WHILE httpd HAS IT OPEN - so httpd tells us when it closes.
//
// s_ws_fd used to be cleared in two places only: a takeover, and the push
// task's own send-failure streak. Nothing cleared it when the CLIENT left. A
// page reload (or any client that just drops the socket) has httpd close the
// session and LWIP hand the same fd number to the next accepted connection -
// and httpd_socket_send() only checks that the fd is A session, not that it is
// OUR session. The push task then wrote the next spectrum frame into somebody
// else's HTTP response, in front of its status line.
//
// MEASURED 2026-11-10 on bench1 (v1.25.0): open /ws, read 3 frames, drop the
// socket, GET /api/status at once - 4 of the first 11 rounds had the reply
// begin 82 7e 04 27 01 08 (a WS binary frame, 1063 bytes, type SPECTRUM)
// instead of "HTTP/1.". Found because a Python client reported BadStatusLine.
// In a browser it is a page or a JSON fetch that fails right after a reload.
//
// The session context's free function runs inside httpd's own session
// teardown, before the fd is closed and long before it can be reused. The
// context is fd + 1 only because a NULL context is never freed.
static void ws_sess_gone(void *ctx)
{
    int fd = (int)(intptr_t)ctx - 1;
    if (s_ws_fd == fd) {
        s_session_active = false;
        s_ws_fd = -1;
        s_closes++;
    }
}

static void ws_push_task(void *arg);

// ⛔ THE PUSH TASK IS CREATED WHEN IT IS NEEDED, NOT ONLY AT BOOT.
//
// It used to be created once, in webserver_ws_start(), on the got-IP path -
// which is the moment internal RAM is at its lowest (WiFi coming up). When
// that one xTaskCreate() failed, start() set s_server = NULL and returned, but
// /ws was already registered: every browser then connected, was told "push
// task takes over", and received nothing for the rest of the boot. No error
// on the page, just an empty spectrum until somebody rebooted the Tab5.
//
// MEASURED 2026-11-10 on bench1: "xTaskCreate ws_push failed" at 16.3 s with
// internal free at 5 KB (a 9 s dip to 1.8 KB), 41 KB free twelve seconds
// later, and 0 spectrum frames in 4 s on a connected socket. 12 times in 573
// boots of this bench's capture - about one boot in fifty.
//
// So: try at start, and try again each time a browser connects. A connect
// that still cannot get the task is refused, and the page's own 2 s reconnect
// becomes the retry.
static bool ws_ensure_push_task(void)
{
    if (s_push_task) return true;
    BaseType_t ok = xTaskCreate(ws_push_task, "ws_push", WEB_WS_PUSH_STACK_SIZE, NULL, 3, &s_push_task);
    if (ok != pdPASS) {
        s_push_task = NULL;
        ESP_LOGE(TAG, "xTaskCreate ws_push failed - will retry on the next /ws connect");
        return false;
    }
    return true;
}

// httpd worker has 1 task, so this URI handler runs in the only worker.
// We must return ESP_OK quickly so subsequent /api/status requests can be served.
static esp_err_t ws_uri_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET && !ws_ensure_push_task()) return ESP_FAIL;
    if (req->method != HTTP_GET) {
        // Incoming WS frame (CLOSE/PING/etc). We do not subscribe to control
        // frames (handle_ws_control_frames=false) so this is mostly unreachable.
        return ESP_OK;
    }

    int fd = httpd_req_to_sockfd(req);
    if (fd < 0) {
        ESP_LOGE(TAG, "httpd_req_to_sockfd failed");
        return ESP_FAIL;
    }

    // Single-client, but LAST CONNECTION WINS rather than refusing. An ungraceful
    // client disconnect (tab reload, Wi-Fi blip, device reboot) can leave a
    // half-open socket that keeps "accepting" async sends, so the old session
    // never frees via the send-failure path - refusing the reconnect then strands
    // the browser on "reconnecting" forever while HTTP still works. Taking over
    // the slot makes reconnects always succeed; the stale fd is closed explicitly
    // (NOT just abandoned) so its LWIP socket is freed - otherwise repeated
    // freeze/reconnect cycles leak sockets until accept() fails with ENFILE
    // (LWIP_MAX_SOCKETS exhausted) and the server stops accepting connections.
    if (s_session_active && s_ws_fd != fd && s_ws_fd >= 0) {
        ESP_LOGW(TAG, "New client fd=%d takes over stale fd=%d (closing stale)", fd, s_ws_fd);
        s_takeovers++;
        // TELL THE DISPLACED CLIENT WHY, before closing it. Without this the old
        // browser only sees its socket close, retries after 2 s, takes the slot
        // back, and the two ping-pong forever - 340 takeovers in one session while
        // both showed nothing but "reconnecting", which reads as a network fault and
        // sent an hour of debugging in the wrong direction. A browser that knows it
        // was displaced can stand down and say so.
        //
        // One byte, sent synchronously to the OTHER fd before the close is queued. A
        // browser that predates this frame type ignores any frame whose first byte
        // is not WS_FRAME_TYPE_SPECTRUM, so it is backward compatible; the failure
        // mode if the stale socket is genuinely dead is that this send fails and the
        // close proceeds exactly as before.
        {
            uint8_t bye[WS_WIRE_HDR_LEN + 1];
            bye[WS_WIRE_HDR_LEN] = WS_FRAME_TYPE_TAKEOVER;
            httpd_handle_t h = s_server ? s_server : req->handle;
            // Same all-or-nothing send as the stream: a half-written notice would
            // desynchronise the very socket we are about to close, and the stale
            // browser would report a protocol error instead of the reason.
            if (ws_send_binary(h, s_ws_fd, bye, 1, 200) != WS_TX_OK)
                ESP_LOGD(TAG, "takeover notice to fd=%d did not go out (closing anyway)",
                         s_ws_fd);
        }
        httpd_sess_trigger_close(s_server ? s_server : req->handle, s_ws_fd);
    }
    /* A new socket is a new listener, and it has not asked for audio yet.
       Without this a takeover inherits the displaced tab's audio stream and
       the new page shows a muted button over a running demodulator. */
    if (rx_audio_web_is_enabled()) rx_audio_web_set_enabled(false);

    s_ws_fd = fd;
    s_sessions++;
    s_session_active = true;
    httpd_sess_set_ctx(req->handle, fd, (void *)(intptr_t)(fd + 1), ws_sess_gone);

    // Bound how long a single WS send may block. On a weak/congested link
    // (this board's esp_hosted WiFi, worse at low RSSI) a send into a full TCP
    // window was serial-captured blocking ~3 s ("2 in a row, 6000ms"); because
    // httpd is single-threaded, that froze the WHOLE web server — even
    // /api/status — for seconds (the "big time freeze", 2026-07-14). A short
    // SO_SNDTIMEO makes a stuck send fail fast with EAGAIN so the push task's
    // fail-streak logic tears the session down and the httpd worker is freed in
    // <0.5 s instead of blocking; the browser then reconnects cleanly. This
    // bounds the freeze DURATION; it can't speed up a weak link (that's the
    // -77 dBm signal), so brief blips/reconnects still happen when it congests.
    {
        struct timeval tv = { .tv_sec = 0, .tv_usec = 400000 };  // 400 ms
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }

    ESP_LOGI(TAG, "Client connected, fd=%d -- push task takes over", fd);
    return ESP_OK;  // <-- frees httpd worker immediately
}

// Push task: sleeps when no session, runs at ~10 fps when one is open.
static void ws_push_task(void *arg)
{
    (void)arg;
    s_payload[0] = WS_FRAME_TYPE_SPECTRUM;

    const int   N     = DSP_FFT_SIZE;
    const int   half  = N / 2;
    const float scale = 255.0f / (WS_DB_MAX - WS_DB_MIN);

    TickType_t last   = xTaskGetTickCount();
    uint32_t   sent   = 0;
    TickType_t fps_at = last;
    int        fail_streak    = 0;   // consecutive async-send failures
    TickType_t fail_streak_at = 0;   // tick of the first failure in the streak

    // Tolerate a short burst of transient send failures (EAGAIN: the TCP send
    // buffer is momentarily full, common when the C6 link is briefly congested)
    // before tearing the session down. Killing on the first failure made the
    // browser "freeze then need a manual reconnect"; skipping the frame and
    // retrying rides through the hiccup. Only a sustained failure (dead socket)
    // closes the session.
    //
    // MAX_FAIL_STREAK alone assumes each failed attempt costs ~100ms (the
    // nominal push period) - field-observed wrong: with a stale-but-not-yet-
    // reset socket (e.g. the browser's own network dropped without a clean
    // TCP close), httpd_ws_send_frame_async() itself can block for several
    // seconds per call, so 15 failures took ~33s wall-clock instead of the
    // assumed ~1.5s - a 30+ second frozen page before the existing recovery
    // even kicked in. MAX_FAIL_STREAK_MS is a wall-clock backstop: force-close
    // once a streak has been open this long, regardless of how many discrete
    // attempts that represents.
    const int  MAX_FAIL_STREAK    = 15;     // ~1.5 s at 100 ms/frame, the fast path
    const int  MAX_FAIL_STREAK_MS = 5000;   // hard ceiling regardless of attempt count

    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(WS_PUSH_PERIOD_MS));

        // Keep the socket fresh WHILE PAUSED too. The refresh below only runs
        // after a successful send, so a stream paused for an upload stops being
        // refreshed for the whole transfer and drifts back to the bottom of the
        // LRU pile - which is exactly the eviction this is meant to prevent,
        // reappearing during the one operation that already stresses the link.
        if (s_session_active && s_server && s_ws_fd >= 0 && s_ws_paused)
            httpd_sess_update_lru_counter(s_server, s_ws_fd);

        /* ⛔ THE LISTENER'S SOCKET IS THE ONLY THING KEEPING THE DEMODULATOR
         * RUNNING. Web audio is not persisted and has no timeout of its own: a
         * closed tab, a reload or a takeover must stop the chain, or a Tab5
         * whose speaker is off keeps demodulating for ever for nobody. A pause
         * is NOT a reason to stop - the transfer ends and the same listener is
         * still there - so this is gated on the session, not on s_ws_paused. */
        if ((!s_session_active || s_ws_fd < 0) && rx_audio_web_is_enabled())
            rx_audio_web_set_enabled(false);

        /* ⛔ DO NOT DRAIN THE RING WHILE PAUSED - AND THIS IS A REVERSAL.
         *
         * An earlier version of this threw the audio away during a pause, on
         * the reasoning that the link belongs to the transfer so the audio is
         * lost anyway. That reasoning was wrong about WHOSE loss it is. The
         * audio is not lost, it is DELAYED: the ring holds it, and a pause
         * shorter than the ring can be sent as a catch-up burst the moment the
         * link is free, which the browser's own 0.9 s buffer absorbs without a
         * break. Discarding it turned a recoverable hold into a guaranteed
         * dropout.
         *
         * MEASURED, and the measurement also corrected what I had blamed:
         * the pauses are sd_archive.c's 30 s diag mirror, not the POTA/SOTA
         * feeds - "sd_arch: diag mirror: held the web stream 4110 ms writing
         * 27844 B", then 509 and 447 ms on the same cadence. They are mostly
         * well under a second, which is exactly the range the ring can cover.
         *
         * The pause itself must stay: the SD card and the C6 WiFi link share
         * one SDMMC host on the P4, and overlapping traffic on both slots has
         * permanently corrupted the WiFi RPC link in the field (see the note
         * by the upload path in webserver.c). Sending audio through a pause is
         * not an option; carrying it across one is. */

        if (!s_session_active || s_server == NULL || s_ws_fd < 0 || s_ws_paused) {
            // Idle (or paused for a transfer): reset fps counter so we do not
            // log stale stats on reconnect, and yield the link to the transfer.
            sent = 0;
            fps_at = xTaskGetTickCount();
            fail_streak = 0;   // don't carry a pre-pause streak into resume
            fail_streak_at = 0;
            continue;
        }

        // Select spectrum source. When zoom-FFT is active the DSP has already
        // mixed the zoom center down to DC; only an fftshift is needed and the
        // browser gets higher-resolution bins. When inactive (or not ready yet),
        // fall back to the base 1024-bin spectrum, sent RAW - see the loop below.
        int decim = dsp_get_zoom_decim();
        const float *spec_data = NULL;

        /* F34: no zoom FFT runs while the FT8 capture does (fft_task skips it),
         * and the FT8 page's waterfall needs the full-band bins. */
        if (ui_mode_uses_iq_capture(ui_mode_get())) decim = 1;

        if (decim > 1) {
            spec_data = dsp_get_zoom_spectrum();  // NULL if accumulation still filling
        }
        if (spec_data == NULL) {
            decim = 1;
            if (dsp_get_spectrum(s_spec) != ESP_OK) continue;
            spec_data = s_spec;
            /* The IF shift that used to be applied here is GONE. It existed to
             * centre the payload on the dial - including the CW pitch, so the
             * browser landed on the audio tone - and the browser now gets
             * if_offset_hz in /api/status and does that itself, through the same
             * mapping the Tab5 uses. One rotation fewer between the FFT and the
             * screen is one fewer place for the two to disagree. */
        }

        // byte[1] carries the decimation factor so the browser can apply
        // residual zoom instead of full zoom when rendering zoom-FFT data.
        s_payload[1] = (uint8_t)decim;

        /* The rest of the header: everything needed to locate THIS payload,
         * sampled here so it cannot disagree with the bins below it. Zeroed on
         * the zoom path, where pan_view does not apply and the browser keeps its
         * own centred mapping - a browser must check span before trusting any of
         * it. */
        {
            pan_view_cfg_t pvc; pan_view_t pv;
            bool have = (decim == 1) && ui_pan_view_current(&pvc, &pv, N);
            ws_put_u32(&s_payload[2],  have ? (uint32_t)pvc.dial_hz  : 0);
            ws_put_u32(&s_payload[6],  have ? (uint32_t)pv.lo_hz     : 0);
            ws_put_u32(&s_payload[10], have ? (uint32_t)pv.span_hz   : 0);
            ws_put_u32(&s_payload[14], have ? (uint32_t)pv.cap_lo_hz : 0);
            ws_put_u32(&s_payload[18], have ? (uint32_t)pv.cap_hi_hz : 0);
            int16_t ifo = have ? (int16_t)pvc.if_offset_hz : 0;
            s_payload[22] = (uint8_t)ifo;
            s_payload[23] = (uint8_t)(((uint16_t)ifo) >> 8);
        }

        /* ⭐ RAW BINS ON THE BASE PATH - the rotation is gone (#298 phase 5).
         *
         * This used to fftshift AND apply the IF shift before sending, so the
         * payload arrived centred on the dial. Two things were wrong with that:
         *
         *  - The browser then had to know the rotation to locate anything, and
         *    it did not - it assumed dial-at-centre and derived its own pan from
         *    the BIN-ROUNDED pan_bins. When the page was moved onto the device's
         *    real viewport the two orderings disagreed by 256 bins, which folded
         *    to 768 and showed up on the bench as the spectrum sitting exactly
         *    36 kHz low.
         *
         *  - The `% N` WRAPPED. The rotated payload spans dial +/-24 kHz, but the
         *    radio hears dial-36k..dial+12k, so the top 12 kHz of every frame was
         *    somebody else's spectrum and the bottom 12 kHz of real signal was
         *    never sent anywhere recoverable. That is #297, alive in the wire
         *    format long after the Tab5 stopped doing it.
         *
         * Sending raw bins lets the browser run the SAME mapping the Tab5 does -
         * viewBinAt() mirrors pan_view_x_to_bin() - so both screens locate a
         * signal identically and the browser can reach the whole capture window.
         *
         * ⚠ This is a WIRE FORMAT CHANGE. It is safe because the page is served
         * BY the device, so the two can never be out of step; but a browser tab
         * left open across a firmware update must be reloaded, and byte[1] is
         * not enough to tell it so.
         *
         * ⛔ The ZOOM path still fftshifts. dsp_set_zoom() has already mixed the
         * target to DC, pan_view deliberately does not describe it, and the
         * browser keeps its old centre-based path there. Do not "make it
         * consistent" without giving the browser a viewport for that path too. */
        const bool raw_bins = (decim == 1);
        for (int i = 0; i < N; i++) {
            int bin;
            if (raw_bins) {
                bin = i;                        /* untouched FFT order */
            } else {
                bin = (i < half) ? (i + half) : (i - half);
            }
            float db = spec_data[bin];
            if (db < WS_DB_MIN) db = WS_DB_MIN;
            else if (db > WS_DB_MAX) db = WS_DB_MAX;
            int q = (int)((db - WS_DB_MIN) * scale + 0.5f);
            s_payload[WS_HEADER_LEN + i] = (uint8_t)q;
        }

        /* S-meter trailer. The SAME dsp call, bin and width the Tab5's own
         * meter uses (render.c) and that status_handler reports, so the browser
         * and the glass cannot be reading different numbers - which is exactly
         * what they were doing, and what the operator reported on 2026-10-09.
         *
         * Sent raw, in 0.1 dB. The dBm -> S-unit conversion stays in ONE place
         * per screen and the wire carries the measurement, not a rendering. */
        {
            float    sig_dbm = 0.0f;
            int16_t  sig_q   = WS_SIGNAL_NONE;
            int vfo_bin = ((ui_get_if_bin_shift(DSP_FFT_SIZE) % DSP_FFT_SIZE)
                           + DSP_FFT_SIZE) % DSP_FFT_SIZE;
            if (dsp_get_peak_dbm_around_vfo(vfo_bin, 64, &sig_dbm) == ESP_OK) {
                long v = lroundf(sig_dbm * 10.0f);
                /* Clamp clear of the no-reading sentinel: -3276.8 dBm is not a
                   signal level anything can produce, but a sentinel that can
                   collide with a real value is a bug waiting for the one input
                   that produces it. */
                if (v < -32767) v = -32767;
                if (v >  32767) v =  32767;
                sig_q = (int16_t)v;
            }
            s_payload[WS_HEADER_LEN + WS_PAYLOAD_LEN]     = (uint8_t)((uint16_t)sig_q);
            s_payload[WS_HEADER_LEN + WS_PAYLOAD_LEN + 1] = (uint8_t)(((uint16_t)sig_q) >> 8);
        }
        /* Sampled HERE, beside the bins it describes, not when the frame is
         * queued: the two must name the same instant or the browser drops its
         * preview one frame early or late, which is the whole of the fault this
         * byte exists to end. */
        s_payload[WS_HEADER_LEN + WS_PAYLOAD_LEN + 2] = ui_view_seq8();

        /* The viewport, on every path - see WS_TRAILER_LEN. Sampled here with
         * the sequence byte and the bins, so a frame cannot describe one view
         * and be stamped with another. */
        {
            int64_t vlo = 0; int32_t vspan = 0;
            ui_screen_view_hz(&vlo, &vspan);
            ws_put_u32(&s_payload[WS_HEADER_LEN + WS_PAYLOAD_LEN + 3], (uint32_t)(int32_t)vlo);
            ws_put_u32(&s_payload[WS_HEADER_LEN + WS_PAYLOAD_LEN + 7], (uint32_t)vspan);
            /* The pan EXACTLY, not derived from lo. view_lo is snapped to a
             * whole Tab5 pixel by view_lo_snapped(), so lo + span/2 - dial is
             * up to half a pixel out - and a browser that sends that back as
             * its new pan walks the view a little on every single drag. Sending
             * the number the device actually holds removes the round trip
             * through the dial and the snap entirely. */
            ws_put_u32(&s_payload[WS_HEADER_LEN + WS_PAYLOAD_LEN + 11],
                       (uint32_t)(int32_t)ui_get_pan_offset_hz());
        }

        // Budget for finishing a frame we are already committed to. Deliberately
        // longer than one push period: dropping the session costs the browser a
        // ~2 s reconnect, so riding out a congestion burst is much cheaper than
        // being strict here.
        ws_tx_result_t tx = ws_send_binary(s_server, s_ws_fd, s_txbuf, WS_FRAME_LEN, 1500);

        if (tx == WS_TX_OK) {
            // ⛔ KEEP THIS SOCKET OUT OF THE LRU BIN. Without it httpd closes the
            // spectrum stream every few seconds and the browser shows
            // "reconnecting" - measured session lifetimes of 5.8-14.1 s on the
            // bench, with NO device-side close logged anywhere, which is what
            // sent this hunting through the network for a fault that was here.
            //
            // Verified by reading the PINNED IDF v5.4.4 source rather than
            // inferred: components/esp_http_server/src/httpd_sess.c updates
            // session->lru_counter in exactly ONE place, at the end of
            // httpd_sess_process(), i.e. when a request is RECEIVED on that
            // socket. httpd_sess_update_lru_counter() is a public helper that
            // the component itself never calls - it exists for cases like ours.
            // httpd_socket_send(), which this stream uses, does not touch it.
            //
            // Our socket only ever SENDS and never receives (control frames are
            // not subscribed), so its counter is frozen at the handshake while
            // every other request bumps the global one. It is therefore ALWAYS
            // the least-recently-used session, and with max_open_sockets=10 and
            // lru_purge_enable=true it is the one httpd evicts whenever the
            // table fills. The browser's own /api/status and /api/decodes polls
            // are enough to fill it, so the stream was being killed by the page
            // that was watching it.
            httpd_sess_update_lru_counter(s_server, s_ws_fd);
        }

        if (tx == WS_TX_SKIPPED) {
            // Nothing went out and the stream is still in sync. Count it, so a
            // link that is congested for a sustained period still ends the
            // session rather than showing a frozen page forever.
            TickType_t now_fail = xTaskGetTickCount();
            if (++fail_streak == 1) fail_streak_at = now_fail;
            uint32_t streak_ms = (uint32_t)(now_fail - fail_streak_at) * portTICK_PERIOD_MS;
            if (fail_streak < MAX_FAIL_STREAK && streak_ms < (uint32_t)MAX_FAIL_STREAK_MS)
                continue;
            ESP_LOGW(TAG, "send blocked fd=%d (%d in a row, %ums); closing session",
                     s_ws_fd, fail_streak, (unsigned)streak_ms);
            tx = WS_TX_DEAD;
        }

        if (tx == WS_TX_DEAD) {
            // Close the socket so its LWIP slot is freed (see takeover note above).
            int dead = s_ws_fd;
            s_closes++;
            s_session_active = false;
            s_ws_fd = -1;
            fail_streak = 0;
            fail_streak_at = 0;
            if (s_server && dead >= 0) httpd_sess_trigger_close(s_server, dead);
            continue;
        }
        fail_streak = 0;
        fail_streak_at = 0;

        /* ---- Demodulated audio (Sam W7STF, 2026-07-15) ---------------------
         *
         * A SEPARATE frame, sent only after the spectrum frame went out
         * cleanly. The ordering is deliberate: the spectrum is what every
         * browser came for and audio is what one of them asked for, so when
         * the link can only carry one of the two it must be the picture that
         * survives. ws_send_all() is all-or-nothing per frame, so a skipped
         * audio frame leaves the stream in sync - the browser inserts its own
         * silence from the sequence gap.
         *
         * ⚠ A FAILED AUDIO SEND IS NOT COUNTED AGAINST THE SESSION. The
         * fail-streak teardown exists for a dead socket, and this frame is
         * four times the size of the spectrum frame: letting it decide would
         * close sessions that are carrying the spectrum perfectly well. */
        if (rx_audio_web_is_enabled()) {
            /* Stereo uses the SAME byte ceiling (see WS_AUDIO_MAX_SAMPLES):
               1800 bytes is 900 instants of two ears. */
            const bool st = rx_audio_web_stereo();
            int n = rx_audio_web_read(s_audio_pcm, WS_AUDIO_MAX_SAMPLES, st);
            if (n > 0) {
                uint8_t *p = s_audio_txbuf + WS_WIRE_HDR_LEN;
                p[0] = st ? WS_FRAME_TYPE_AUDIO_ST : WS_FRAME_TYPE_AUDIO;
                p[1] = 0;                                  /* reserved */
                p[2] = (uint8_t)s_audio_seq;
                p[3] = (uint8_t)(s_audio_seq >> 8);
                p[4] = (uint8_t)RX_AUDIO_WEB_RATE_HZ;      /* the frame says its */
                p[5] = (uint8_t)(RX_AUDIO_WEB_RATE_HZ >> 8); /* own rate */
                s_audio_seq++;
                for (int i = 0; i < n; i++)
                    p[WS_AUDIO_HDR_LEN + i] = webaud_mulaw_encode(s_audio_pcm[i]);

                ws_tx_result_t atx = ws_send_binary(s_server, s_ws_fd, s_audio_txbuf,
                                                    (size_t)(WS_AUDIO_HDR_LEN + n), 1500);
                if (atx == WS_TX_OK) s_audio_frames++;
                /* ⛔ A SKIPPED SEND IS A SILENT LOSS WITHOUT THIS. These
                 * samples are already OUT of the ring - the read drained them
                 * before the send was attempted - so a congested link threw
                 * away audio that no counter anywhere could see, which is the
                 * same trap #189 documents for the silent USB patches. Charge
                 * them to the drop count, where they belong. */
                else s_audio_tx_lost += (uint32_t)n;
            }
        }

        sent++;
        TickType_t now = xTaskGetTickCount();
        /* 60 s window, was 5 s (log audit 2026-09-13): 12 lines a minute for as
         * long as a browser watched. A teardown is logged where it happens. */
        if ((now - fps_at) >= pdMS_TO_TICKS(60000)) {
            float fps = (float)sent * 1000.0f / (float)pdTICKS_TO_MS(now - fps_at);
            // `partial` counts frames that needed more than one send() to go out.
            // Every one of those was, before this fix, a silently corrupted stream
            // and therefore a browser-side disconnect a moment later. A non-zero
            // count here is the fix working, NOT a fault.
            if (s_audio_frames || rx_audio_web_is_enabled())
                ESP_LOGI(TAG, "tx %.1f fps (partial writes healed: %u), audio %u frames, "
                              "%u samples dropped at the device, %u lost on the link",
                         fps, (unsigned)s_partial_writes, (unsigned)s_audio_frames,
                         (unsigned)rx_audio_web_dropped(), (unsigned)s_audio_tx_lost);
            else
                ESP_LOGI(TAG, "tx %.1f fps (partial writes healed: %u)",
                         fps, (unsigned)s_partial_writes);
            s_audio_frames = 0;
            sent = 0;
            fps_at = now;
        }
    }
}

unsigned webserver_ws_push_stack_headroom(void)
{
    if (!s_push_task) return 0;
    return (unsigned)(uxTaskGetStackHighWaterMark(s_push_task) * sizeof(StackType_t));
}

esp_err_t webserver_ws_start(httpd_handle_t server)
{
    if (!server) return ESP_ERR_INVALID_ARG;
    if (s_server) return ESP_OK;

    s_server         = server;
    s_session_active = false;
    s_ws_fd          = -1;

    static const httpd_uri_t uri_ws = {
        .uri                      = "/ws",
        .method                   = HTTP_GET,
        .handler                  = ws_uri_handler,
        .user_ctx                 = NULL,
        .is_websocket             = true,
        .handle_ws_control_frames = false,
    };
    esp_err_t err = httpd_register_uri_handler(server, &uri_ws);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register /ws: %s", esp_err_to_name(err));
        s_server = NULL;
        return err;
    }

    if (s_push_task == NULL) {
        // Priority kept below fft_task's 4 (dsp.c) - fft_task is the audio ring
        // buffer's sole consumer for both the panadapter spectrum and FT8
        // capture. At priority 5 this task could preempt it every 100 ms
        // whenever a browser tab is open, the same hazard class that
        // regressed FT8 decode yield via cw_audio_task (see CLAUDE.md).
        /* Size is WEB_WS_PUSH_STACK_SIZE in webserver.h, with the full
           measurement history. The short version, because the sequence is the
           lesson:
             2026-08-28 (#284): "peak use 848 B" -> cut 4352 to 3072.
             2026-09-06: raised back to 4096, with only 364 B of headroom left
               - so the real peak was ~3.7 KB, four times the 848 B the cut had
               been based on. The 848 B was a watermark taken before the deep
               path ran.
             2026-10-10: 3,164 B free again, which is NOT reassurance - it is
               the same roomy-looking watermark as in August. Raised to 6144.
           This stack stays INTERNAL deliberately - CLAUDE.md lists
           ws_push_task among the latency-critical tasks that must not take a
           PSRAM stack - so it is paid out of the scarce pool on purpose,
           because an overflow here corrupts a NEIGHBOUR and, with canary-only
           checking, says nothing when it does. That silence is why the margin
           is generous instead of fitted. */
        /* ⛔ TRIED core-1-vs-core-0 pinning here, 2026-09-23 - REVERTED, it made
         * LATE writes WORSE, not better. Theory was that this task, unpinned,
         * lands on core 1 and round-robins at equal priority (3) with
         * rx_audio_task/render_task, matching a measured LATE-write increase
         * with a browser attached (render.c even has a standing comment
         * predicting this exact risk). Pinning this task to core 0 measured
         * clean: core 1 idle rose 25%->40-47% (confirming the pin worked), but
         * LATE writes rose too, 10-11/450 -> 20-24/450, same bench, same
         * firmware otherwise, past boot transients. So core-1 scheduling
         * contention with THIS task is not the mechanism - do not re-try this
         * exact change without new evidence. The actual cause of the browser-
         * attached breakup is still open. */
        /* ⛔ A FAILURE HERE IS NOT FINAL - see ws_ensure_push_task(). */
        ws_ensure_push_task();
    }

    ESP_LOGI(TAG, "WS /ws ready (push task %s, target %d ms period)",
             s_push_task ? "running" : "NOT created yet - retried when a browser connects",
             WS_PUSH_PERIOD_MS);
    return ESP_OK;
}

void webserver_ws_stop(void)
{
    if (!s_server) return;
    s_session_active = false;
    s_ws_fd = -1;
    s_server = NULL;
    // Leave the push task running idle -- it will pick up the next start cleanly.
    ESP_LOGI(TAG, "WS stopped");
}

// #217: the WS health counters, for /api/status. Read-only snapshot; a torn
// read is harmless here because these only ever increase and are for eyeballing
// against a reported stall, not for control flow.
void webserver_ws_stats(uint32_t *sessions, uint32_t *takeovers,
                        uint32_t *closes, uint32_t *partial)
{
    if (sessions)  *sessions  = s_sessions;
    if (takeovers) *takeovers = s_takeovers;
    if (closes)    *closes    = s_closes;
    if (partial)   *partial   = s_partial_writes;
}
