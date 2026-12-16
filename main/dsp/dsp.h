#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

// FFT configuration constants (visible to consumers like the renderer in Phase 5)
#define DSP_FFT_SIZE       1024
#define DSP_SAMPLE_RATE_HZ 48000

// fft_task's own FreeRTOS priority (core 1). Named so any task that must
// never preempt it - rx_audio_task is the reason this got named at all,
// see rx_audio.h - can assert against it at compile time instead of the two
// numbers silently drifting apart. fft_task is created with this literal in
// dsp.c; if that ever changes, this must change with it.
#define DSP_FFT_TASK_PRIORITY 4

// Phase 5.8: dBm calibration offset. Added to every dB value before display so
// readings match real-world signal strength. Procedure: with QMX on dummy load,
// log the per-second MEDIAN dB across all bins (= noise floor in raw dB);
// the offset is then -130 - median.
// In the header because spur_map.c must UNDO it: the spectra it compares are
// dBm, but the powers it subtracts go back into raw FFT magnitude-squared.
#ifndef DSP_DB_CALIBRATION_OFFSET
#define DSP_DB_CALIBRATION_OFFSET -148.0f  /* measured against QMX on dummy load (-130 dBm floor target) */
#endif

// Bin frequency width = sample_rate / FFT_SIZE = 46.875 Hz at 48000/1024
// Total span = sample_rate (i.e., -24 kHz to +24 kHz around tuned center)

/**
 * @brief Initialize the DSP subsystem.
 *
 * Phase 4.1: Initialize esp-dsp, allocate FFT working buffers (window,
 *            interleaved real/imag input, magnitude output), prove the
 *            FFT primitive runs end-to-end on a synthetic input.
 * Phase 4.2+: replaces the audio.c stub consumer with a real FFT task.
 *
 * Must be called AFTER audio_init() so the ring buffer exists.
 */
esp_err_t dsp_init(void);

/**
 * @brief Select the FFT analysis window (affects spectrum + waterfall sharpness).
 *
 * 0 = Blackman-Harris (default; lowest spectral leakage, widest main lobe so
 *     signals look a touch fatter), 1 = Hann (narrowest main lobe -> sharpest
 *     signals, slightly higher side-lobe haze), 2 = Nuttall (middle ground).
 * Rebuilds the window in place; the change is visible on the next FFT frame.
 * Safe to call after dsp_init() at any time.
 */
/* #298: the dial the samples behind the CURRENT spectrum were captured under.
 * Drawing must locate bins with this, not with the live dial - the pipeline is
 * hundreds of ms deep and its depth was measured varying better than 2:1. */
/* True when the samples come from a REAL (one-channel) source - the 3.5 mm
 * jack - rather than complex IQ. line_in.c synthesises the quadrature with a
 * Hilbert transform, so the spectrum is one-sided and correct, but there is
 * no RF dial behind it: the frequency axis is AUDIO Hz, and the negative half
 * of the span is empty because one channel cannot fill it.
 *
 * Latched at dsp_init(); the source cannot change without a restart. */
bool dsp_source_is_real(void);

uint32_t dsp_get_spectrum_dial_hz(void);

void dsp_set_window(uint8_t idx);

/**
 * @brief Quiet the FFT/FT8 processing during an outbound network transfer.
 *
 * When true, fft_task drains the audio ring but skips all FFT/FT8 work and
 * sleeps, freeing the core so a QRZ/eQSL upload's TLS handshake isn't preempted
 * (fft_task is priority 4, the upload task priority 3). Cascades to pause FT8
 * capture/decode. Resumes instantly when cleared. Wrap transfers true/false.
 */
void dsp_set_transfer_quiet(bool quiet);

// True once fft_task has actually observed a quiet request and drained the
// audio ring. Setting the flag is not enough on its own - it is cooperative,
// and anything that needs a genuinely idle system (a long flash verify) must
// wait for this, bounded, before starting.
bool dsp_transfer_quiet_settled(void);

/**
 * @brief Get a snapshot of the latest spectrum.
 *
 * @param[out] dst       Destination array of DSP_FFT_SIZE floats (dB units)
 * @return ESP_OK if a fresh spectrum was copied, ESP_ERR_NOT_FOUND if no
 *         spectrum has been computed yet.
 */
