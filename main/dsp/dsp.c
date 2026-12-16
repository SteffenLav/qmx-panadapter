#include "dsp.h"

#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/ringbuf.h"
#include "esp_log.h"

// Phase 5.6: enable DC blocker on I/Q stream before FFT (standard SDR hygiene)
// Set to 0 to bypass.
#ifndef DSP_DC_BLOCKER
#define DSP_DC_BLOCKER 1
#endif

// DSP_DB_CALIBRATION_OFFSET moved to dsp.h - spur_map.c has to undo it to get
// back to raw FFT power, and two copies of a calibration constant is exactly
// the kind of thing that drifts apart.
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#include "dsps_fft2r.h"
#include "dsps_wind_blackman_harris.h"
#include "dsps_wind_hann.h"
#include "dsps_wind_nuttall.h"
#include "dsps_fir.h"

#include "audio.h"
#include "ui_mode.h"
#include "iq_balance.h"
#include "spur_map.h"
#include "storage/settings.h"   // rx_source_is_real: latched in dsp_init()


/* The dial the CURRENT spectrum's samples were captured under (#298). Set in
 * the FFT loop from audio_dial_for_last_read(), which indexes by sample number
 * rather than wall time - the pipeline latency was measured varying better than
 * 2:1, so no time-based constant can stand in for this. */
/* Is the sample source REAL (one channel) rather than complex IQ? Latched
 * once in dsp_init() because the source itself is latched at boot - see
 * rx_source_t. Read on the hot path, so it is a plain bool, not a call. */
static bool s_src_is_real = false;
bool dsp_source_is_real(void) { return s_src_is_real; }
static volatile uint32_t s_spec_dial_hz = 0;
uint32_t dsp_get_spectrum_dial_hz(void) { return s_spec_dial_hz; }

// Linear-power averaging for spur_map.c's dial-nudge detector. Accumulated on
// the FFT task; armed and collected from the detection task.
static float   *s_avg_acc    = NULL;
static uint32_t s_avg_want   = 0;
static volatile uint32_t s_avg_have = 0;
static volatile bool s_avg_active = false;
static volatile bool s_avg_done   = false;

// The 2026-08-13 spur investigation's DCPROBE instrumentation lived here: a 1 Hz
// power-averaged spectrum with a top-N peak list, which is what identified the
// comb and its 16x-per-Hz sweep law. Removed now that spur_map.c ships and logs
// what it learns. If it is ever needed again, the shape that mattered was
// accumulating LINEAR power per bin over ~1 s before ranking - a single FFT frame
// is +/-13 dB Rayleigh-noisy and cannot tell a spur from luck.

#include "util/mem_where.h"

static const char *TAG = "dsp";

#define STATS_PERIOD_MS  1000

// Buffers
static float *s_window   = NULL;
// FFT analysis window. 0=Blackman-Harris (default, lowest leakage, widest
// main lobe), 1=Hann (narrowest main lobe -> sharpest signals, higher
// skirts), 2=Nuttall (middle ground). Switchable at runtime from the
// Waterfall drawer; rebuilds s_window in place.
static uint8_t s_window_type = 0;

// Build the analysis window into s_window. Built into a scratch buffer then
// memcpy'd so the dsp task (which reads s_window without a lock) never sees a
// half-initialised window - worst case it reads one frame across the memcpy,
// a harmless single-frame blip.
static void dsp_build_window(uint8_t type)
{
    if (!s_window) return;
    static float scratch[DSP_FFT_SIZE];
    switch (type) {
    case 1:  dsps_wind_hann_f32(scratch, DSP_FFT_SIZE);            break;
    case 2:  dsps_wind_nuttall_f32(scratch, DSP_FFT_SIZE);         break;
    case 0:
    default: dsps_wind_blackman_harris_f32(scratch, DSP_FFT_SIZE); type = 0; break;
    }
    memcpy(s_window, scratch, DSP_FFT_SIZE * sizeof(float));
    s_window_type = type;
}

void dsp_set_window(uint8_t idx)
{
    if (idx > 2) idx = 0;
    if (idx == s_window_type) return;
    dsp_build_window(idx);
    ESP_LOGI(TAG, "FFT window -> %s",
             idx == 1 ? "Hann" : idx == 2 ? "Nuttall" : "Blackman-Harris");
}
static float *s_workbuf  = NULL;
static float *s_spectrum = NULL;

static SemaphoreHandle_t s_spectrum_mtx = NULL;
static bool s_have_spectrum = false;

static TaskHandle_t s_fft_task = NULL;
static uint32_t s_frames_this_period = 0;

// ---- RX audio out: real-time I/Q forward ring -------------------------------
// Producer = audio.c process_rx (every decoded USB sample); consumer =
// rx_audio_task. BYTEBUF so variable-size producer chunks stream contiguously
// and the consumer reads fixed pair counts with continuous fs/4 mixer phase.
// ~125 ms of 48 kHz stereo int16 in INTERNAL RAM. Internal (not PSRAM) is
// deliberate: the producer (core 0) and consumer (core 1) both hit this ring
// every sample; in PSRAM that cross-core traffic contends with process_rx's
// own PSRAM writes and halves the UAC drain rate. Internal RAM has no such
// penalty.
/* 24 KB -> 96 KB, 2026-11-15. MEASURED on bench1 (RTTY page, WAE contest,
 * 30 x 10 s windows, afe08a60): the ring refused 120-811 pairs/s in 29 of 30
 * windows; intake (OUT) was short by about the same; the resampler walked to
 * -8442 ppm making up for it. These were the audible gaps.
 * The producer (audio.c process_rx) sends one USB drain per call: up to
 * RX_BUF_BYTES/6 = 3200 pairs = 12.8 KB = 67 ms, all or nothing. In a 24 KB
 * ring that leaves ~11.8 KB = 61 ms of slack, and rx_audio's time away from
 * the ring was 66-90 ms in most windows (I2S write ~50-70 ms, RTTY decoder up
 * to 70 ms on the same task). It was NOT "away > 128 ms" (my first guess):
 * the chunk size, not the ring size, set the limit.
 * 96 KB = 512 ms; slack after one chunk = 437 ms. PSRAM (see below), so the
 * cost is 72 KB of ~14 MB free. A backlog after a stall adds latency until the
 * resampler absorbs it; before, the same stall was a gap. */
#define RXAUDIO_RING_BYTES (96 * 1024)
static RingbufHandle_t s_rxaudio_ring    = NULL;
static volatile uint32_t s_rxaudio_drop_pairs = 0;          /* per diag window */
static volatile uint32_t s_rxaudio_offered    = 0;          /* monotonic, wraps */
static volatile uint32_t s_rxaudio_free_min   = UINT32_MAX;  /* per diag window */
static volatile bool   s_rxaudio_forward = false;
static int64_t  s_period_start_us = 0;

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

// ----- v0.16.0 Zoom-FFT --------------------------------------------------
// 63 taps, was 31. The decimation filter cuts at 0.45/D while the display draws
// the whole decimated span out to 0.5/D, so the outer edge of every zoomed view
// is drawn from inside the filter's transition band - which is why both ends go
// dark when you zoom. Samuel W7STF measured it and read it correctly ("about
// 1000 Hz" at x4); computed from the 31-tap design the edge sat -16.6/-10.3/-8.0
// dB down at x2/x4/x8 over 1846/1237/928 Hz per side.
//
// Transition width goes as 1/N, so doubling the taps roughly halves it and pulls
// the corner in close to the drawn edge. ⛔ Do NOT "fix" this by moving the
// cutoff toward 0.5/D instead: that trades a dark edge for energy above Nyquist
// aliasing back in as FALSE SIGNALS, which is far worse. A dark edge is honest.
//
// Cost is bounded and was measured rather than assumed - see the ZOOMFIR log
// line below. dsps_fird_init_f32 needs exactly N delay floats (the +4 quirk is
// the non-decimating dsps_fir_init_f32), and the multiple-of-4/alignment
// constraints in that init are ESP32-S3-only, so an odd 63 is fine on the P4.
#define ZOOM_FIR_LEN 63

static SemaphoreHandle_t s_zoom_cfg_mtx  = NULL;

// Config, written by dsp_set_zoom() (UI/LVGL task), read by fft_task.
static volatile int   s_zoom_decim  = 1;   // 1, 2, 4, 8, 16
static volatile float s_zoom_residual = 1.0f;
static volatile float s_zoom_fshift_hz = 0.0f;
static volatile int   s_zoom_gen    = 0;

