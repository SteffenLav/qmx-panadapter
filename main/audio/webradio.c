// Web-radio player. See webradio.h for the ownership rules and why this
// borrows the speaker instead of opening a channel.
//
// ⛔ SHAPE: A READER TASK, A RING BUFFER, AND A DECODE TASK - and the first
// cut of this file got that wrong deliberately, which is why it is written
// down at length.
//
// The first version used ONE task for fetch, decode and write, and its header
// comment argued for it: "the codec write blocks and paces the loop for free,
// so a second task would add a buffer, a semaphore and a second stack to
// solve a problem this does not have." It broke up continuously, and the
// argument was backwards. In one task, EVERY WAIT FOR THE NETWORK IS A GAP AT
// THE SPEAKER: while the loop sat in read_full() waiting for its next 12.3 KB
// - 768 ms of audio at 128 kbps - the only thing feeding the codec was the
// I2S DMA ring, which is dma_desc_num 12 x dma_frame_num 320 = 80 ms.
//
// ⛔ CPU WAS NOT THE CAUSE, AND ONE FIX ALREADY MISSED BECAUSE OF THAT. The
// first diagnosis blamed a memmove-per-byte in the resync path. That WAS a
// real fault and it is fixed (ea93df76), but it was not what the operator
// heard: a task BLOCKED on a socket is not busy, so cpu_stats could never see
// this. Measured on field 2026-11-01, idle1 while playing (61-85%) is
// indistinguishable from idle1 while stopped (54-89%).
//
// ⭐ IT WAS SETTLED BY COMPARISON, NOT BY THEORY. (⚠ HISTORY: this paragraph
// is the 2026-11-01 investigation, when the decoder here was still Helix. It
// is kept because the fix it produced - the ring below - is still the design.
// The decoder was swapped to minimp3 on 2026-11-18 for licence reasons; see
// the include block.) dmatking/esp32-p4-webradio
// v2.0.1 runs the same Helix decoder on the same Tab5 and sounds perfect; the
// operator had it cable-flashed on the field bench the same day. Reading its
// source (main/stream.c, main/mp3_decoder.c) the difference is one thing:
//   - a reader task that reads 2048 B at a time, and
//   - a 64 KB FreeRTOS stream buffer - FOUR SECONDS at 128 kbps - between it
//     and a decode task that pulls with a 100 ms timeout.
// Its I2S DMA ring is the IDF default 6 x 240 = 30 ms, SHALLOWER than ours,
// so the DMA depth was never the difference. Four seconds of decoupling was.
//
// ⚠ Two parts of its design we CANNOT copy. It calls
// audio_set_sample_rate() per stream and reopens the codec at the stream's
// rate; ours is opened once at boot at 48 kHz and cannot be reopened
// (webradio.h says why), so the resampler below stays. And its reader drops
// an ICY block that straddles two reads; the state machine below carries it
// instead, because dropping it loses audio, not just a title.
#include "webradio.h"

#include "rx_audio.h"
#include "net/radio_browser.h"   /* rb_text_to_latin1 - one sanitiser, two callers */
#include "dsp/dsp.h"              /* DSP_SAMPLE_RATE_HZ - the channel's rate   */

#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "freertos/idf_additions.h"   /* xStreamBufferCreateWithCaps - PSRAM */
#include "util/psram_task.h"          /* reapable tasks - see webradio_play() */

/* ---- the decoder: minimp3, CC0, vendored at components/minimp3 ----------
 *
 * ⛔ IT REPLACED HELIX ON 2026-11-18 FOR ONE REASON: THE LICENCE. This
 * firmware is GPL-3 (relicensed 2026-10-09 for the JS8 coding tables).
 * chmorgan/esp-libhelix-mp3 is labelled Apache-2.0 on the Component
 * Registry, but that covers the wrapper only - its submodule ships
 * RealNetworks' Helix DNA decoder under the RealNetworks Public Source
 * License 1.0, which is copyleft over combined works (§4.1) and
 * GPL-incompatible. minimp3 is CC0 1.0: no copyleft, no disclosure, no
 * attribution, no notice.
 *
 * ⛔ IT IS NOT A PERFORMANCE FIX, AND NOTHING BELOW CLAIMS IT IS. The
 * 95.8%-of-core-1 break-up measured on 2026-11-01 was memory PLACEMENT - see
 * the long note at webradio_task() - and a standing patch fixed it by moving
 * Helix's hot buffers to PSRAM. That patch is deleted along with the library.
 * minimp3 is a FLOAT decoder where Helix was fixed-point, and its speed on
 * this chip is UNMEASURED. Do not read this swap as an audio improvement in
 * either direction until something has run on a Tab5.
 *
 * ⛔ IT IS NOT REENTRANT. The vendored header's one local modification makes
 * the 16,256 B per-call scratch a static so it can live in PSRAM instead of
 * on this task's 12,288 B internal-RAM stack, where it would not have fit at
 * all. One stream, one task; do not add a second caller. */
#include "minimp3.h"
#include "minimp3_impl.h"         /* where the scratch landed - print it */
#include "util/mem_where.h"       /* LP SRAM is not L2. T133/T134 */

#include <stdlib.h>
#include <string.h>
#include <strings.h>              /* strcasecmp - the ICY header is any case */

static const char *TAG = "webradio";

/* ---- state, written by the tasks and read by LVGL -----------------------
 *
 * Plain variables behind no lock, and that is a decision rather than an
 * oversight: every reader is a 1 Hz repaint that can tolerate a torn string
 * for one frame, and the alternative - a mutex taken on the audio path - buys
 * a repaint nothing can see at the cost of a lock in the decode loop. The
 * strings are only ever written whole, by one writer. */
static volatile webradio_state_t s_state  = WEBRADIO_STOPPED;
static volatile bool             s_paused = false;
static volatile bool             s_stop_req = false;
static TaskHandle_t              s_task   = NULL;   /* decoder */
static TaskHandle_t              s_net    = NULL;   /* reader  */
static volatile bool             s_net_done = true;
/* The Web radio window is open: reader and decoder run above fft_task (4) and
 * rx_audio on core 1. Measured 2026-12-18: the 320 kbps reader waited ~1 s of
 * every second inside read() with core 1 idle at 10-19 %. */
static volatile bool             s_boost  = false;
#define WR_PRIO_NET_BOOST  5
#define WR_PRIO_DEC_BOOST  6

static void apply_boost(void)
{
    if (s_net && !s_net_done)
        vTaskPrioritySet(s_net, s_boost ? WR_PRIO_NET_BOOST : tskIDLE_PRIORITY + 2);
    if (s_task)
        vTaskPrioritySet(s_task, s_boost ? WR_PRIO_DEC_BOOST : tskIDLE_PRIORITY + 3);
}

void webradio_set_boost(bool on)
{
    s_boost = on;
    apply_boost();
}