esp_err_t dsp_get_spectrum(float *dst);

/* Spectrum-mutex take failures since the previous call, then reset. `pub` is
 * FFT frames computed and dropped because the publish could not get the lock;
 * `get` is ticks where render_task asked for a spectrum and was refused. Both
 * are frames the operator never saw, and neither showed up anywhere before. */
void dsp_spectrum_mtx_fails(uint32_t *pub, uint32_t *get);

// Average LINEAR power over the next `frames` FFT frames, then convert to dB.
// A single frame is Rayleigh-noisy (+/-13 dB bin to bin), so anything that has
// to compare two spectra - spur_map.c's dial-nudge detector - needs averaging
// to tell a real difference from luck. Averaging in the linear domain matters:
// averaging dB would bias every result low.
void dsp_avg_start(uint32_t frames);

// True once the run has completed; copies DSP_FFT_SIZE dB values into `dst` and
// disarms. Poll it - the accumulation happens on the FFT task.
bool dsp_avg_ready(float *dst);

// Phase 5.10D: peak dBm in a window centered on the VFO bin.
// center_bin: index of the VFO bin in the raw (non-fftshifted) FFT array
// (i.e. ui_get_if_bin_shift(DSP_FFT_SIZE), wrapped into [0, DSP_FFT_SIZE)).
// half_width_bins=64 at 48 kHz/1024 ~ ±3 kHz.
// Returns peak via *peak_dbm. ESP_ERR_NOT_FOUND if no spectrum yet.
esp_err_t dsp_get_peak_dbm_around_vfo(int center_bin, int half_width_bins, float *peak_dbm);

// Step 3 v0.10 FT8 RX: one-shot slot capture.
// When armed, the FFT task diverts its 1024-sample reads through a mixer
// (-12 kHz IF removal via fs/4 sign-flip), then an esp-dsp 31-tap FIR
// decimator (/4 -> 12 kHz mono real), filling dst with exactly 180000
// samples (= 15 s at 12 kHz). DC blocker / panadapter FFT / spectrum push
// are skipped during capture; waterfall freezes for the duration.
// dst MUST point to 180000 floats in PSRAM (heap_caps_malloc).
// Returns ESP_OK on success, ESP_ERR_TIMEOUT if no audio after timeout_ms.
esp_err_t dsp_ft8_capture(float *dst_180000, uint32_t timeout_ms);

// Incremental capture (v0.18 fast-decode + boundary-discard fix): arm / poll /
// finalize variant of dsp_ft8_capture. Audio is sourced from a continuous
// pre-ring the producer fills every window while in FT8 mode, so the window is
// anchored to the UTC boundary rather than to when the caller armed it. Usage:
//   dsp_ft8_capture_begin(scratch, 180000, start_off_ms * 12);
//   while (...) { int n = dsp_ft8_capture_progress(); process new whole blocks; delay; }
//   dsp_ft8_capture_finish(ms_to_boundary);   // disarms + zero-pads the tail
// backfill_samples = how many decimated samples back from "now" the UTC boundary
// was (start_off_ms * 12), so begin() can prepend that gap from the pre-ring.
// dst MUST point to >= target_samples floats in PSRAM and stay valid until
// finish() returns. progress() returns the decimated-12 kHz sample count so far.
esp_err_t dsp_ft8_capture_begin(float *dst, uint32_t target_samples,
                                uint32_t backfill_samples);
int       dsp_ft8_capture_progress(void);
esp_err_t dsp_ft8_capture_finish(uint32_t timeout_ms);

/* Time-base repair for the FT8/WSPR capture feed - see time_base_check() in
 * dsp.c. Audio that never arrived over USB is filled with silence so the
 * capture window stays on the wall clock. ON by default; the switch exists for
 * an A/B. The counters are for diagnostics (/api/status, the arm line). */
void     dsp_gapfill_set_enabled(bool on);
bool     dsp_gapfill_enabled(void);
uint32_t dsp_gapfill_total_samples(void);   /* 12 kHz samples filled since boot */
uint32_t dsp_gapfill_events(void);
/* Dev-only: drop `ms` of audio every `every_s` seconds before the pre-ring,
 * to exercise the repair. every_s = 0 stops it. */
void     dsp_sim_audio_drop(uint32_t ms, uint32_t every_s);