// Applied state, owned by fft_task only.
static int   s_zoom_applied_gen   = -1;
static float s_zoom_lpf_taps[ZOOM_FIR_LEN];
static float s_zoom_fir_delay_i[ZOOM_FIR_LEN];
static float s_zoom_fir_delay_q[ZOOM_FIR_LEN];
static fir_f32_t s_zoom_fir_i;
static fir_f32_t s_zoom_fir_q;
static float s_zoom_rot_re, s_zoom_rot_im;     // per-sample NCO rotation
static float s_zoom_phase_re, s_zoom_phase_im; // current NCO phase
static float s_zoom_mix_i[DSP_FFT_SIZE];
static float s_zoom_mix_q[DSP_FFT_SIZE];
static float s_zoom_dec_i[DSP_FFT_SIZE];
static float s_zoom_dec_q[DSP_FFT_SIZE];
static float *s_zoom_acc      = NULL;  // interleaved I/Q, DSP_FFT_SIZE complex
static float *s_zoom_workbuf  = NULL;  // interleaved I/Q, DSP_FFT_SIZE complex
// Double-buffered published spectrum (dB, DSP_FFT_SIZE each). fft_task
// writes into the non-ready buffer then flips s_zoom_ready_idx; readers
// (LVGL/render task) take whichever buffer is currently marked ready
// without copying or locking. Lock-free: a 32-bit aligned int read/write
// is atomic on this target, and the writer never touches the ready buffer.
static float *s_zoom_spectrum[2] = { NULL, NULL };
static volatile int s_zoom_ready_idx = -1;
static int    s_zoom_acc_idx  = 0;
// Zoom-FIR cost accounting (see the ZOOMFIR log line). fft_task-only.
static uint32_t s_zoomfir_us = 0;
static uint32_t s_zoomfir_n  = 0;

// Windowed-sinc lowpass, Hamming window. fc_norm = cutoff / sample_rate.
static void zoom_design_lpf(float *taps, int n_taps, float fc_norm)
{
    int M = n_taps - 1;
    float sum = 0.0f;
    for (int i = 0; i <= M; i++) {
        float k = (float)i - (float)M / 2.0f;
        float sinc;
        if (fabsf(k) < 1e-6f) {
            sinc = 2.0f * fc_norm;
        } else {
            sinc = sinf(2.0f * (float)M_PI * fc_norm * k) / ((float)M_PI * k);
        }
        float w = 0.54f - 0.46f * cosf(2.0f * (float)M_PI * (float)i / (float)M);
        taps[i] = sinc * w;
        sum += taps[i];
    }
    for (int i = 0; i <= M; i++) taps[i] /= sum;
}

// ----- Step 3 v0.10 FT8 RX capture -----------------------------------------
// 31-tap LPF: scipy.signal.firwin(31, 4500/24000, window='hamming')
// Passband 0-3 kHz flat (<0.5 dB), -65 dB at 9 kHz (worst aliaser into
// 0-3 kHz after /4 decimation to 12 kHz).
static const float s_ft8_lpf_taps[31] = {
    +9.4083799097e-04f, +1.8869410051e-03f, +2.8691449162e-03f, +3.1405658090e-03f,
    +1.3076221170e-03f, -3.7668515379e-03f, -1.1670857504e-02f, -1.9524454627e-02f,
    -2.2180134993e-02f, -1.3814782554e-02f, +9.5396753619e-03f, +4.7587798377e-02f,
    +9.4688024813e-02f, +1.4084394523e-01f, +1.7463386062e-01f, +1.8703732996e-01f,
    +1.7463386062e-01f, +1.4084394523e-01f, +9.4688024813e-02f, +4.7587798377e-02f,
    +9.5396753619e-03f, -1.3814782554e-02f, -2.2180134993e-02f, -1.9524454627e-02f,
    -1.1670857504e-02f, -3.7668515379e-03f, +1.3076221170e-03f, +3.1405658090e-03f,
    +2.8691449162e-03f, +1.8869410051e-03f, +9.4083799097e-04f
};
static float       s_ft8_fir_delay[31];
static fir_f32_t   s_ft8_fir;

// Continuous FT8 capture pre-ring (boundary-discard fix). The producer
// (fft_task FT8 branch) mixes/decimates and appends decimated 12 kHz samples
// here EVERY window while in FT8 mode — whether or not a slot capture is armed.
// dsp_ft8_capture_begin() then backfills the boundary->arm gap out of this ring
// so each slot's window starts at the UTC boundary regardless of when the
// low-priority ft8_task woke up to arm it. Before this, the gap audio (the start
// of every FT8 signal, incl. its Costas sync array) was discarded, so any slot
// armed late (off=85-176 ms) decoded far fewer signals than the first (on-time)
// slot. s_pre_head is a free-running absolute count (wrap-safe via unsigned
// deltas; wraps only after ~25 days at 12 kHz).
#define FT8_PRE_CAP   180000              // 15 s @ 12 kHz — one full FT8 slot of slack
static float   *s_ft8_pre = NULL;
static volatile uint32_t s_pre_head      = 0;   // abs count of decimated samples produced
static uint32_t s_cap_read_head  = 0;   // abs ring pos the consumer has copied into dst
static uint32_t s_cap_begin_head = 0;   // s_pre_head at begin() (no-audio detection)
static bool     s_ft8_in_mode    = false;   // producer-side FT8-mode edge tracker
static int      s_ft8_smeter_tick = 0;

/* ⭐ TIME-BASE REPAIR: FILL AUDIO THAT NEVER ARRIVED (2026-09-11).
 *
 * The pre-ring's position is a SAMPLE COUNT, so it only advances when audio
 * arrives. Audio lost upstream - at the USB wire, which isochronous transfer
 * never retries and nothing counts (#51, #376) - therefore does not leave a hole;
 * it silently shortens the time base. Everything after the loss arrives early
 * relative to the UTC-anchored window. For FT8 that is an offset. For WSPR it is
 * a RATE error, and it is fatal: the 17:08 cycle on 2026-09-11 lost 1.7 % of
 * its audio (3.7 % during a 51 s stretch), about 3 symbols of slip, and all 20
 * candidates - several strong enough to see plainly on the carpet - failed with
 * the Fano search at its ceiling. The very next cycle, with 0.1 % loss,
 * decoded two stations on the same build.
 *
 * The repair is to hold the ring to the WALL CLOCK: when fewer samples have
 * arrived than time has passed, the difference is filled with silence at about
 * the point it went missing. A few symbols then carry a gap - which the code's
 * FEC is built to ride through - instead of every later symbol sitting in the
 * wrong place, which it is not.
 *
 * ⛔ A LATE SAMPLE IS NOT A LOST ONE, and that is the whole design. Upstream of
 * this ring the audio is buffered - 1.0 s in the UAC driver's ring
 * (INTERNAL_RX_BUF_BYTES) plus 0.34 s in audio.c's sample ring - so a busy
 * moment shows here as a temporary shortfall that the backlog then repays.
 * Filling that would be worse than nothing: the real samples arrive afterwards
 * and everything after them lands LATE by the amount filled. So a shortfall is
 * only filled once it has persisted for a whole GAPFILL_BUCKET_US - the MINIMUM
 * over the bucket must still be short. No backlog can hold that long: at 1.34 s
 * of total buffering, a consumer stalled for longer overflows and loses the
 * audio for real, at which point filling it is correct.
 *
 * The line is re-anchored whenever arrivals run AHEAD of it (the QMX's clock a
 * hair fast, or an anchor taken while a backlog was draining), so it rides the
 * earliest-arrival edge and needs no clock estimate. A QMX clock slightly SLOW
 * gets a 30 ms fill every few minutes, which is also correct: WSPR and FT8 both
 * want samples on UTC.
 *
 * Counted, never silent (#189): s_gapfill_total is reported on every arm line,
 * so a repaired cycle still says it lost audio. dsp_gapfill_set_enabled() turns
 * the repair off for an A/B (dev action `gapfill`). */
#define GAPFILL_BUCKET_US   2000000                  /* must exceed the 1.34 s of buffering */
#define GAPFILL_MIN_SMP     360                      /* 30 ms at 12 kHz - below this is jitter */
#define GAPFILL_MAX_SMP     (12000 * 10)             /* > 10 s is an outage: re-anchor, do not fill */
static volatile bool s_gapfill_en = true;
static int64_t   s_tb_anchor_us;
static uint32_t  s_tb_anchor_head;
static int64_t   s_tb_bucket_us;
static int32_t   s_tb_bucket_min = INT32_MAX;
static volatile uint32_t s_gapfill_total;            /* samples filled since boot */
static volatile uint32_t s_gapfill_events;

/* Dev-only loss SIMULATOR for testing the repair: drop `ms` of audio every
 * `every_s` seconds between the audio ring and the pre-ring - which, seen from
 * the pre-ring, is exactly what a missed isochronous interval looks like. */
static volatile uint32_t s_simdrop_ms, s_simdrop_every_s;
static int64_t   s_simdrop_next_us;
static int32_t   s_simdrop_left_pairs;

void dsp_gapfill_set_enabled(bool on) { s_gapfill_en = on; }
bool dsp_gapfill_enabled(void)        { return s_gapfill_en; }
uint32_t dsp_gapfill_total_samples(void) { return s_gapfill_total; }
uint32_t dsp_gapfill_events(void)     { return s_gapfill_events; }
void dsp_sim_audio_drop(uint32_t ms, uint32_t every_s)
{
    s_simdrop_left_pairs = 0;
    s_simdrop_next_us    = esp_timer_get_time() + (int64_t)every_s * 1000000;
    s_simdrop_every_s    = every_s;
    s_simdrop_ms         = (every_s > 0) ? ms : 0;
}