static char s_url[192]   = "";
static char s_name[64]   = "";   /* UTF-8: RB_NAME_LEN, and for the same reason */
/* ⚠ BYTES, NOT CHARACTERS, and the operator asked for the whole title to be
 * visible. A Danish programme blurb runs well past 96 bytes once æøå cost two
 * each - his screenshot was cut mid-word at the old size. */
static char s_title[224] = "";
static char s_err[80]    = "";

/* ---- buffers ------------------------------------------------------------
 *
 * ⛔ ALL IN PSRAM. Internal RAM on this board runs within ~30 KB of empty
 * (#65) and none of this is DMA - including the ring, which is why it is
 * created with xStreamBufferCreateWithCaps() and NOT xStreamBufferCreate(),
 * whose buffer would come out of the internal heap.
 *
 * RING_BYTES is the jitter buffer and the whole point of this file's second
 * version: 64 KB = 4.0 s at 128 kbps, the same figure the reference uses.
 *
 * ⛔ IN_BYTES IS 16 KB BECAUSE minimp3 ASKS FOR IT, and it is not the 7.7 KB
 * that was enough for Helix. minimp3's README: "Short buffers may cause false
 * sync and can produce 'squealing' artefacts. The bigger the size of the
 * input buffer, the more reliable the sync procedure. We recommend having as
 * many as 10 consecutive MP3 frames (~16KB) in the input buffer at a time."
 * Its sync check (mp3d_match_frame) walks up to MAX_FRAME_SYNC_MATCHES = 10
 * headers forward before it believes a sync, so a buffer short of that many
 * frames makes it accept weaker evidence. The buffer is in PSRAM and costs
 * nothing scarce, so there is no reason to clip it. */
#define RING_BYTES  (64 * 1024)
#define NET_CHUNK   2048                       /* one socket read - 128 ms   */
#define IN_BYTES    (16 * 1024)                /* ~10 frames at 128 kbps     */
#define PCM_SAMPLES MINIMP3_MAX_SAMPLES_PER_FRAME         /* one frame, 2304 */

/* ⛔ DO NOT CALL THE DECODER WITH LESS THAN ONE WHOLE FRAME IN THE BUFFER.
 *
 * Read from mp3dec_decode_frame(): when mp3d_find_frame() locates a valid
 * header but the frame runs past the end of the buffer, it does NOT report
 * "insufficient data" - it keeps scanning, finds nothing it can confirm, and
 * returns frame_bytes = mp3_bytes. The caller, obeying the documented rule to
 * drop frame_bytes, would then THROW THE WHOLE BUFFER AWAY, which is an
 * audible hole plus a resync. Only the three-case contract in the README is
 * documented; this is from the source.
 *
 * So the loop waits for this much before calling. The largest MP3 frame is
 * 320 kbps at 32 kHz = 1440 B plus a padding byte, and free format can reach
 * MAX_FREE_FORMAT_FRAME_SIZE = 2304; 4 KB clears both with a header's margin.
 * The only call below this threshold is the deliberate end-of-stream flush,
 * where discarding a partial trailing frame is the correct outcome. */
#define DEC_MIN_BYTES 4096
/* The resampler expands when the stream is slower than the channel: 48/8 kHz
 * is the worst legal MPEG2.5 case, and a truncated write is a click, so this
 * is sized for it rather than clipped. */
#define OUT_FRAMES  (PCM_SAMPLES * 3)

static uint8_t             *s_in;
static int16_t             *s_pcm;
static int16_t             *s_out;
static StreamBufferHandle_t s_ring;

/* ---- ICY metadata -------------------------------------------------------
 *
 * The server interleaves a metadata block every `icy-metaint` bytes of audio:
 * one length byte (in 16-byte units) then that many bytes of text, usually
 * "StreamTitle=" followed by a quoted string. It is how the programme or
 * track name reaches the screen, and it is the only source for it - the
 * directory knows the station, never what is on it right now.
 *
 * ⛔ THIS RUNS IN THE READER, NOT THE DECODER. The ring must carry audio and
 * nothing else, or the decoder has to resync over every title the server
 * sends. */
static int s_metaint = 0;          /* 0 = the server sends none */
static int s_until_meta = 0;
static int s_meta_need = 0;        /* >0 while a block is being assembled */
static int s_meta_have = 0;
static char *s_meta;               /* 4096 B, PSRAM - a block caps at 4080 */

static void icy_take_title(const char *block)
{
    const char *p = strstr(block, "StreamTitle=");
    if (!p) return;
    p += 12;
    char q = *p;
    if (q != '\'' && q != '"') return;
    p++;
    const char *e = strchr(p, q);
    if (!e) return;
    int n = (int)(e - p);
    if (n < 0) return;
    if (n >= (int)sizeof(s_title)) n = (int)sizeof(s_title) - 1;
    /* Whole write, never a partial one - the repaint has no lock. */
    char tmp[sizeof(s_title)];
    memcpy(tmp, p, (size_t)n);
    tmp[n] = '\0';
    /* ⛔ THE SAME SANITISER THE STATION NAME GETS, and for a day it did not.
     * Names were folded to ASCII in radio_browser.c while the title was
     * copied through untouched, so the title - and only the title - drew
     * squares where æøå should be. The operator photographed it. Now both go
     * through one function, which also handles the ISO-8859-1 that plenty of
     * Icecast servers send instead of UTF-8. */
    rb_text_to_latin1(tmp, s_title, (int)sizeof(s_title));
    ESP_LOGI(TAG, "ICY title: '%s'", s_title);
}

/* ---- resampling ---------------------------------------------------------
 *
 * ⛔ THE CHANNEL IS 48 kHz AND CANNOT BE REOPENED (webradio.h says why), so a
 * 44.1 kHz stream has to be converted here. Linear interpolation between
 * neighbouring samples.
 *
 * ⭐ THE PHASE CARRIES A SAMPLE, NOT JUST A FRACTION. The first cut ended
 * each block with `s_phase -= src_frames; if (s_phase < 0) s_phase = 0;` -
 * and after a 1152-sample block at 44.1 kHz the true phase IS negative
 * (-0.8), because the next output sample falls BETWEEN the last input sample
 * of this block and the first of the next. Clamping it to zero threw that
 * away and restarted at src[0]: a slip of up to one sample 38 times a second,
 * on top of a 0.07% rate error. So the last input frame is carried in s_tail
 * and index -1 means "that sample".
 *
 * ⚠ IT IS LINEAR, and that is all it is. There is no anti-imaging filter, so
 * this adds high-frequency junk a proper resampler would not. For a speaker on
 * a workbench playing a 128 kbps stream that is inaudible against the codec's
 * own artefacts; it is written down because somebody will one day wonder why
 * this is not a polyphase filter, and the answer is cost, not oversight.
 *
 * Returns frames written to `dst`. */