// ---- RX audio out: forward raw I/Q to the RX demodulator -------------------
// The RX demodulator needs EVERY I/Q sample in real time. fft_task is a
// snapshot consumer (~15 windows/s, lets the rest overflow) so it is NOT a
// usable audio source. Instead audio.c's real-time producer (process_rx) calls
// dsp_rxaudio_forward() for every decoded chunk into an internal-RAM byte ring
// (see dsp.c - internal, not PSRAM, deliberately: PSRAM would contend with
// process_rx's own PSRAM writes and halve the UAC drain rate);
// rx_audio_task drains it with dsp_rxaudio_read(). Zero cost when forwarding is off.
// Allocate the ring now (idempotent) - call as early as possible, before
// WiFi/BLE/spots fragment internal RAM. See dsp.c for why: a lazy first-use
// allocation deep into a session can permanently fail and never recover.
void   dsp_rxaudio_ring_preinit(void);
void   dsp_rxaudio_forward_enable(bool en);                       // consumer enables/disables
void   dsp_rxaudio_forward(const int16_t *pairs, size_t n_pairs); // producer (audio.c); no-op if off
// Read up to n_pairs interleaved int16 stereo pairs into dst (dst holds
// n_pairs*2 int16). Returns pairs actually read (0 on timeout).
size_t dsp_rxaudio_read(int16_t *dst, size_t n_pairs, uint32_t timeout_ms);
// Pairs dropped on a full ring and the lowest free space seen, since the last
// call (the call resets both). For rx_audio's 10 s diag line.
void   dsp_rxaudio_fwd_stats(uint32_t *drop_pairs, uint32_t *free_min_bytes);
// Pairs the producer OFFERED to the ring (sent + dropped), monotonic, wraps.
// The radio's rate - unlike pairs read, which a full ring makes the consumer's.
uint32_t dsp_rxaudio_offered_pairs(void);
// Pairs waiting in the ring now.
uint32_t dsp_rxaudio_backlog_pairs(void);

// ---- Zoom-FFT (v0.16.0): real frequency-resolution increase at zoom > x1 ---
// The fft_task mixes the pan-center down to DC, low-pass filters, decimates
// by a power-of-two factor D in {1,2,4,8,16} (chosen as the largest such D
// <= the requested zoom, so D divides DSP_FFT_SIZE evenly), accumulates
// DSP_FFT_SIZE decimated complex samples and runs a second 1024-pt FFT.
// The display then applies any *residual* zoom (zoom / D, in [1,2)) on top
// of this already-higher-resolution spectrum using the existing
// magnification math with center_bin = 0.
//
// if_bin_shift: ui_get_if_bin_shift(DSP_FFT_SIZE), passed in by the caller
// (ui.c) to avoid a dsp<->ui include cycle.
void dsp_set_zoom(float zoom_factor, int pan_offset_bins, int if_bin_shift);

// Returns the currently active decimation factor D (1, 2, 4, 8, or 16).
// D == 1 means zoom-FFT is inactive; the display should use the normal
// dsp_get_spectrum() output with the existing zoom/pan math.
int dsp_get_zoom_decim(void);
// Zoom spectra produced since boot - cpu_stats turns it into a rate.
uint32_t dsp_zoom_frames(void);
// zoom_process() calls since boot: 0 in a window = the zoom path is not fed.
uint32_t dsp_zoom_calls(void);

// Residual zoom to apply on top of the zoom-FFT spectrum (zoom_factor / D).
float dsp_get_zoom_residual(void);

// Latest zoom-FFT spectrum (DSP_FFT_SIZE dB values, same layout as
// dsp_get_spectrum: index 0 = DC = pan center, non-fftshifted), or NULL if
// zoom-FFT is inactive (D==1) or no frame yet (accumulation still filling
// after a zoom/pan change). Lock-free double-buffered: the returned pointer
// stays valid and unmodified until the next call to this function from the
// same caller (fft_task never writes to a buffer once it's been handed out).
const float *dsp_get_zoom_spectrum(void);

/* The newest `n` samples of the continuous 12 kHz FT8 audio (the pre-ring).
 * false while there is no such audio. Any task; the FT8 waterfall uses it. */
bool dsp_ft8_audio_tail(float *dst, int n);