bool dsp_ft8_audio_tail(float *dst, int n)
{
    const uint32_t head = s_pre_head;
    if (!s_ft8_pre || !s_ft8_in_mode || n <= 0 || head < (uint32_t)n) return false;
    uint32_t pos   = (head - (uint32_t)n) % FT8_PRE_CAP;
    uint32_t first = FT8_PRE_CAP - pos;
    if (first > (uint32_t)n) first = (uint32_t)n;
    memcpy(dst, &s_ft8_pre[pos], first * sizeof(float));
    if ((uint32_t)n > first) memcpy(dst + first, &s_ft8_pre[0], (n - first) * sizeof(float));
    return true;
}

/* Append `n` zeros to the pre-ring. Producer side only (fft_task). */
static void pre_ring_append_zeros(uint32_t n)
{
    uint32_t pos   = s_pre_head % FT8_PRE_CAP;
    uint32_t first = FT8_PRE_CAP - pos;
    if (first > n) first = n;
    memset(&s_ft8_pre[pos], 0, first * sizeof(float));
    if (n > first) memset(&s_ft8_pre[0], 0, (n - first) * sizeof(float));
    __sync_synchronize();
    s_pre_head += n;
}

/* Called by fft_task right after each window lands in the pre-ring. */
static void time_base_check(int64_t now)
{
    int64_t expect  = (int64_t)s_tb_anchor_head + ((now - s_tb_anchor_us) * 12) / 1000;
    int64_t deficit = expect - (int64_t)s_pre_head;
    if (deficit < 0) {                      /* ahead of the line - move the line */
        s_tb_anchor_us   = now;
        s_tb_anchor_head = s_pre_head;
        deficit = 0;
    }
    if (deficit < s_tb_bucket_min) s_tb_bucket_min = (int32_t)deficit;
    if (now - s_tb_bucket_us < GAPFILL_BUCKET_US) return;

    const int32_t m = s_tb_bucket_min;      /* shortest the ring ran all bucket */
    s_tb_bucket_us  = now;
    s_tb_bucket_min = INT32_MAX;
    if (m > GAPFILL_MAX_SMP) {
        ESP_LOGW(TAG, "time base: audio %d ms behind the clock - an outage, not a "
                      "loss; re-anchoring without filling", (int)(m / 12));
        s_tb_anchor_us   = now;
        s_tb_anchor_head = s_pre_head;
    } else if (m >= GAPFILL_MIN_SMP && s_gapfill_en && s_ft8_pre) {
        pre_ring_append_zeros((uint32_t)m);
        s_gapfill_total += (uint32_t)m;
        s_gapfill_events++;
        ESP_LOGW(TAG, "time base: %d ms of audio never arrived - filled with silence "
                      "at head=%u (total %u ms)", (int)(m / 12),
                 (unsigned)s_pre_head, (unsigned)(s_gapfill_total / 12));
    } else if (m >= GAPFILL_MIN_SMP) {
        /* Repair switched off (A/B): still SAY so, and re-anchor, or turning it
         * back on would dump the whole accumulated shortfall in one block. */
        ESP_LOGW(TAG, "time base: %d ms of audio never arrived - NOT filled "
                      "(repair off)", (int)(m / 12));
        s_tb_anchor_us   = now;
        s_tb_anchor_head = s_pre_head;
    }
}

static float *s_ft8_dst    = NULL;
static volatile int s_ft8_idx    = 0;   // decimated samples copied into dst so far
static int    s_ft8_target = 0;
static volatile bool s_ft8_active = false;

// Transfer-quiet: while an outbound network transfer (QRZ/eQSL upload) runs,
// fft_task (priority 4) otherwise preempts the upload task (priority 3) every
// audio window, starving the TLS handshake's crypto until it times out. When
// set, fft_task drains the ring and idles, freeing the core for the transfer.
// Stopping the FFT also stops FT8 capture/decode (they're fed from here).
static volatile bool s_xfer_quiet = false;
// True once fft_task has ACTUALLY observed the quiet flag and drained the ring
// down. Callers that follow a quiet request with something the system must be
// idle for (esp_https_ota_finish()'s 1.4 MB verify) have to wait for this -
// setting the flag and proceeding immediately does nothing, because the flag is
// cooperative and fft_task may be mid-window when it is set. Learned the hard
// way: a verify started microseconds after the flag went up took the hardware
// watchdog twice.
static volatile bool s_xfer_quiet_settled = false;

void dsp_set_transfer_quiet(bool quiet)
{
    if (quiet && !s_xfer_quiet) s_xfer_quiet_settled = false;   // must be re-earned
    s_xfer_quiet = quiet;
}

bool dsp_transfer_quiet_settled(void) { return s_xfer_quiet && s_xfer_quiet_settled; }

static float s_ft8_mix_buf[DSP_FFT_SIZE];
static float s_ft8_dec_buf[DSP_FFT_SIZE / 4];
// Debug instrumentation: once-per-second log of FT8 branch activity.
static uint32_t s_ft8_iter_count = 0;
static uint32_t s_ft8_total_n_out = 0;
static int64_t  s_ft8_last_log_us = 0;

// Incremental capture API (v0.18 fast-decode + boundary-discard fix). arm /
// poll-progress / finalize so the caller runs the FT8 STFT (monitor_process)
// block-by-block *during* the slot. The audio is now sourced from the
// continuous pre-ring (see s_ft8_pre): begin() backfills the boundary->arm gap
// and progress() drains newly-produced samples into dst, so the window is
// anchored to the UTC boundary rather than to when ft8_task woke to arm.

// Copy `n` decimated samples starting at absolute ring position `from_abs` into
// s_ft8_dst[dst_off ..], handling the ring wrap.
static void ft8_ring_copy_to_dst(uint32_t from_abs, uint32_t n, uint32_t dst_off)
{
    uint32_t rpos  = from_abs % FT8_PRE_CAP;
    uint32_t first = FT8_PRE_CAP - rpos;
    if (first > n) first = n;
    memcpy(&s_ft8_dst[dst_off], &s_ft8_pre[rpos], first * sizeof(float));
    if (n > first)
        memcpy(&s_ft8_dst[dst_off + first], &s_ft8_pre[0], (n - first) * sizeof(float));
}

// Arm capture. dst MUST point to >= target_samples floats in PSRAM and stay
// valid until finish() returns. backfill_samples = how many decimated samples
// back from "now" the UTC boundary was (start_off_ms * 12) — begin() prepends
// that many from the pre-ring so the slot window starts at the boundary.
esp_err_t dsp_ft8_capture_begin(float *dst, uint32_t target_samples,
                                uint32_t backfill_samples)
{
    if (!dst || !s_ft8_pre) return ESP_ERR_INVALID_ARG;
    s_ft8_dst    = dst;
    s_ft8_target = (int)target_samples;

    __sync_synchronize();
    uint32_t head = s_pre_head;
    uint32_t bf   = backfill_samples;
    if (bf > head)           bf = head;            // no more than produced since entry
    if (bf > FT8_PRE_CAP)    bf = FT8_PRE_CAP;     // no more than the ring holds
    if (bf > target_samples) bf = target_samples;
    if (bf > 0) ft8_ring_copy_to_dst(head - bf, bf, 0);
    s_ft8_idx        = (int)bf;
    s_cap_read_head  = head;            // live tracking continues from the boundary+gap
    s_cap_begin_head = head;
    __sync_synchronize();
    s_ft8_active = true;
    // #51 instrumentation: absolute window placement in pre-ring sample space.
    // Consecutive `start` values should advance by exactly one slot of samples
    // (180000 FT8 / 90000 FT4) if the windows tile the stream perfectly; an
    // alternating short/long delta is a direct, sample-exact measure of the
    // per-slot window misalignment under investigation. Remove when #51 closes.
    // ⭐ THE RATE, NOT JUST THE POSITION (#376). The pre-ring is fed from the
    // USB isochronous stream, so a cycle in which the CPU was too busy to
    // service that endpoint arrives SHORT - silently, because isochronous has
    // no retry and nothing counts a missed interval. Nominal is 12000
    // milli-samples per ms; a window that reads 11900 has lost 0.8 % of its
    // audio, which over a 110.6 s WSPR transmission is ~0.9 s of accumulated
    // slip - about one whole symbol, and unrecoverable by any start-time
    // search, because it is a RATE error and not an offset. Reading it off
    // the head deltas by hand is what found #376; this puts it in the line so
    // the next starved build says so itself.
    static uint32_t s_prev_arm_head;
    static int64_t  s_prev_arm_us;
    static uint32_t s_prev_arm_fill;
    int64_t now_us = esp_timer_get_time();
    /* The rate is what ARRIVED - the time-base repair's fill is taken back out,
     * so a starved cycle still reads short here even though its window was
     * repaired (see time_base_check). `filled` says how much was put back. */
    const uint32_t fill_now = s_gapfill_total;
    const uint32_t filled   = fill_now - s_prev_arm_fill;
    unsigned rate_mx = 0;                     /* milli-samples per ms */
    if (s_prev_arm_us) {
        int64_t dus = now_us - s_prev_arm_us;
        uint32_t arrived = (head - s_prev_arm_head) - filled;
        if (dus > 0) rate_mx = (unsigned)(((uint64_t)arrived * 1000000ULL) / (uint64_t)dus);
    }
    s_prev_arm_head = head;
    s_prev_arm_us   = now_us;
    s_prev_arm_fill = fill_now;
    ESP_LOGI(TAG, "FT8 arm: head=%u bf=%u start=%u rate=%u.%03u smp/ms filled=%u ms%s",
             (unsigned)head, (unsigned)bf, (unsigned)(head - bf),
             rate_mx / 1000, rate_mx % 1000, (unsigned)(filled / 12),
             (rate_mx && rate_mx < 11950)
                 ? (filled ? "  <-- AUDIO LOST (time base repaired)" : "  <-- AUDIO LOST")
                 : "");
    return ESP_OK;
}