static float   s_phase = 0.0f;
static int16_t s_tail[2] = { 0, 0 };

static int resample_to_channel(const int16_t *src, int src_frames, int src_rate,
                               int16_t *dst, int dst_cap_frames)
{
    if (src_frames <= 0) return 0;
    if (src_rate == DSP_SAMPLE_RATE_HZ) {
        int n = src_frames < dst_cap_frames ? src_frames : dst_cap_frames;
        memcpy(dst, src, (size_t)n * 2 * sizeof(int16_t));
        /* Keep the carry current even on the pass-through, or a stream that
         * changes rate mid-play interpolates from a sample that is minutes
         * old. One click, but it costs two stores to not have it. */
        s_tail[0] = src[(src_frames - 1) * 2];
        s_tail[1] = src[(src_frames - 1) * 2 + 1];
        s_phase = 0.0f;
        return n;
    }
    const float step = (float)src_rate / (float)DSP_SAMPLE_RATE_HZ;
    int o = 0;
    while (o < dst_cap_frames) {
        /* s_phase lives in [-1, src_frames): -1 addresses the carried frame. */
        int i = (s_phase < 0.0f) ? -1 : (int)s_phase;
        if (i >= src_frames - 1) break;
        float f = s_phase - (float)i;
        for (int c = 0; c < 2; c++) {
            int a = (i < 0) ? s_tail[c] : src[i * 2 + c];
            int b = src[(i + 1) * 2 + c];
            dst[o * 2 + c] = (int16_t)(a + (int)((b - a) * f));
        }
        o++;
        s_phase += step;
    }
    s_phase -= (float)src_frames;
    s_tail[0] = src[(src_frames - 1) * 2];
    s_tail[1] = src[(src_frames - 1) * 2 + 1];
    return o;
}

static void set_err(const char *msg)
{
    snprintf(s_err, sizeof(s_err), "%s", msg ? msg : "");
    s_state = WEBRADIO_ERROR;
    ESP_LOGW(TAG, "%s", s_err);
}

/* =========================================================================
 * THE READER. Socket -> ICY de-interleave -> ring. Never touches the codec.
 * ========================================================================= */

/* Push audio into the ring, splitting out ICY blocks as they arrive. `len` is
 * raw body bytes. A block that straddles two reads is assembled in s_meta. */
static void feed_ring(const uint8_t *d, int len)
{
    while (len > 0 && !s_stop_req) {
        if (s_meta_need > 0) {                      /* mid-block */
            int n = s_meta_need - s_meta_have;
            if (n > len) n = len;
            memcpy(s_meta + s_meta_have, d, (size_t)n);
            s_meta_have += n; d += n; len -= n;
            if (s_meta_have == s_meta_need) {
                s_meta[s_meta_need] = '\0';
                icy_take_title(s_meta);
                s_meta_need = s_meta_have = 0;
                s_until_meta = s_metaint;
            }
            continue;
        }
        if (s_metaint > 0 && s_until_meta == 0) {    /* the length byte */
            int mlen = (int)(*d) * 16;
            d++; len--;
            if (mlen > 0) { s_meta_need = mlen; s_meta_have = 0; }
            else          { s_until_meta = s_metaint; }
            continue;
        }
        int chunk = len;
        if (s_metaint > 0 && chunk > s_until_meta) chunk = s_until_meta;
        /* A short blocking window so a stop is noticed promptly. The ring is
         * 4 s deep, so a full ring means the decoder has stopped taking, not
         * that the reader is early. */
        size_t w = xStreamBufferSend(s_ring, d, (size_t)chunk,
                                     pdMS_TO_TICKS(100));
        d += w; len -= (int)w;
        if (s_metaint > 0) s_until_meta -= (int)w;
        if (w == 0) {
            if (s_stop_req) break;
            ESP_LOGW(TAG, "ring full - dropping %d B", chunk);
            break;
        }
    }
}

/* ⛔⛔ THE METAINT MUST COME FROM AN EVENT HANDLER, AND THIS COST A WHOLE
 * SESSION.
 *
 * The first cut read it with esp_http_client_get_header("icy-metaint") after
 * fetch_headers(). That returns nothing for an arbitrary response header in
 * the open()/fetch_headers() streaming flow, so s_metaint stayed 0 FOREVER -
 * and 0 means "this server sends no metadata", which is a legitimate state.
 * So the player silently fed every ICY block into the decoder as audio.
 *
 * MEASURED, field 2026-11-01: one corrupt MP3 frame per metadata interval -
 * resyncs at out samples 46394, 141688, 378670, 426318, 472711, 568005,
 * 902790, whose spacing is an exact multiple of 38 MP3 frames = one metaint
 * of 16000 B at 128 kbps. The operator heard it as a click every 1-3 s. The
 * whole ICY de-interleaver below is correct - it was simply never switched on.
 *
 * ⛔ TWO INSTRUMENTS AGREED AND BOTH WERE WRONG about where to look: the
 * audio we hand the codec is clean, and both clocks are within ppm, because
 * the damage is one byte in the BITSTREAM, upstream of all of it. What found
 * it was that our firmware had never once logged "ICY metaint" - the 16 lines
 * in the capture all carry the tag `stream:`, which is the third-party image
 * this bench ran for part of that day. A log line that never appears is
 * evidence; absence of a title was too, and nobody read either for hours.
 *
 * radio_browser.c in this project already did it this way, and so does the
 * reference (dmatking/esp32-p4-webradio, main/stream.c). Both were in front
 * of me. */
/* ⛔⛔ AND THE SAME TRAP TOOK THE REDIRECTS, WHICH I DID NOT SWEEP FOR.
 *
 * The Location header was read with esp_http_client_get_header() too, so it
 * was never found either and EVERY redirecting station died on "Station
 * redirected us nowhere". MEASURED in the capture 2026-11-01: "redirect
 * followed" 0 times, "redirected us nowhere" 14 - the redirect path had
 * never once worked, which the operator saw as "a lot of stations lead to
 * absolutely nothing". Station directories are full of 3xx.
 *
 * The lesson is the sweep, not the header: when get_header() turned out to be
 * the wrong API for icy-metaint, the other get_header() call in the same
 * function should have been fixed in the same change. */
static char s_location[256];

static esp_err_t webradio_http_ev(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_HEADER && evt->header_key && evt->header_value) {
        if (strcasecmp(evt->header_key, "icy-metaint") == 0) {
            s_metaint = atoi(evt->header_value);
            if (s_metaint < 0) s_metaint = 0;
            s_until_meta = s_metaint;
            s_meta_need = s_meta_have = 0;
            ESP_LOGI(TAG, "ICY metaint = %d", s_metaint);
        } else if (strcasecmp(evt->header_key, "Location") == 0) {
            snprintf(s_location, sizeof(s_location), "%s", evt->header_value);
        }
    }
    return ESP_OK;
}