// Drain any pre-ring samples produced since the last call into dst, then return
// the decimated-12 kHz sample count committed to dst so far. Called from the
// capture (consumer) task only.
int dsp_ft8_capture_progress(void)
{
    if (!s_ft8_dst) return 0;
    __sync_synchronize();
    uint32_t head  = s_pre_head;
    uint32_t avail = head - s_cap_read_head;       // unsigned delta — wrap-safe
    if (avail > FT8_PRE_CAP) {
        // Producer lapped the consumer (ft8_task stalled > ~15 s). Pathological;
        // drop the overrun rather than copy corrupted (overwritten) ring data.
        ESP_LOGW(TAG, "FT8 pre-ring lapped (avail=%u) - consumer stalled", (unsigned)avail);
        s_cap_read_head = head - FT8_PRE_CAP;
        avail = FT8_PRE_CAP;
    }
    uint32_t space = (uint32_t)(s_ft8_target - s_ft8_idx);
    uint32_t take  = (avail < space) ? avail : space;
    if (take > 0) {
        ft8_ring_copy_to_dst(s_cap_read_head, take, (uint32_t)s_ft8_idx);
        s_ft8_idx       += (int)take;
        s_cap_read_head += take;
    }
    return s_ft8_idx;
}

// Finalize: final drain, disarm, zero-pad the tail (the slot's dead air after
// the FT8 signal). The caller's streaming loop has already run to the UTC
// boundary, so there is nothing to wait for here. Returns ESP_ERR_TIMEOUT only
// on a genuine audio failure (nothing captured / producer never advanced).
esp_err_t dsp_ft8_capture_finish(uint32_t timeout_ms)
{
    (void)timeout_ms;
    dsp_ft8_capture_progress();     // sweep up any last in-flight samples
    s_ft8_active = false;
    __sync_synchronize();

    int got = s_ft8_idx;
    if (got <= 0 || s_pre_head == s_cap_begin_head) {
        ESP_LOGW(TAG, "FT8 capture: no new audio this slot");
        return ESP_ERR_TIMEOUT;     // genuine audio failure — skip decode
    }
    if (got < s_ft8_target) {
        memset(&s_ft8_dst[got], 0, (size_t)(s_ft8_target - got) * sizeof(float));
    }
    ESP_LOGD(TAG, "FT8 capture: %d/%d samples (padded tail)", got, s_ft8_target);
    return ESP_OK;
}

// One-shot capture: arm (no backfill) + finalize. Retained for any non-streaming
// caller; not used by the live slot loop.
esp_err_t dsp_ft8_capture(float *dst_180000, uint32_t timeout_ms)
{
    esp_err_t e = dsp_ft8_capture_begin(dst_180000, 180000, 0);
    if (e != ESP_OK) return e;
    return dsp_ft8_capture_finish(timeout_ms);
}
// ----- end Step 3 v0.10 FT8 RX capture --------------------------------------

static void fft_task(void *arg);

// ⛔ xSemaphoreTake(NULL, t) is not a failed take - it is an immediate abort(),
// and a timeout argument does not save you (#154). dsp_init() runs at main.c:312
// but ui_init() is at 202, so there is a window of well over a hundred lines in
// which the UI and its LVGL timers are live and these mutexes do not exist yet.
// That is precisely the shape that rebooted the device through ft8_status.c.
//
// Treating "not created yet" as "could not take" is always safe here: every
// caller already has a failure path for a busy mutex, and pre-init there is by
// definition no concurrency to protect against.
static inline bool dsp_take(SemaphoreHandle_t m, TickType_t ticks)
{
    return m && xSemaphoreTake(m, ticks) == pdTRUE;
}

esp_err_t dsp_init(void)
{
    ESP_LOGI(TAG, "DSP init (Phase 4.2 - real-time FFT on audio ring buffer)");

    s_window = heap_caps_malloc(DSP_FFT_SIZE * sizeof(float),
                                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_workbuf = heap_caps_malloc(DSP_FFT_SIZE * 2 * sizeof(float),
                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_spectrum = heap_caps_malloc(DSP_FFT_SIZE * sizeof(float),
                                  MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    // Continuous FT8 capture pre-ring (PSRAM) — see s_ft8_pre.
    s_ft8_pre = heap_caps_malloc(FT8_PRE_CAP * sizeof(float),
                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_window || !s_workbuf || !s_spectrum || !s_ft8_pre) {
        ESP_LOGE(TAG, "Failed to allocate DSP buffers");
        return ESP_ERR_NO_MEM;
    }
    /* T134 - the SIZE was never the question; WHICH internal memory is.
     * These three stay internal on purpose (the PSRAM spill cost 10x here,
     * see the note at s_ft8_pre), but "internal" includes the slow LP/RTC
     * block, so print where each one actually landed. */
    ESP_LOGI(TAG, "Allocated buffers: window=%d B %p/%s, workbuf=%d B %p/%s, "
                  "spectrum=%d B %p/%s",
             (int)(DSP_FFT_SIZE * sizeof(float)),
             (void *)s_window,   mem_where(s_window),
             (int)(DSP_FFT_SIZE * 2 * sizeof(float)),
             (void *)s_workbuf,  mem_where(s_workbuf),
             (int)(DSP_FFT_SIZE * sizeof(float)),
             (void *)s_spectrum, mem_where(s_spectrum));

    /* Latched once: the input source cannot change without a restart
     * (rx_source_t), so reading it here keeps settings off the hot path. */
    s_src_is_real = rx_source_is_real(settings_get_rx_source());
    if (s_src_is_real)
        ESP_LOGW(TAG, "source is REAL (one channel): FT8/JS8/WSPR capture takes I "
                      "directly, the fs/4 IF mixer is bypassed");

    dsp_build_window(s_window_type);
    ESP_LOGI(TAG, "Analysis window computed (type %u)", (unsigned)s_window_type);

    esp_err_t err = dsps_fft2r_init_fc32(NULL, DSP_FFT_SIZE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "dsps_fft2r_init_fc32 failed: 0x%x (%s)",
                 err, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "esp-dsp FFT initialized for %d-pt complex", DSP_FFT_SIZE);

    s_spectrum_mtx = xSemaphoreCreateMutex();
    if (!s_spectrum_mtx) return ESP_ERR_NO_MEM;

    // v0.16.0 zoom-FFT buffers (PSRAM; only touched when zoom > x1).
    s_zoom_acc        = heap_caps_malloc(DSP_FFT_SIZE * 2 * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_zoom_workbuf    = heap_caps_malloc(DSP_FFT_SIZE * 2 * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_zoom_spectrum[0] = heap_caps_malloc(DSP_FFT_SIZE * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_zoom_spectrum[1] = heap_caps_malloc(DSP_FFT_SIZE * sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_zoom_acc || !s_zoom_workbuf || !s_zoom_spectrum[0] || !s_zoom_spectrum[1]) {
        ESP_LOGE(TAG, "Failed to allocate zoom-FFT buffers");
        return ESP_ERR_NO_MEM;
    }
    s_zoom_cfg_mtx = xSemaphoreCreateMutex();
    if (!s_zoom_cfg_mtx) return ESP_ERR_NO_MEM;

    // ---- Self-test: same as Phase 4.1 — validate the FFT works at boot ----
    const int test_bin = 100;
    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float phase = 2.0f * (float)M_PI * (float)test_bin * (float)i
                      / (float)DSP_FFT_SIZE;
        s_workbuf[2*i]     = cosf(phase) * s_window[i];
        s_workbuf[2*i + 1] = sinf(phase) * s_window[i];
    }
    dsps_fft2r_fc32(s_workbuf, DSP_FFT_SIZE);
    dsps_bit_rev_fc32(s_workbuf, DSP_FFT_SIZE);
    float peak_mag = 0.0f;
    int peak_idx = -1;
    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float re = s_workbuf[2*i];
        float im = s_workbuf[2*i + 1];
        float mag = re*re + im*im;
        if (mag > peak_mag) { peak_mag = mag; peak_idx = i; }
    }
    if (peak_idx == test_bin) {
        ESP_LOGI(TAG, "Self-test PASSED (bin %d -> bin %d)", test_bin, peak_idx);
    } else {
        ESP_LOGW(TAG, "Self-test FAILED (expected bin %d, got %d)", test_bin, peak_idx);
    }

    // Spawn the real-time FFT task on core 1 at lower priority than audio.
    // DSP_FFT_TASK_PRIORITY (dsp.h) names this 4 for rx_audio_task's benefit -
    // that task must never preempt this one.
    BaseType_t ok = xTaskCreatePinnedToCore(
        fft_task, "fft_task", 6144, NULL, DSP_FFT_TASK_PRIORITY, &s_fft_task, 1);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create fft_task");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "FFT task started");
    return ESP_OK;
}

/* ⭐ THE TWO SILENT DROPS ON THE SPECTRUM MUTEX.
 *
 * Both sides of s_spectrum_mtx give up after 10 ms and return, and neither
 * recorded it. A failed PUBLISH means an FFT frame computed and thrown away;
 * a failed GET means render_task drew nothing that tick, which
 * render_push_spacing() cannot see because it times the push, not its result.
 * Counted so "the data arrives unevenly" can be told from "the data arrives
 * evenly and sometimes is not there". Reads and resets. */
static volatile uint32_t s_spec_pub_fail;
static volatile uint32_t s_spec_get_fail;

void dsp_spectrum_mtx_fails(uint32_t *pub, uint32_t *get)
{
    if (pub) *pub = s_spec_pub_fail;
    if (get) *get = s_spec_get_fail;
    s_spec_pub_fail = 0;
    s_spec_get_fail = 0;
}

esp_err_t dsp_get_spectrum(float *dst)
{
    if (!s_spectrum_mtx || !dst) return ESP_ERR_INVALID_ARG;
    if (!dsp_take(s_spectrum_mtx, pdMS_TO_TICKS(10))) {
        s_spec_get_fail++;
        return ESP_ERR_TIMEOUT;
    }
    if (!s_have_spectrum) {
        xSemaphoreGive(s_spectrum_mtx);
        return ESP_ERR_NOT_FOUND;
    }
    memcpy(dst, s_spectrum, DSP_FFT_SIZE * sizeof(float));
    xSemaphoreGive(s_spectrum_mtx);
    return ESP_OK;
}

// Phase 5.10D: peak dBm in a window centered on the VFO bin.
// s_spectrum is the raw (non-fftshifted) post-FFT array, DC at index 0. The
// VFO sits at the +12 kHz IF offset, not at DC, so the caller passes the
// VFO's raw-array bin index (center_bin); we search +/-half_width_bins
// around it, wrapping at the array edges.
esp_err_t dsp_get_peak_dbm_around_vfo(int center_bin, int half_width_bins, float *peak_dbm)
{
    if (!s_spectrum_mtx || !peak_dbm) return ESP_ERR_INVALID_ARG;
    if (!dsp_take(s_spectrum_mtx, pdMS_TO_TICKS(10))) {
        return ESP_ERR_TIMEOUT;
    }
    if (!s_have_spectrum) {
        xSemaphoreGive(s_spectrum_mtx);
        return ESP_ERR_NOT_FOUND;
    }
    if (half_width_bins <= 0) half_width_bins = 1;
    if (half_width_bins > DSP_FFT_SIZE / 2) half_width_bins = DSP_FFT_SIZE / 2;
    center_bin = ((center_bin % DSP_FFT_SIZE) + DSP_FFT_SIZE) % DSP_FFT_SIZE;
    float peak = -1e9f;
    for (int d = -half_width_bins; d <= half_width_bins; d++) {
        int i = ((center_bin + d) % DSP_FFT_SIZE + DSP_FFT_SIZE) % DSP_FFT_SIZE;
        if (s_spectrum[i] > peak) peak = s_spectrum[i];
    }
    *peak_dbm = peak;
    xSemaphoreGive(s_spectrum_mtx);
    return ESP_OK;
}

static void log_stats(float min_db, float max_db, float mean_db)
{
    int64_t now = esp_timer_get_time();
    if (s_period_start_us == 0) { s_period_start_us = now; return; }
    if (now - s_period_start_us < STATS_PERIOD_MS * 1000) return;

    uint32_t frames = s_frames_this_period;
    s_frames_this_period = 0;
    s_period_start_us = now;
    ESP_LOGD(TAG, "Spectrum: min=%.1f dBm, max=%.1f dBm, mean=%.1f dBm, frames=%u/s",
             min_db, max_db, mean_db, (unsigned)frames);
}

// Shared DC-blocker/window/FFT/dB/publish path, used both for the normal
// panadapter pipeline and periodically during FT8 capture to keep the
// S-meter (dsp_get_peak_dbm_around_vfo reads s_spectrum) updating.
static void compute_and_publish_spectrum(int16_t *samples, float *tmp_spectrum,
                                          float *last_min, float *last_max, float *last_mean)
{
#if DSP_DC_BLOCKER
    {
        static float dc_state_I = 0.0f;
        static float dc_state_Q = 0.0f;
        const float alpha = 0.9869f;
        for (int i = 0; i < DSP_FFT_SIZE; i++) {
            float xI = (float)samples[2*i];
            float xQ = (float)samples[2*i + 1];
            float cI = xI + dc_state_I * alpha;
            float cQ = xQ + dc_state_Q * alpha;
            float yI = cI - dc_state_I;
            float yQ = cQ - dc_state_Q;
            dc_state_I = cI;
            dc_state_Q = cQ;
            samples[2*i]     = (int16_t)yI;
            samples[2*i + 1] = (int16_t)yQ;
        }
    }
#endif
    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float I = (float)samples[2*i];
        float Q = (float)samples[2*i + 1];
        float w = s_window[i];
        s_workbuf[2*i]     = I * w;
        s_workbuf[2*i + 1] = Q * w;
    }

    dsps_fft2r_fc32(s_workbuf, DSP_FFT_SIZE);
    dsps_bit_rev_fc32(s_workbuf, DSP_FFT_SIZE);

    const float floor_mag2 = 1e-12f;
    float sum_db = 0.0f;
    float min_db = +1e9f;
    float max_db = -1e9f;

    // Linear power first, so the spur subtraction can work in the domain where
    // powers add. Subtracting in dB would remove the wrong amount from any bin
    // that also carries a real signal.
    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float re = s_workbuf[2*i];
        float im = s_workbuf[2*i + 1];
        float m = re*re + im*im;
        tmp_spectrum[i] = (m < floor_mag2) ? floor_mag2 : m;
    }
    spur_map_apply(tmp_spectrum, DSP_FFT_SIZE);

    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float mag2 = tmp_spectrum[i];
        if (mag2 < floor_mag2) mag2 = floor_mag2;
        if (s_avg_active) s_avg_acc[i] += mag2;
        float db = 10.0f * log10f(mag2) + DSP_DB_CALIBRATION_OFFSET;
        tmp_spectrum[i] = db;
        sum_db += db;
        if (db < min_db) min_db = db;
        if (db > max_db) max_db = db;
    }
    if (s_avg_active && ++s_avg_have >= s_avg_want) {
        s_avg_active = false;
        s_avg_done   = true;
    }
    *last_min = min_db;
    *last_max = max_db;
    *last_mean = sum_db / (float)DSP_FFT_SIZE;

    if (dsp_take(s_spectrum_mtx, pdMS_TO_TICKS(10))) {
        memcpy(s_spectrum, tmp_spectrum, DSP_FFT_SIZE * sizeof(float));
        s_have_spectrum = true;
        xSemaphoreGive(s_spectrum_mtx);
    } else {
        s_spec_pub_fail++;   /* computed, then thrown away - see above */
    }

    s_frames_this_period++;
    log_stats(*last_min, *last_max, *last_mean);
}

void dsp_avg_start(uint32_t frames)
{
    if (!s_avg_acc) {
        s_avg_acc = heap_caps_malloc(DSP_FFT_SIZE * sizeof(float),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_avg_acc) return;
    }
    if (frames == 0) frames = 1;
    s_avg_done = false;
    memset(s_avg_acc, 0, DSP_FFT_SIZE * sizeof(float));
    s_avg_have = 0;
    s_avg_want = frames;
    s_avg_active = true;      // set last: the FFT task tests this to start
}

bool dsp_avg_ready(float *dst)
{
    if (!s_avg_done || !dst || !s_avg_acc) return false;
    float inv = 1.0f / (float)((s_avg_have > 0) ? s_avg_have : 1);
    for (int i = 0; i < DSP_FFT_SIZE; i++)
        dst[i] = 10.0f * log10f(s_avg_acc[i] * inv) + DSP_DB_CALIBRATION_OFFSET;
    s_avg_done = false;
    return true;
}

/* Zoom-FFT overlap. 1 = none: a new zoomed spectrum every DSP_FFT_SIZE
 * decimated samples, i.e. 46.9/D per second - at D=16 one every 341 ms, so a
 * waterfall running faster than that repeats rows. K > 1 hops DSP_FFT_SIZE/K
 * instead, capped at K = D (beyond that the zoom FFT would outrun the base
 * one). Each spectrum still covers the full DSP_FFT_SIZE window, so the
 * resolution is unchanged; only the rate rises, at K FFTs per window.
 * The Tab5 keeps 1 - an off-device build with cycles to spare sets it. */
#ifndef ZOOM_OVERLAP_MAX
#define ZOOM_OVERLAP_MAX 1
#endif

static volatile uint32_t s_zoom_frames;   /* zoom spectra produced, ever */
uint32_t dsp_zoom_frames(void) { return s_zoom_frames; }
/* zoom_process() entries. 0 in a window means the zoom path did not run at
 * all (FT8 and the other full-screen modes keep the zoom setting but never
 * feed it), which cpu_stats must not report as a stalled zoom FFT. */
static volatile uint32_t s_zoom_calls;
uint32_t dsp_zoom_calls(void) { return s_zoom_calls; }

static void zoom_run_fft(int k)
{
    s_zoom_frames++;
    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float w = s_window[i];
        s_zoom_workbuf[2*i]     = s_zoom_acc[2*i]     * w;
        s_zoom_workbuf[2*i + 1] = s_zoom_acc[2*i + 1] * w;
    }
    dsps_fft2r_fc32(s_zoom_workbuf, DSP_FFT_SIZE);
    dsps_bit_rev_fc32(s_zoom_workbuf, DSP_FFT_SIZE);

    // Write into the buffer that isn't currently published (index 0 the
    // first time, when s_zoom_ready_idx is still -1).
    int ridx = s_zoom_ready_idx;
    int widx = (ridx == 0) ? 1 : 0;
    float *out = s_zoom_spectrum[widx];
    const float *prev = (ridx >= 0) ? s_zoom_spectrum[ridx] : NULL;

    // Light EMA across successive zoom-FFT frames to take the edge off
    // frame-to-frame jumps at high decimation (slower cadence). Too low an
    // alpha smears/blurs the waterfall (signals visibly trail/fade), so
    // keep this fairly high - it's a touch-up, not the main smoothing.
    /* 0.6 per frame at no overlap. With K frames in the same time the EMA
     * must be (1 - 0.4^(1/K)) to keep the same time constant in SECONDS -
     * otherwise more frames would mean less smoothing, and the waterfall
     * would look noisier for a change that only meant to make it fresher. */
    const float alpha = (k <= 1) ? 0.6f : 1.0f - powf(0.4f, 1.0f / (float)k);
    const float floor_mag2 = 1e-12f;
    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float re = s_zoom_workbuf[2*i];
        float im = s_zoom_workbuf[2*i + 1];
        float mag2 = re*re + im*im;
        if (mag2 < floor_mag2) mag2 = floor_mag2;
        float db = 10.0f * log10f(mag2) + DSP_DB_CALIBRATION_OFFSET;
        out[i] = prev ? (alpha * db + (1.0f - alpha) * prev[i]) : db;
    }
    s_zoom_ready_idx = widx;
}