/* Resolve a Location against the URL it came from. A bare path is legal in
 * HTTP and common on Icecast relays ("/stream.mp3"), and treating one as an
 * absolute URL is how a working station becomes a dead row. */
static void resolve_url(const char *base, const char *loc, char *out, size_t cap)
{
    if (!loc || !loc[0]) { out[0] = '\0'; return; }
    if (strncasecmp(loc, "http://", 7) == 0 || strncasecmp(loc, "https://", 8) == 0) {
        snprintf(out, cap, "%s", loc);
        return;
    }
    const char *scheme_end = strstr(base, "://");
    if (!scheme_end) { snprintf(out, cap, "%s", loc); return; }
    const char *host = scheme_end + 3;
    const char *slash = strchr(host, '/');
    size_t root = slash ? (size_t)(slash - base) : strlen(base);

    if (loc[0] == '/') {
        snprintf(out, cap, "%.*s%s", (int)root, base, loc);
    } else {
        /* Relative to the directory of the current path. */
        const char *last = slash ? strrchr(slash, '/') : NULL;
        size_t dir = last ? (size_t)(last - base) + 1 : root;
        snprintf(out, cap, "%.*s%s%s", (int)dir, base,
                 (dir == root) ? "/" : "", loc);
    }
}

static void webradio_net_task(void *arg)
{
    (void)arg;
    esp_http_client_handle_t cl = NULL;

    s_metaint = s_until_meta = 0;
    s_meta_need = s_meta_have = 0;

    esp_http_client_config_t hc = {
        .url                         = s_url,
        .timeout_ms                  = 10000,
        .buffer_size                 = NET_CHUNK,
        .event_handler               = webradio_http_ev,
        /* Same trap as radio_browser.c: a NULL bundle is not "no verification",
         * it is a client esp-tls refuses to create. Most Icecast streams are
         * plain http and never reach this, but url_resolved from the directory
         * is https often enough to matter. */
        .crt_bundle_attach           = esp_crt_bundle_attach,
    };
    cl = esp_http_client_init(&hc);
    if (!cl) { set_err("Could not start the stream"); goto done; }

    /* Ask for the metadata. A server that does not do ICY simply omits the
     * header and s_metaint stays 0, which the reader treats as "all audio". */
    esp_http_client_set_header(cl, "Icy-MetaData", "1");
    esp_http_client_set_header(cl, "User-Agent", "qmx-panadapter/1.0");

    /* ⛔ REDIRECTS ARE OURS TO FOLLOW HERE. esp_http_client only chases them
     * inside _perform(); this opens the connection by hand so it can stream,
     * and a 3xx therefore arrives raw. Station directories are full of them -
     * the first station tried on the bench, SR P4 Malmohus, answered 302 and
     * the player reported "Station refused us (HTTP 302)" (2026-11-01).
     *
     * Bounded at four hops: a redirect loop must not spin a task that owns
     * the speaker. */
    int status = 0;
    /* The URL each hop is relative to; starts as the station's own. */
    char cur[sizeof(s_url)];
    snprintf(cur, sizeof(cur), "%s", s_url);
    for (int hop = 0; hop < 4; hop++) {
        /* ⛔ CLEARED PER HOP. The handler fires on the 3xx response too, and a
         * metaint carried over from a redirect that the final host does not
         * use would misalign every block from the first byte. */
        s_metaint = s_until_meta = 0;
        s_meta_need = s_meta_have = 0;
        s_location[0] = '\0';
        if (esp_http_client_open(cl, 0) != ESP_OK) { set_err("Station did not answer"); goto done; }
        (void)esp_http_client_fetch_headers(cl);
        status = esp_http_client_get_status_code(cl);
        if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308)
            break;
        if (!s_location[0]) {
            set_err("Station redirected us nowhere");
            goto done;
        }
        char next[sizeof(s_url)];
        resolve_url(cur, s_location, next, sizeof(next));
        if (!next[0]) { set_err("Station redirected us nowhere"); goto done; }
        ESP_LOGI(TAG, "redirect %d -> %s", status, next);
        snprintf(cur, sizeof(cur), "%s", next);
        esp_http_client_close(cl);
        if (esp_http_client_set_url(cl, next) != ESP_OK) {
            set_err("That redirect is not a URL we can follow");
            goto done;
        }
        /* ⚠ The header does not survive a redirect - ask again, or the new
         * host sends no ICY and the title pane stays empty for that station
         * only, which reads as a station fault. */
        esp_http_client_set_header(cl, "Icy-MetaData", "1");
    }
    if (status != 200) {
        char m[64];
        snprintf(m, sizeof(m), "Station refused us (HTTP %d)", status);
        set_err(m);
        goto done;
    }
    /* ⛔ SAY SO WHEN THERE IS NONE. metaint 0 is a legitimate state - plenty
     * of servers send no metadata - which is exactly why its silence hid the
     * fault above for a whole session. WARN, because on a station that DOES
     * advertise it, 0 means the handler never fired and every block is about
     * to be decoded as audio. */
    if (s_metaint > 0)
        ESP_LOGI(TAG, "ICY: metadata every %d B of audio", s_metaint);
    else
        ESP_LOGW(TAG, "ICY: this station sent no icy-metaint - no track titles, "
                      "and if it is interleaving blocks anyway they WILL be "
                      "decoded as audio");

    {
        uint8_t *buf = heap_caps_malloc(NET_CHUNK, MALLOC_CAP_SPIRAM);
        if (!buf) { set_err("No PSRAM for the reader"); goto done; }
        /* ⭐ THE NETWORK SIDE OF THE STREAM, ONCE A SECOND. The decoder line
         * shows a starved ring but cannot say whether the socket delivered
         * less than the stream's rate or the reader was late. 2026-12-18: a
         * 320 kbps station (40 KB/s) decoded only 80 % of its frames while the
         * server, read from the PC, delivered 40.0 KB/s steady. `net` is what
         * THIS socket delivered; `rd` is time spent waiting inside
         * esp_http_client_read(). B/s under the stream's rate with rd near
         * 1000 ms = the connection is the limit, not the CPU. */
        uint32_t nb = 0, nrd = 0; int64_t t_rd = 0, rd_max = 0;
        int64_t t_win = esp_timer_get_time();
        while (!s_stop_req) {
            int64_t t0 = esp_timer_get_time();
            int n = esp_http_client_read(cl, (char *)buf, NET_CHUNK);
            int64_t dt = esp_timer_get_time() - t0;
            t_rd += dt; if (dt > rd_max) rd_max = dt;
            if (n < 0) { set_err("The stream dropped"); break; }
            if (n == 0) { if (!s_stop_req) set_err("The stream ended"); break; }
            nb += (uint32_t)n; nrd++;
            feed_ring(buf, n);
            int64_t now = esp_timer_get_time();
            if (now - t_win >= 1000000) {
                ESP_LOGI(TAG, "net: %u B/s in %u reads | wait in read %d ms, longest %d ms",
                         (unsigned)((uint64_t)nb * 1000000 / (uint64_t)(now - t_win)),
                         (unsigned)nrd, (int)(t_rd / 1000), (int)(rd_max / 1000));
                nb = nrd = 0; t_rd = rd_max = 0; t_win = now;
            }
        }
        heap_caps_free(buf);
    }