// Mix the pan-center to DC, LPF + decimate by D, accumulate DSP_FFT_SIZE
// decimated complex samples and run a second FFT. `samples` is the same
// (already DC-blocked) buffer compute_and_publish_spectrum just used.
static void zoom_process(const int16_t *samples)
{
    s_zoom_calls++;
    int D;
    int gen;
    float fshift;
    if (!dsp_take(s_zoom_cfg_mtx, 0)) return;
    D = s_zoom_decim;
    gen = s_zoom_gen;
    fshift = s_zoom_fshift_hz;
    xSemaphoreGive(s_zoom_cfg_mtx);

    if (D <= 1) {
        s_zoom_ready_idx = -1;
        s_zoom_applied_gen = -1;  // force re-init if D goes back up
        return;
    }

    if (gen != s_zoom_applied_gen) {
        float cutoff_norm = 0.45f / (float)D;
        zoom_design_lpf(s_zoom_lpf_taps, ZOOM_FIR_LEN, cutoff_norm);
        memset(s_zoom_fir_delay_i, 0, sizeof(s_zoom_fir_delay_i));
        memset(s_zoom_fir_delay_q, 0, sizeof(s_zoom_fir_delay_q));
        dsps_fird_init_f32(&s_zoom_fir_i, s_zoom_lpf_taps, s_zoom_fir_delay_i, ZOOM_FIR_LEN, D);
        dsps_fird_init_f32(&s_zoom_fir_q, s_zoom_lpf_taps, s_zoom_fir_delay_q, ZOOM_FIR_LEN, D);

        float omega = -2.0f * (float)M_PI * fshift / (float)DSP_SAMPLE_RATE_HZ;
        s_zoom_rot_re = cosf(omega);
        s_zoom_rot_im = sinf(omega);
        s_zoom_phase_re = 1.0f;
        s_zoom_phase_im = 0.0f;
        s_zoom_acc_idx = 0;
        s_zoom_ready_idx = -1;
        s_zoom_applied_gen = gen;
    }

    for (int i = 0; i < DSP_FFT_SIZE; i++) {
        float I = (float)samples[2*i];
        float Q = (float)samples[2*i + 1];
        float ri = s_zoom_phase_re, rq = s_zoom_phase_im;
        s_zoom_mix_i[i] = I * ri - Q * rq;
        s_zoom_mix_q[i] = I * rq + Q * ri;
        float nr = ri * s_zoom_rot_re - rq * s_zoom_rot_im;
        float nq = ri * s_zoom_rot_im + rq * s_zoom_rot_re;
        s_zoom_phase_re = nr;
        s_zoom_phase_im = nq;
    }
    // Periodic renormalization keeps the NCO phasor on the unit circle.
    float mag2 = s_zoom_phase_re * s_zoom_phase_re + s_zoom_phase_im * s_zoom_phase_im;
    if (mag2 < 0.95f || mag2 > 1.05f) {
        float inv = 1.0f / sqrtf(mag2);
        s_zoom_phase_re *= inv;
        s_zoom_phase_im *= inv;
    }

    int n_out_target = DSP_FFT_SIZE / D;
    // Measured, not assumed: this runs on fft_task, the audio ring's SOLE
    // consumer, and #51 is the standing reminder of what starving it costs. The
    // window period is 1024/48000 = 21.3 ms, so what matters is this figure
    // against that. Silent unless zoomed (D > 1), i.e. never in normal use.
    int64_t t0 = esp_timer_get_time();
    int n_out_i = dsps_fird_f32(&s_zoom_fir_i, s_zoom_mix_i, s_zoom_dec_i, n_out_target);
    int n_out_q = dsps_fird_f32(&s_zoom_fir_q, s_zoom_mix_q, s_zoom_dec_q, n_out_target);
    s_zoomfir_us += (uint32_t)(esp_timer_get_time() - t0);
    /* ⛔ ESP_LOGD, NOT LOGI - THIS RUNS ON fft_task, ONCE PER SECOND, WHILE ZOOMED.
     *
     * The comment above says "silent unless zoomed (D > 1), i.e. never in normal
     * use". That is wrong about how the radio is actually operated: the operator
     * sits at x2 for ordinary listening, so this fired 1/s for the whole session
     * - 254 lines in one 4-minute window of the 2026-09-22 capture.
     *
     * fft_task is the audio ring's SOLE consumer and #51 is the standing record
     * of what starving it costs. A console write from it is the one thing this
     * task must not do on a cadence; the console is USB Serial/JTAG, which can
     * block on the host, and every line also goes through the diag ring.
     *
     * ⚠ NOT ESTABLISHED as the cause of the audio break-ups the operator
     * reported the same day - core 0 was also at 1% idle with the display
     * invalidating ~21 screens/s, and the two were not separated. Demoted
     * because periodic debug output on this task is wrong regardless of which
     * one it turns out to be. LOGD is compiled out at the default log level;
     * raise the level if the measurement is wanted again. */
    if (++s_zoomfir_n >= 47) {   // ~1 s of windows at 46.9 Hz
        ESP_LOGD(TAG, "ZOOMFIR: %u taps D=%d  %.3f ms/window avg (window period 21.3 ms)",
                 (unsigned)ZOOM_FIR_LEN, D,
                 (double)s_zoomfir_us / (double)s_zoomfir_n / 1000.0);
        s_zoomfir_us = 0;
        s_zoomfir_n  = 0;
    }
    int n_out = (n_out_i < n_out_q) ? n_out_i : n_out_q;

    for (int i = 0; i < n_out; i++) {
        if (s_zoom_acc_idx < DSP_FFT_SIZE) {
            s_zoom_acc[2*s_zoom_acc_idx]     = s_zoom_dec_i[i];
            s_zoom_acc[2*s_zoom_acc_idx + 1] = s_zoom_dec_q[i];
            s_zoom_acc_idx++;
        }
        if (s_zoom_acc_idx >= DSP_FFT_SIZE) {
            const int k = (ZOOM_OVERLAP_MAX < D) ? ZOOM_OVERLAP_MAX : D;
            zoom_run_fft(k);
#if ZOOM_OVERLAP_MAX > 1
            /* Keep the newest DSP_FFT_SIZE - hop samples as the start of the
             * next window. zoom_run_fft() windows into s_zoom_workbuf, so
             * s_zoom_acc itself is still the raw samples here. */
            const int hop  = DSP_FFT_SIZE / k;
            const int keep = DSP_FFT_SIZE - hop;
            if (keep > 0)
                memmove(s_zoom_acc, s_zoom_acc + 2 * hop,
                        (size_t)keep * 2 * sizeof(s_zoom_acc[0]));
            s_zoom_acc_idx = keep;
#else
            s_zoom_acc_idx = 0;
#endif
        }
    }
}

// Update the zoom-FFT configuration. Called from the UI/LVGL task on every
// zoom/pan change; fft_task picks up the new generation on its next iteration.
void dsp_set_zoom(float zoom_factor, int pan_offset_bins, int if_bin_shift)
{
    int D = 1;
    if (zoom_factor >= 16.0f)      D = 16;
    else if (zoom_factor >= 8.0f)  D = 8;
    else if (zoom_factor >= 4.0f)  D = 4;
    else if (zoom_factor >= 2.0f)  D = 2;
    float residual = zoom_factor / (float)D;

    const int N = DSP_FFT_SIZE;
    int c = ((if_bin_shift + pan_offset_bins) % N + N) % N;
    int signed_bin = (c >= N / 2) ? c - N : c;
    float fshift_hz = (float)signed_bin * (float)DSP_SAMPLE_RATE_HZ / (float)N;

    if (!s_zoom_cfg_mtx) return;
    if (dsp_take(s_zoom_cfg_mtx, portMAX_DELAY)) {
        s_zoom_decim     = D;
        s_zoom_residual  = residual;
        s_zoom_fshift_hz = fshift_hz;
        s_zoom_gen++;
        xSemaphoreGive(s_zoom_cfg_mtx);
    }
}

int dsp_get_zoom_decim(void)
{
    return s_zoom_decim;
}

float dsp_get_zoom_residual(void)
{
    return s_zoom_residual;
}

const float *dsp_get_zoom_spectrum(void)
{
    if (s_zoom_decim <= 1) return NULL;
    int idx = s_zoom_ready_idx;
    if (idx < 0) return NULL;
    return s_zoom_spectrum[idx];
}

// ---- RX audio out: real-time forward-ring API -------------------------

// Allocate the ring now, before WiFi/BLE/spots fragment RAM for the rest of
// the session. Found 2026-09-04: creating it lazily on first CW/SSB
// activation (the old behaviour of dsp_rxaudio_forward_enable() below) meant
// the 24 KB contiguous request competed with a heap that only gets MORE
// fragmented as the session runs, so a unit that had been up for a while
// could never get it. Call this as early as possible (rx_audio_preopen(),
// same place I2S grabs its DMA RAM before the USB host starts). Idempotent.
//
// ⭐ PSRAM, NOT MALLOC_CAP_INTERNAL (2026-09-30). This was internal RAM, and
// the comment here used to end "24 KB sitting idle is cheap next to losing RX
// audio for a whole session". That trade was measured against the wrong thing.
// On ESP32-P4 internal RAM IS the MALLOC_CAP_DMA pool, so this 24 KB was being
// taken straight out of the pool the SD card needs - and the SD path needs a
// SMALL DMA allocation on EVERY 512 B block transfer, forever, not once.
//
// Gyula HA3HZ, qmx-diag-20260930-0914, RX audio on (CW to the Tab5 speaker):
//
//     rx_audio_preopen (I2S)   dma= 92767 (lblk 40960)   <- 21.6 KB I2S
//     dsp: rxaudio_ring created early (24576 bytes)      <- + this 24 KB
//     ...
//     rx_audio_init            dma=  8179 (lblk  6400)   <- end of boot
//
// 8179 B of DMA-capable RAM left, 6400 B largest block. His card then mounted,
// wrote README.txt + qso.adi (163655 B) + qmx-config.txt fine, and died on the
// next transfer: spi_master.c's setup_priv_desc() could not get its per-block
// bounce buffer, and it fails AFTER poll_data_token() has succeeded, i.e. with
// the card already streaming. sdspi_host_start_command() then drops CS with
// the card mid-block, so every later command reads a garbage R1 (0x108
// ESP_ERR_INVALID_RESPONSE, CMD13 status 0xff3f = MISO stuck idle-high) and
// sd_archive counts five of those and unmounts. Remount cannot recover it:
// mount retry 1/12 failed on a 516 B DMA alloc, retry 2/12 on a 64 B one.
// My bench never showed any of it - it ends boot at dma=40695 lblk=31744.
//
// So: one transient shortage kills the card for the whole session, and this
// ring is the single biggest thing standing between the SD path and enough
// headroom to survive. The ring itself has no reason to be DMA-capable - it is
// a plain byte buffer of audio samples, written by audio_task (process_rx) and
// read by rx_audio_task, both ordinary tasks, so PSRAM is safe here. It never
// goes near an ISR. At 48 kHz stereo it carries 192 KB/s against PSRAM that
// sustains far more, with ~14 MB free.
//
// This also retires the fragility the 2026-09-04 note was written about: a
// 24 KB contiguous request is hard in a fragmented internal heap and trivial
// in PSRAM, so the "unit that had been up for a while could never get it"
// failure cannot happen either way round.
//
// ⚠ NOT yet confirmed to fix Gyula's card - his unit is the only place the
// fault has ever been seen, and my bench has 5x his DMA headroom so it cannot
// reproduce it. What IS measured here is the 24 KB coming back.
void dsp_rxaudio_ring_preinit(void)
{
    if (s_rxaudio_ring != NULL) return;
    s_rxaudio_ring = xRingbufferCreateWithCaps(
        RXAUDIO_RING_BYTES, RINGBUF_TYPE_BYTEBUF,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_rxaudio_ring == NULL) {
        ESP_LOGE(TAG, "rxaudio_ring preinit alloc failed");
        return;
    }
    ESP_LOGI(TAG, "rxaudio_ring created early (%d bytes)", RXAUDIO_RING_BYTES);
}

void dsp_rxaudio_forward_enable(bool en)
{
    if (en && s_rxaudio_ring == NULL) {
        // Preinit didn't run (or failed) - fall back to the old lazy path so
        // this still works, just without the fragmentation head start.
        dsp_rxaudio_ring_preinit();
        if (s_rxaudio_ring == NULL) return;
    }
    s_rxaudio_forward = en;
}

// Producer: called by audio.c for every decoded chunk. Best-effort (0-tick);
// if the consumer is briefly behind, the oldest unread audio is the loss.
void dsp_rxaudio_forward(const int16_t *pairs, size_t n_pairs)
{
    if (!s_rxaudio_forward || s_rxaudio_ring == NULL || pairs == NULL || n_pairs == 0) return;
    /* 2026-11-15: a full ring dropped the chunk with no trace. bench1 showed
     * rx_audio intake 1-2 % short on a busy RTTY scene while the QMX delivered
     * 48k pairs/s, and rx_audio frames reached 153-191 ms against this ring's
     * 128 ms. Counted so that question has a number. */
    s_rxaudio_offered += (uint32_t)n_pairs;
    size_t bytes = n_pairs * 2 * sizeof(int16_t);
    size_t free_b = xRingbufferGetCurFreeSize(s_rxaudio_ring);
    if (free_b < s_rxaudio_free_min) s_rxaudio_free_min = (uint32_t)free_b;
    if (xRingbufferSend(s_rxaudio_ring, pairs, bytes, 0) != pdTRUE)
        s_rxaudio_drop_pairs += (uint32_t)n_pairs;
}

uint32_t dsp_rxaudio_offered_pairs(void) { return s_rxaudio_offered; }

uint32_t dsp_rxaudio_backlog_pairs(void)
{
    if (s_rxaudio_ring == NULL) return 0;
    size_t free_b = xRingbufferGetCurFreeSize(s_rxaudio_ring);
    return (free_b >= RXAUDIO_RING_BYTES) ? 0
         : (uint32_t)((RXAUDIO_RING_BYTES - free_b) / (2 * sizeof(int16_t)));
}

void dsp_rxaudio_fwd_stats(uint32_t *drop_pairs, uint32_t *free_min_bytes)
{
    if (drop_pairs)     *drop_pairs = s_rxaudio_drop_pairs;
    if (free_min_bytes) *free_min_bytes = s_rxaudio_free_min;
    s_rxaudio_drop_pairs = 0;
    s_rxaudio_free_min = UINT32_MAX;
}

// Consumer: fill up to n_pairs (loops over BYTEBUF wrap). Returns pairs read.
size_t dsp_rxaudio_read(int16_t *dst, size_t n_pairs, uint32_t timeout_ms)
{
    if (s_rxaudio_ring == NULL || dst == NULL || n_pairs == 0) return 0;
    size_t want_bytes = n_pairs * 2 * sizeof(int16_t);
    size_t got_bytes  = 0;
    uint8_t *d = (uint8_t *)dst;
    // First read blocks up to timeout; the wrap remainder is non-blocking.
    while (got_bytes < want_bytes) {
        size_t chunk = 0;
        uint32_t to = (got_bytes == 0) ? timeout_ms : 0;
        void *item = xRingbufferReceiveUpTo(s_rxaudio_ring, &chunk, pdMS_TO_TICKS(to),
                                            want_bytes - got_bytes);
        if (item == NULL) break;
        memcpy(d + got_bytes, item, chunk);
        vRingbufferReturnItem(s_rxaudio_ring, item);
        got_bytes += chunk;
    }
    return got_bytes / (2 * sizeof(int16_t));
}