done:
    if (cl) { esp_http_client_close(cl); esp_http_client_cleanup(cl); }
    s_net = NULL;
    s_net_done = true;
    ESP_LOGI(TAG, "reader exit");
    psram_task_park();          /* NOT vTaskDelete - see webradio_play() */
}

/* =========================================================================
 * THE DECODER. Ring -> minimp3 -> resample -> codec. Never touches the socket.
 * ========================================================================= */

/* ⭐ ONE LINE A SECOND, AND IT IS THE INSTRUMENT THIS FILE WAS MISSING.
 *
 * The first version's break-up was invisible to every counter on the device:
 * cpu_stats reads per-core IDLE, and a task blocked on a socket is not busy,
 * so idle1 while playing could not be told from idle1 while stopped. What
 * starvation actually looks like is `frames` below falling short of
 * DSP_SAMPLE_RATE_HZ and `ring` sitting near zero. Both are free to collect:
 * four esp_timer reads and a counter per frame. */
typedef struct {
    int64_t  t_ring, t_dec, t_wr;      /* us spent in each stage             */
    uint32_t frames;                   /* PCM frames handed to the codec     */
    uint32_t ring_min, ring_max;       /* bytes held in the jitter buffer    */
    uint64_t ring_sum; uint32_t ring_n;
    uint32_t resync, underflow;
    /* ⭐ THE GAP IS THE GLITCH, and totals cannot show it. "ms dec 165" and
     * "frames 99%" were both healthy while the operator still heard a click
     * every 1-3 s (2026-11-01): a 100 ms stall once a second is 10% of the
     * second and rounds away in every average on this line, but the I2S DMA
     * ring is dma_desc_num 12 x dma_frame_num 320 = 80 ms, so ANY gap past
     * that is a hole in the audio. Same reasoning as rx_audio.c's
     * `write late N/M` counters, and the same threshold logic. */
    int64_t  gap_max_us;
    uint32_t gap_late;                 /* gaps over GAP_LATE_US              */
    uint32_t writes;
    /* ⭐ THE UNDERRUN PROXY. esp_codec_dev_write() blocks until the DMA ring
     * has room, so in steady state every write takes about one frame period.
     * A write that returns in near-zero time means the ring had a whole frame
     * of space free - i.e. it had just DRAINED, which is an underrun and is
     * what the speaker hears. No API exposes the ring level, and the gap
     * metric cannot see this because the gap stays one frame wide either way. */
    int64_t  wr_min_us;
    uint32_t wr_fast;                  /* writes that returned under 5 ms     */
} dec_stats_t;

/* 60 ms: under the 80 ms the DMA ring holds, so a "late" write is a warning
 * rather than an already-audible hole. */
#define GAP_LATE_US 60000

static int64_t s_last_write_us = 0;

/* ⛔ THE ONE MEASUREMENT NOBODY HAS TAKEN ON THIS BOARD: the TRUE rate of
 * each clock, against esp_timer.
 *
 * Three instruments were blind in turn, each in exactly the region the next
 * fault lived in (2026-11-01): cpu_stats reads per-core IDLE, so a task
 * blocked on a socket is invisible; the per-write gap below returns as soon
 * as the DMA ring has room, so it cannot see an underrun; and rxcap records
 * what we HAND the codec, so it cannot see anything the I2S does afterwards.
 * The captured samples came back clean while the operator still heard a
 * glitch every 1-3 s, which puts the fault past all three.
 *
 * What is left is a clock mismatch. The resampler converts by a FIXED
 * 44100/48000, so if either clock is not its nominal value we over- or
 * under-feed for ever. Both are measurable here because the codec write
 * paces this loop: out_frames/elapsed IS the I2S rate, and
 * mp3_frames*1152/elapsed IS the encoder's rate. Cumulative since play
 * started, so a minute resolves it to five digits - a per-second window
 * cannot, which is why "frames 99%" sat in the log for hours meaning
 * nothing. */
static int64_t  s_play_t0_us   = 0;
static uint64_t s_tot_out      = 0;   /* PCM frames handed to the codec */
static uint64_t s_tot_in       = 0;   /* input sample frames decoded   */
static uint64_t s_tot_mp3      = 0;   /* MP3 frames decoded            */
static int      s_tot_src_rate = 0;   /* the stream's nominal rate     */
static int64_t  s_rate_next_us = 0;

static void stats_report(dec_stats_t *s, int64_t window_us)
{
    if (window_us <= 0) return;
    unsigned want = (unsigned)((uint64_t)DSP_SAMPLE_RATE_HZ * (uint64_t)window_us / 1000000ULL);
    unsigned pct  = want ? (unsigned)((uint64_t)s->frames * 100 / want) : 0;
    ESP_LOGI(TAG, "loop: ring %u/%u/%u B of %d | frames %u of %u (%u%%) | "
                  "ms ring %d dec %d write %d (min %d, fast %u) | "
                  "gap max %d ms late %u/%u | resync %u underflow %u | stack %u B free",
             (unsigned)(s->ring_n ? s->ring_min : 0),
             (unsigned)(s->ring_n ? s->ring_sum / s->ring_n : 0),
             (unsigned)s->ring_max, RING_BYTES,
             (unsigned)s->frames, want, pct,
             (int)(s->t_ring / 1000), (int)(s->t_dec / 1000), (int)(s->t_wr / 1000),
             (int)(s->writes ? s->wr_min_us / 1000 : 0), (unsigned)s->wr_fast,
             (int)(s->gap_max_us / 1000), (unsigned)s->gap_late, (unsigned)s->writes,
             (unsigned)s->resync, (unsigned)s->underflow,
             /* ⭐ THE HEADROOM ON THIS TASK, ONCE A SECOND, AND THE REASON IT
              * IS HERE. minimp3's scratch is 16,256 B and upstream puts it in
              * mp3dec_decode_frame()'s STACK FRAME - measured 17,280 B for
              * the whole function. This task's stack is 12,288 B, so upstream
              * would not merely have been tight, it would have overflowed on
              * the first frame. The vendored header makes it a static in
              * PSRAM instead, and this number is what proves the stack is
              * clear - a figure from the board, not from the compiler.
              *
              * ⛔ stats_report() runs ON the webradio task, so NULL is the
              * right handle. Called from anywhere else it would measure the
              * wrong stack. */
             (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)));
    memset(s, 0, sizeof(*s));
    s->ring_min  = 0xffffffffu;
    s->wr_min_us = INT64_MAX;
}