static void fft_task(void *arg)
{
    // Local scratch buffers
    static int16_t samples[DSP_FFT_SIZE * 2];   // 1024 stereo pairs = 2048 int16
    static float tmp_spectrum[DSP_FFT_SIZE];     // dB output, local before copying

    // Track most recent stats for periodic logging
    float last_min = 0, last_max = 0, last_mean = 0;

    while (1) {
        // While a network transfer is in flight, give up the CPU: drain the
        // ring but skip all FFT/FT8 work. This stops fft_task (pri 4) from
        // preempting the transfer, and cascades to halt FT8 capture/decode.
        // Resumes the instant the flag clears.
        //
        // ⚠ THE OLD DRAIN COULD NOT KEEP UP, and its comment claimed it could.
        // It read ONE window (1024 pairs) and then slept 50 ms - about 20,000
        // pairs/s against the ~48,000 pairs/s the QMX actually produces. So it
        // fell behind more than 2:1 and the ring overflowed continuously for
        // the whole of every upload and every OTA download: measured on
        // hardware 2026-08-23 as "DROPPED=17904 (ring full)" then "DROPPED=28128"
        // one second apart. That in turn keeps audio_task (pri 6, core 0,
        // polling with no delay) in a discard loop it was never meant to run.
        //
        // Drain until the backlog is actually gone, then sleep briefly. The
        // guard bounds the loop in case production genuinely outruns us, so a
        // fast producer can never turn this into a spin.
        if (s_xfer_quiet) {
            uint32_t guard = 0;
            while (audio_ring_backlog_pairs() >= DSP_FFT_SIZE && guard++ < 64) {
                audio_read_samples(samples, DSP_FFT_SIZE, 0);
            }
            s_xfer_quiet_settled = true;   // observed the flag, ring is down
            // ⚠ 50 ms, NOT 5. Draining properly is the fix; waking 200x/s to
            // check is a regression - "quiet" has to mean IDLE, and fft_task
            // shares core 1 with the OTA task. A first version of this fix used
            // 5 ms and made the quiet state ten times busier than the one it
            // replaced, while reporting itself settled because the ring was
            // empty. Emptying the ring and being idle are not the same claim.
            //
            // 50 ms is safe with a real drain behind it: ~48,000 pairs/s makes
            // ~2,400 pairs in that window, so the loop above does two reads and
            // stops, where the old single-read version fell behind 2:1 forever.
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // Block until we have a full FFT window of stereo pairs (1024 pairs).
        /* #298: taken BEFORE the window is consumed, so it describes THIS
         * spectrum rather than the next one. */
        s_spec_dial_hz = audio_dial_for_last_read();
        // audio_read_samples may return less than requested - loop until full.
        size_t got = 0;
        while (got < DSP_FFT_SIZE) {
            size_t want = DSP_FFT_SIZE - got;
            size_t r = audio_read_samples(&samples[got * 2], want, 50);
            if (r == 0) {
                // No data yet (audio not streaming) - keep waiting
                continue;
            }
            got += r;
        }

        // FT8 continuous-capture branch. While in FT8 mode we ALWAYS mix the
        // QMX +12 kHz IF to DC (fs/4 sign-flip), decimate /4, and append the
        // decimated 12 kHz samples to the continuous pre-ring — whether or not a
        // slot capture is currently armed. This closes the old boundary->arm
        // discard gap (see s_ft8_pre): the low-priority ft8_task arms each slot's
        // capture 85-176 ms after the UTC boundary, and this branch used to
        // DISCARD that gap, throwing away the start of every FT8 signal (its
        // Costas sync array), so late-armed slots decoded far fewer signals than
        // the first, on-time slot. The gap audio now lives in the ring and
        // dsp_ft8_capture_begin() backfills it. dsp_ft8_capture_progress()
        // (consumer task) copies the ring into the caller's dst.
        // WSPR needs this identical chain - IF to DC, /4 to 12 kHz, pre-ring -
        // and differs only in window length and what decodes it, so the branch
        // is shared rather than duplicated. See ui_mode_uses_iq_capture().
        if (ui_mode_uses_iq_capture(ui_mode_get())) {
            // FT8-mode entry edge: reset the decimation FIR + ring so a stale
            // delay line / old sample counter can't leak into slot 0.
            if (!s_ft8_in_mode) {
                memset(s_ft8_fir_delay, 0, sizeof(s_ft8_fir_delay));
                dsps_fird_init_f32(&s_ft8_fir, (float *)s_ft8_lpf_taps,
                                   s_ft8_fir_delay, 31, 4);
                s_pre_head       = 0;
                s_cap_read_head  = 0;
                s_ft8_in_mode    = true;
                /* New time base for the new mode - see time_base_check(). */
                s_tb_anchor_us   = esp_timer_get_time();
                s_tb_anchor_head = 0;
                s_tb_bucket_us   = s_tb_anchor_us;
                s_tb_bucket_min  = INT32_MAX;
            }
            /* Dev loss simulator (dsp_sim_audio_drop): throw this window away
             * as if it had never crossed the USB wire. */
            if (s_simdrop_ms) {
                int64_t tnow = esp_timer_get_time();
                if (s_simdrop_left_pairs <= 0 && tnow >= s_simdrop_next_us) {
                    s_simdrop_left_pairs = (int32_t)(s_simdrop_ms * 48);
                    s_simdrop_next_us    = tnow + (int64_t)s_simdrop_every_s * 1000000;
                }
                if (s_simdrop_left_pairs > 0) {
                    s_simdrop_left_pairs -= DSP_FFT_SIZE;
                    continue;
                }
            }
            /* ⛔ A REAL SOURCE HAS NO IF TO MIX DOWN.
             *
             * The QMX puts the signal of interest at +12 kHz in its IQ
             * stream, so the loop below multiplies by e^-j*2pi*fs/4 and
             * takes the real part - the {+I,+Q,-I,-Q} pattern - landing it
             * at DC before the /4 decimation to a real 12 kHz baseband.
             *
             * The 3.5 mm jack delivers audio that is ALREADY at baseband.
             * Mixing it would move 300-3000 Hz FT8 tones down to around
             * -11.7 kHz and every decode would simply stop, with nothing
             * anywhere reporting an error.
             *
             * Take I, which line_in.c fills with the original audio delayed
             * by the Hilbert group delay - NOT the Hilbert output, whose
             * response is weakest exactly where the FT8 tones are. A
             * constant delay is invisible to a decoder that re-syncs every
             * slot. The same /4 decimating LPF then runs unchanged. */
            if (s_src_is_real) {
                for (int i = 0; i < DSP_FFT_SIZE; i++)
                    s_ft8_mix_buf[i] = (float)samples[2*i];
            } else {
                for (int i = 0; i < DSP_FFT_SIZE; i += 4) {
                    s_ft8_mix_buf[i + 0] =  (float)samples[2*(i+0)];      // +I
                    s_ft8_mix_buf[i + 1] =  (float)samples[2*(i+1) + 1];  // +Q
                    s_ft8_mix_buf[i + 2] = -(float)samples[2*(i+2)];      // -I
                    s_ft8_mix_buf[i + 3] = -(float)samples[2*(i+3) + 1];  // -Q
                }
            }
            // NB: dsps_fird_f32's `len` is OUTPUT length: 256 out from 1024 in.
            int n_out = dsps_fird_f32(&s_ft8_fir, s_ft8_mix_buf,
                                      s_ft8_dec_buf, DSP_FFT_SIZE / 4);
            if (n_out > 0 && s_ft8_pre) {
                uint32_t pos   = s_pre_head % FT8_PRE_CAP;
                uint32_t first = FT8_PRE_CAP - pos;
                if (first > (uint32_t)n_out) first = (uint32_t)n_out;
                memcpy(&s_ft8_pre[pos], s_ft8_dec_buf, first * sizeof(float));
                if ((uint32_t)n_out > first)
                    memcpy(&s_ft8_pre[0], &s_ft8_dec_buf[first],
                           ((uint32_t)n_out - first) * sizeof(float));
                __sync_synchronize();
                s_pre_head += (uint32_t)n_out;
            }
            s_ft8_iter_count++;
            s_ft8_total_n_out += n_out;
            int64_t now = esp_timer_get_time();
            if (s_ft8_pre) time_base_check(now);
            /* Every 10 s, was every second (2026-09-13 log audit). Counts are
             * over the whole window, so ~480 iters / ~120000 smp is healthy.
             * The time-base check above still reports any real gap at once. */
            if (now - s_ft8_last_log_us > 10000000) {
                ESP_LOGI(TAG, "capture (10 s): %u iters %u smp head=%u active=%d idx=%d/%d",
                    (unsigned)s_ft8_iter_count, (unsigned)s_ft8_total_n_out,
                    (unsigned)s_pre_head, (int)s_ft8_active, s_ft8_idx, s_ft8_target);
                s_ft8_iter_count = 0;
                s_ft8_total_n_out = 0;
                s_ft8_last_log_us = now;
            }
            // S-meter: every ~10th window, publish spectrum from the raw IQ
            // samples[] (un-mixed — the fs/4 mixer wrote s_ft8_mix_buf, not
            // samples[]), so it stays IF-bin-aligned for the VFO peak reader.
            if (++s_ft8_smeter_tick >= 10) {
                s_ft8_smeter_tick = 0;
                compute_and_publish_spectrum(samples, tmp_spectrum, &last_min, &last_max, &last_mean);
            }
            continue;
        }
        // Not FT8 mode: mark exit so the next FT8 entry resets the FIR/ring.
        s_ft8_in_mode = false;
        // DC blocker, windowing, FFT, dB conversion, publish to s_spectrum
        // (normal panadapter path).
        compute_and_publish_spectrum(samples, tmp_spectrum, &last_min, &last_max, &last_mean);

        // v0.16.0 zoom-FFT: mix/decimate/accumulate toward a second,
        // higher-resolution FFT centered on the pan target. No-op when
        // zoom <= x2 (s_zoom_decim == 1). Reuses `samples`, which
        // compute_and_publish_spectrum already DC-blocked in place.
        zoom_process(samples);
    }
}