static void webradio_task(void *arg)
{
    (void)arg;

    /* ⛔ mp3dec_t IS 6,668 B AND IT GOES IN PSRAM, DELIBERATELY.
     *
     * It is not small enough to ignore on a board that runs within ~30 KB of
     * empty internal RAM (#65), and nothing in it is DMA. Its two big members
     * are mdct_overlap (2,304 B) and qmf_state (3,840 B), both touched once
     * per granule rather than per sample, so they are warm, not hot. The hot
     * working set is grbuf and syn, and those are inside the scratch.
     *
     * ⭐ THERE IS A MEASURED PRECEDENT FOR PSRAM BEING ENOUGH HERE. The
     * standing patch this change deletes moved Helix's ~20 KB of hot
     * per-frame structures from LP SRAM to PSRAM and the radio kept up. The
     * same note explains why PSRAM and not L2: taking 6.7 KB of L2 nearly
     * empties the pool USB host and the display need, and MALLOC_CAP_DMA is
     * the scarcest pool on the board.
     *
     * ⛔ UNVERIFIED ON HARDWARE. If the radio breaks up, the log line below
     * is the first thing to read and 24 ms of CPU per frame is the number to
     * beat. Do not guess - print the addresses, as the Helix hunt had to. */
    mp3dec_t *dec = heap_caps_malloc(sizeof(mp3dec_t), MALLOC_CAP_SPIRAM);
    bool claimed = false;

    if (!dec) { set_err("No memory for the MP3 decoder"); goto done; }
    mp3dec_init(dec);

    s_state = WEBRADIO_CONNECTING;
    s_title[0] = '\0';
    s_phase = 0.0f;
    s_tail[0] = s_tail[1] = 0;

    /* ⭐ PREBUFFER BEFORE THE FIRST SAMPLE. The reference gets its cushion
     * for free because Icecast bursts on connect, and relying on that is
     * relying on somebody else's server setting. Half the ring is 2 s, and it
     * is the difference between a stream that survives a WiFi hiccup and one
     * that does not. Bounded at 8 s, so a station that connects and then
     * dribbles fails rather than hanging on this line. */
    {
        int64_t t0 = esp_timer_get_time();
        while (!s_stop_req && !s_net_done &&
               xStreamBufferBytesAvailable(s_ring) < RING_BYTES / 2) {
            if (esp_timer_get_time() - t0 > 8000000) break;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (s_stop_req || s_state == WEBRADIO_ERROR) goto done;
        ESP_LOGI(TAG, "prebuffered %u B in %d ms",
                 (unsigned)xStreamBufferBytesAvailable(s_ring),
                 (int)((esp_timer_get_time() - t0) / 1000));
    }

    if (!rx_audio_aux_claim(true)) { set_err("The audio output is not open"); goto done; }
    claimed = true;

    {
    int have = 0;                   /* bytes of MP3 held in s_in */
    int reported_rate = 0;
    dec_stats_t st; memset(&st, 0, sizeof(st));
    st.ring_min = 0xffffffffu; st.wr_min_us = INT64_MAX;
    /* Zero per PLAY, not per window: the first gap of a session would
     * otherwise be measured from the previous station and read as a stall. */
    s_last_write_us = 0;
    s_play_t0_us = 0; s_tot_out = 0; s_tot_in = 0; s_tot_mp3 = 0;
    s_tot_src_rate = 0; s_rate_next_us = 0;
    int64_t win_t0 = esp_timer_get_time();

    s_state = WEBRADIO_PLAYING;
    ESP_LOGI(TAG, "playing '%s'", s_name);

    while (!s_stop_req) {
        /* ⛔ THE REPORT GOES AT THE TOP, NOT AFTER THE WRITE. Put it after a
         * successful decode and it falls silent exactly when the decoder is
         * starving - and a silent instrument reads like a healthy quiet
         * system. A window with frames 0 is the most informative line this
         * loop can print. */
        int64_t now = esp_timer_get_time();
        if (now - win_t0 >= 1000000) { stats_report(&st, now - win_t0); win_t0 = now; }

        /* Top the decoder's own buffer up from the RING, never the socket.
         * This is the whole fix: the wait below is a 100 ms ring timeout with
         * 4 s of audio behind it, not a 768 ms socket read with 80 ms of DMA
         * behind it. */
        if (have < IN_BYTES) {
            uint32_t lvl = (uint32_t)xStreamBufferBytesAvailable(s_ring);
            if (lvl < st.ring_min) st.ring_min = lvl;
            if (lvl > st.ring_max) st.ring_max = lvl;
            st.ring_sum += lvl; st.ring_n++;

            int64_t t0 = esp_timer_get_time();
            int got = (int)xStreamBufferReceive(s_ring, s_in + have,
                                                (size_t)(IN_BYTES - have),
                                                pdMS_TO_TICKS(100));
            st.t_ring += esp_timer_get_time() - t0;
            have += got;
        }

        /* The reader is the authority on whether more is coming. */
        bool draining = s_net_done && xStreamBufferBytesAvailable(s_ring) == 0;

        if (have < 128 && draining) break;

        /* ⛔ ONE WHOLE FRAME OR NOTHING - see DEC_MIN_BYTES. Below that the
         * decoder can silently consume the entire buffer instead of saying
         * "insufficient data", which costs audio AND a resync. The one
         * exception is the end of the stream, where the tail is all there
         * will ever be and dropping a partial trailing frame is right. */
        if (have < DEC_MIN_BYTES && !draining) continue;
        if (have < 4) continue;

        mp3dec_frame_info_t fi;
        int64_t t0 = esp_timer_get_time();
        int samples = mp3dec_decode_frame(dec, s_in, have, s_pcm, &fi);
        st.t_dec += esp_timer_get_time() - t0;

        /* ---- the three documented outcomes, all of them handled ----------
         *
         * minimp3's README, verbatim on the combinations:
         *   >0 samples, frame_bytes >  0 : successful decode
         *    0 samples, frame_bytes >  0 : ID3 or invalid data was skipped
         *    0 samples, frame_bytes == 0 : insufficient data
         *
         * ⛔ frame_bytes MUST come off the front of the buffer before the
         * next call, in every case where it is non-zero. It is the offset the
         * decoder skipped PLUS the frame it used, not just the frame. */
        if (fi.frame_bytes <= 0) {
            /* Insufficient data. Keep everything and read more. If the buffer
             * is already full and the decoder still cannot find a frame then
             * it never will with this alignment, so step one byte and let the
             * sync search move - otherwise the loop spins for ever on a
             * stream whose framing we have lost. */
            st.underflow++;
            if (have >= IN_BYTES) {
                memmove(s_in, s_in + 1, (size_t)(have - 1));
                have--;
                st.resync++;
            }
            if (draining) break;        /* no more is coming */
            continue;
        }

        if (fi.frame_bytes > have) fi.frame_bytes = have;   /* cannot happen; cheap */
        int skipped = fi.frame_offset;
        memmove(s_in, s_in + fi.frame_bytes, (size_t)(have - fi.frame_bytes));
        have -= fi.frame_bytes;

        if (samples <= 0) {
            /* ID3, an APE tag or garbage was skipped. Normal at the start of
             * a stream and after a lossy patch, and already paid for above.
             *
             * ⭐ THE OUTPUT SAMPLE INDEX, so the log and the rxcap recording
             * share one timeline. Without it the two instruments could not be
             * compared at all: the capture came back clean while the resync
             * counter said 1-2 a second, and there was no way to tell whether
             * they described the same moments. Arm rxcap BEFORE play and
             * sample 0 lines up with the first write. */
            st.resync++;
            ESP_LOGW(TAG, "skip %d B at out sample %llu (%.3f s) "
                          "hdr %02x %02x %02x %02x have %d",
                     fi.frame_bytes, (unsigned long long)s_tot_out,
                     (double)s_tot_out / (double)DSP_SAMPLE_RATE_HZ,
                     s_in[0], s_in[1], s_in[2], s_in[3], have);
            continue;
        }

        /* A non-zero frame_offset on a GOOD frame means bytes were thrown
         * away to resync - the click the operator hears. Count it, because
         * the decode itself succeeded and nothing else would record it. */
        if (skipped > 0) st.resync++;

        if (fi.hz <= 0 || (fi.channels != 1 && fi.channels != 2)) continue;
        if (fi.hz != reported_rate) {
            reported_rate = fi.hz;
            ESP_LOGI(TAG, "stream: %d Hz, %d ch, %d kbps (layer %d)",
                     fi.hz, fi.channels, fi.bitrate_kbps, fi.layer);
            /* ⭐ WHERE THE DECODER'S MEMORY ACTUALLY IS, once per stream and
             * only after a frame has run - minimp3_scratch_addr() is NULL
             * until the first decode. The scratch is the 16,256 B that used
             * to be a stack frame; this line is what proves EXT_RAM_BSS_ATTR
             * did what it was asked. A section attribute is a request to the
             * linker, an address is a measurement. */
            ESP_LOGW(TAG, "minimp3: dec %p %s (%u B) | scratch %p %s (%u B) | "
                          "in %s pcm %s out %s",
                     (void *)dec, mem_where(dec), (unsigned)sizeof(mp3dec_t),
                     minimp3_scratch_addr(), mem_where(minimp3_scratch_addr()),
                     (unsigned)minimp3_scratch_size(),
                     mem_where(s_in), mem_where(s_pcm), mem_where(s_out));
        }

        /* minimp3 returns samples PER CHANNEL and writes them interleaved, so
         * `samples` is already the frame count. (Helix returned the total,
         * which is why this used to divide by two.) The output is stereo, so
         * a mono stream is duplicated rather than played at half rate. */
        int frames = samples;
        if (fi.channels == 1) {
            for (int i = frames - 1; i >= 0; i--) {
                int16_t v = s_pcm[i];
                s_pcm[i * 2] = v;
                s_pcm[i * 2 + 1] = v;
            }
        }

        int wrote = resample_to_channel(s_pcm, frames, fi.hz, s_out, OUT_FRAMES);
        if (wrote > 0) {
            t0 = esp_timer_get_time();
            rx_audio_aux_write(s_out, wrote);
            int64_t t1 = esp_timer_get_time();
            int64_t wr = t1 - t0;
            st.t_wr += wr;
            if (wr < st.wr_min_us) st.wr_min_us = wr;
            if (wr < 5000) st.wr_fast++;
            st.frames += (uint32_t)wrote;
            /* Gap = write-return to write-return, so it covers the ring read,
             * the sync search, the decode AND anything that preempted us -
             * which is the point: the speaker does not care which stage was
             * slow, only that nothing arrived. */
            if (s_last_write_us) {
                int64_t gap = t1 - s_last_write_us;
                if (gap > st.gap_max_us) st.gap_max_us = gap;
                if (gap > GAP_LATE_US)   st.gap_late++;
            }
            s_last_write_us = t1;
            st.writes++;

            /* ⛔ START THE CLOCK AT THE FIRST WRITE, not at play(): the
             * connect, the redirect chain and the 2 s prebuffer all happen
             * before any audio moves, and counting them would show a false
             * deficit that looks exactly like the fault being hunted. */
            if (!s_play_t0_us) {
                s_play_t0_us = t1;
                s_rate_next_us = t1 + 10000000;
            } else {
                s_tot_out += (uint64_t)wrote;
                s_tot_in  += (uint64_t)frames;
                s_tot_mp3 += 1;
                s_tot_src_rate = fi.hz;
                if (t1 >= s_rate_next_us) {
                    int64_t el = t1 - s_play_t0_us;
                    /* Hz x1000 in integer, so no float in a log line. */
                    uint64_t i2s_mhz = (uint64_t)s_tot_out * 1000000000ULL / (uint64_t)el;
                    uint64_t enc_mhz = (uint64_t)s_tot_in * 1000000000ULL / (uint64_t)el;
                    /* How far each clock is from nominal, in ppm. Signed. */
                    long i2s_ppm = (long)((int64_t)i2s_mhz - (int64_t)DSP_SAMPLE_RATE_HZ * 1000)
                                   * 1000000L / ((long)DSP_SAMPLE_RATE_HZ * 1000);
                    long enc_ppm = s_tot_src_rate
                                 ? (long)((int64_t)enc_mhz - (int64_t)s_tot_src_rate * 1000)
                                   * 1000000L / ((long)s_tot_src_rate * 1000)
                                 : 0;
                    ESP_LOGW(TAG, "clocks over %d s: I2S %u.%03u Hz (%+ld ppm vs %d) | "
                                  "encoder %u.%03u Hz (%+ld ppm vs %d) | out %llu mp3 %llu",
                             (int)(el / 1000000),
                             (unsigned)(i2s_mhz / 1000), (unsigned)(i2s_mhz % 1000),
                             i2s_ppm, DSP_SAMPLE_RATE_HZ,
                             (unsigned)(enc_mhz / 1000), (unsigned)(enc_mhz % 1000),
                             enc_ppm, s_tot_src_rate,
                             (unsigned long long)s_tot_out, (unsigned long long)s_tot_mp3);
                    s_rate_next_us = t1 + 10000000;
                }
            }
        }
    }
    }

done:
    if (claimed) rx_audio_aux_claim(false);
    if (dec) heap_caps_free(dec);
    if (s_state != WEBRADIO_ERROR) s_state = WEBRADIO_STOPPED;
    s_title[0] = '\0';
    s_task = NULL;
    ESP_LOGI(TAG, "task exit (state=%d)", (int)s_state);
    psram_task_park();          /* NOT vTaskDelete - see webradio_play() */
}

static bool buffers_ready(void)
{
    if (!s_in)   s_in   = heap_caps_malloc(IN_BYTES, MALLOC_CAP_SPIRAM);
    if (!s_pcm)  s_pcm  = heap_caps_malloc(PCM_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_out)  s_out  = heap_caps_malloc(OUT_FRAMES * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_meta) s_meta = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    /* ⛔ WithCaps, or the 64 KB ring lands in internal RAM - see the buffer
     * note above. */
    if (!s_ring) s_ring = xStreamBufferCreateWithCaps(RING_BYTES, 1, MALLOC_CAP_SPIRAM);
    return s_in && s_pcm && s_out && s_meta && s_ring;
}

bool webradio_play(const char *url, const char *name)
{
    if (!url || !url[0]) return false;
    webradio_stop();

    if (!buffers_ready()) { set_err("No PSRAM for the player"); return false; }
    xStreamBufferReset(s_ring);

    snprintf(s_url, sizeof(s_url), "%s", url);
    snprintf(s_name, sizeof(s_name), "%s", name ? name : "");
    s_err[0] = '\0';
    s_stop_req = false;
    s_paused = false;
    s_net_done = false;

    /* ⛔ CORE 1 for both. Core 0 is the wall on this board - see webradio.h.
     *
     * The reader runs BELOW the decoder: if both are ready at once the
     * speaker comes first, and the reader has 4 s of ring to catch up in.
     * Stacks are generous and in PSRAM, where 12 MB is free - the lesson paid
     * for twice on the web task stacks. */
    /* ⛔⛔ REAPABLE, AND THE FIRST CUT LEAKED THE BOARD DRY.
     *
     * These two tasks are created on every play and end on every stop, and
     * they were made with xTaskCreatePinnedToCoreWithCaps() and ended with
     * vTaskDelete(NULL). That combination frees NOTHING: the stack and the
     * TCB are ours, not FreeRTOS's, and - read the IDF source, line 44 of
     * idf_additions.c - "the TCB must be in internal memory". So every
     * play/stop cycle leaked two TCBs out of the ~30 KB internal pool this
     * board has (#65).
     *
     * MEASURED on field 2026-11-01: 99 play/stop cycles in one session, 133
     * failed allocations, internal free down to 739 B, and task creation
     * finally failing outright - the operator saw "Could not start the reader
     * task" and a player that would not start again.
     *
     * psram_task.h already had the answer and says so in its own header:
     * create_reapable + park + reap, with the same leak measured at 64 KB a
     * round trip on wspr_rx (#279). Reaping HERE is the easy place: whatever
     * ended last time is provably parked by now.
     *
     * ⛔ NOT vTaskDeleteWithCaps(NULL) either. Self-deletion there spawns a
     * temporary clean-up task and abort()s if it cannot be created - which is
     * exactly the state an exhausted heap is in, so it would turn this leak
     * into a crash. */
    psram_task_reap();

    s_net = psram_task_create_reapable(webradio_net_task, "webradio_net", 8192,
                                       NULL, tskIDLE_PRIORITY + 2, 1);
    if (!s_net) {
        s_net_done = true;
        set_err("Could not start the reader task");
        return false;
    }

    s_task = psram_task_create_reapable(webradio_task, "webradio", 12288,
                                        NULL, tskIDLE_PRIORITY + 3, 1);
    if (!s_task) {
        s_stop_req = true;              /* take the reader down with it */
        set_err("Could not start the player task");
        return false;
    }
    if (s_boost) apply_boost();
    return true;
}

/* Ask the player to stop and return at once. The tasks close down on their own;
 * the next webradio_play() or webradio_stop() waits for them. */
void webradio_stop_async(void)
{
    if (!s_task && s_net_done) return;
    s_stop_req = true;
    s_paused = false;
}

void webradio_stop(void)
{
    if (!s_task && s_net_done) { s_state = WEBRADIO_STOPPED; return; }
    s_stop_req = true;
    /* Both tasks close down and delete themselves. A blocking read can hold
     * the reader for up to the HTTP timeout, so this waits rather than
     * assuming - returning early would let a second play() start while the
     * first still owned the output.
     *
     * ⛔ THE RING IS RESET ONLY ONCE THE READER IS GONE.
     * xStreamBufferReset() fails while a task is blocked on a send, and a
     * lingering producer would collide with the next reader. */
    for (int i = 0; i < 240 && (s_task || !s_net_done); i++)
        vTaskDelay(pdMS_TO_TICKS(50));
    if (s_task || !s_net_done) ESP_LOGW(TAG, "player did not exit in 12 s");
    else if (s_ring) xStreamBufferReset(s_ring);
    s_state = WEBRADIO_STOPPED;
}

void webradio_pause(void)
{
    if (s_state != WEBRADIO_PLAYING && s_state != WEBRADIO_CONNECTING) return;
    webradio_stop();
    s_paused = true;
}

void webradio_resume(void)
{
    if (!s_paused || !s_url[0]) return;
    s_paused = false;
    /* ⛔ COPY FIRST - THIS WAS PASSING s_url TO A FUNCTION THAT WRITES s_url.
     * webradio_play() does snprintf(s_url, sizeof s_url, "%s", url), and here
     * url IS s_url. Both arguments are `restrict`, so a self-copy is
     * undefined, and it is not theoretical: with another C library it left
     * s_url EMPTY, the request went out with no address, and the player said
     * "Station did not answer" on every resume. Found 2026-11-16; whether the
     * Tab5's newlib survives it is luck, not design. */
    char url[sizeof s_url], name[sizeof s_name];
    snprintf(url, sizeof url, "%s", s_url);
    snprintf(name, sizeof name, "%s", s_name);
    webradio_play(url, name);
}

bool webradio_is_paused(void) { return s_paused; }
webradio_state_t webradio_state(void) { return s_state; }

const char *webradio_current_url(void) { return s_url; }

void webradio_get_name(char *o, int c)  { if (o && c) snprintf(o, (size_t)c, "%s", s_name); }
void webradio_get_title(char *o, int c) { if (o && c) snprintf(o, (size_t)c, "%s", s_title); }
void webradio_get_error(char *o, int c) { if (o && c) snprintf(o, (size_t)c, "%s", s_err); }

/* One codec, one knob: the player and receive audio share the volume, because
 * they share the output. Keeping a second number would mean the speaker jumped
 * in level depending on which of them last wrote. */
void webradio_set_volume(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    rx_audio_set_volume((uint8_t)v);
}

int webradio_get_volume(void) { return (int)rx_audio_get_volume(); }
