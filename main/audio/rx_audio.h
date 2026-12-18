#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// RX audio out: demodulate the tuned signal from the QMX I/Q stream and play
// it on the Tab5's built-in speaker / headphone jack, so an operator can
// listen without external audio gear - "hear what the panadapter is showing."
//
// Supersedes the CW-only cw_audio.c prototype (see memory
// project_rx_audio_track.md, Track A). Two things changed on top of that
// prototype's proven pieces (the I2S preopen-before-USB-host ordering, the
// internal-RAM forward ring in dsp.c):
//
//   1. Mode-aware filtering (CW/CW-R narrow-band around the CW offset,
//      USB/LSB a voice-width passband) instead of CW only.
//   2. The consumer task is now STRUCTURALLY unable to preempt fft_task: it
//      runs at a priority BELOW fft_task's (RX_AUDIO_TASK_PRIORITY <
//      DSP_FFT_TASK_PRIORITY in dsp.h), so FreeRTOS's preemptive scheduler
//      cannot hand it the CPU while fft_task is ready - regardless of wake
//      cadence. On top of that, the task is fully BLOCKED (no wakeups at
//      all) whenever RX audio is disabled, which is the default. The
//      original cw_audio_task's bug was priority 6 (ABOVE fft_task's 4)
//      waking every 120 ms even when idle - see cw_audio.c's git history
//      and CLAUDE.md's "CW audio (shelved)" section for the post-mortem.
//
// Gated to CW/CW-R/USB/LSB; any other mode (DiGi, AM, TUNE, unknown) is
// treated as unsupported and the path stays idle.

// One-time bring-up: open the ES8388 codec (48 kHz, 16-bit stereo) via the
// BSP and spawn rx_audio_task. Reads persisted enable/volume from settings.
// Safe to call once from app_main after settings_init().
void rx_audio_init(void);

// Open the ES8388/I2S output path early - call this BEFORE bsp_usb_host_start()
// so I2S can claim its DMA-capable RAM before the USB UAC stream consumes the
// pool. No-op (and no I2S/DMA claimed) unless RX audio is persisted-enabled.
void rx_audio_preopen(void);

// Enable / disable RX audio output (persisted to NVS). Enabling wakes the
// consumer task if it was blocked; disabling lets it go back to sleep on its
// next iteration.
void rx_audio_set_enabled(bool en);
bool rx_audio_is_enabled(void);

/* ⭐ Instant speaker mute, RAM only. NOT rx_audio_set_enabled(): that one
 * cannot be turned on mid-session (the codec is opened at boot or not at all),
 * which is the "restart required" Samuel W7STF ran into. This gates the
 * codec's output volume instead, so it takes effect at once and comes back at
 * once. Deliberately not persisted - a mute surviving a reboot looks exactly
 * like a broken speaker. */
void rx_audio_set_muted(bool mute);
bool rx_audio_is_muted(void);

/* ⛔ TRUE WHEN THE SWITCH IS ON AND IS DOING NOTHING.
 *
 * The ES8388/I2S codec is opened once at boot, and only when the saved enable
 * flag was already set - it has to claim its DMA RAM before the USB host takes
 * that pool, so it cannot be opened later in the session. Turning RX audio on
 * afterwards therefore sets the flag, logs "restart required", and produces no
 * sound at all until the next boot.
 *
 * Samuel W7STF, 2026-10-02: booted with audio off, used the radio for 15
 * minutes, turned audio on and heard nothing - "I had to reboot the Tab5 and
 * QMX/+ for audio to work. This is not the way it's supposed to be switched
 * on/off, is it?" The behaviour was right and the UI was silent about it,
 * which is the part that was wrong. Ask this after enabling and say so. */
bool rx_audio_restart_pending(void);

// ---- Web audio (Sam W7STF, 2026-07-15) -------------------------------------
// The browser listens to the SAME demodulated audio the speaker gets, taken
// after the mode filter, the AGC, the squelch and the limiter and decimated to
// mono 12 kHz. Not persisted: a listener who closes the page must not leave the
// chain running for ever, so the WS session's end clears it.
//
// ⭐ IT DOES NOT NEED THE CODEC. rx_audio_set_enabled() is the SPEAKER; this is
// independent of it and of rx_audio_restart_pending(), because the use case is
// a Tab5 sitting silent in another room. The chain runs for either consumer.
// True when EITHER the speaker or a browser is listening. This, not
// rx_audio_is_enabled(), is what the background spot feeds gate on (through
// rx_audio_holds_off_feeds() below): their transfers pause the WebSocket that
// carries the browser's audio.
// ⛔ Enabling web audio MUTES the speaker - the operator's call, 2026-10-15:
// "we do not need audio both places at once".
bool     rx_audio_any_listener(void);

/* Whether RX audio holds off the network/storage feeds (SelfSpotter's MQTT
 * session, the PSK Reporter "who hears me" query, the SD diag-log drain, the
 * file browser's speaker pause for SD access). Every hold-off site asks THIS,
 * never rx_audio_any_listener() directly: that one still drives the audio path
 * itself and must keep meaning "somebody is listening".
 *
 * RX_AUDIO_HOLDS_OFF_FEEDS = 1 (default): on the Tab5, internal RAM and core 0
 * cannot serve RX audio and those feeds at the same time, so the feeds stop
 * while anyone listens. A build for a host with spare RAM and CPU can define it
 * to 0; the feeds then run alongside audio and this always returns false. */
#ifndef RX_AUDIO_HOLDS_OFF_FEEDS
#define RX_AUDIO_HOLDS_OFF_FEEDS 1
#endif
bool     rx_audio_holds_off_feeds(void);
void     rx_audio_web_set_enabled(bool en);
bool     rx_audio_web_is_enabled(void);
// True while the panoramic (binaural) CW split is producing two different ears.
bool     rx_audio_web_stereo(void);
// Drain up to `max` samples at RX_AUDIO_WEB_RATE_HZ into dst; returns how many.
// stereo=false: one averaged sample per instant. stereo=true: interleaved
// LEFT-ear, RIGHT-ear pairs (as the Tab5's own jack plays them), so the count
// is even and covers count/2 instants.
int      rx_audio_web_read(int16_t *dst, int max, bool stereo);
// Samples the producer overwrote because the reader fell behind - the one
// number that says whether a break-up was the link or the device.
uint32_t rx_audio_web_dropped(void);
#define RX_AUDIO_WEB_RATE_HZ 12000

// Output volume, 0..100 (persisted to NVS).
/* ---- lending the speaker ------------------------------------------------
 *
 * The web-radio player writes through these rather than opening a codec of its
 * own: the codec is opened once at boot, before USB host takes the DMA RAM, so
 * there is only ever one output channel and it is this file's. While claimed,
 * this file stops writing to the speaker; everything else in the chain keeps
 * running. The caller must deliver stereo 16-bit at DSP_SAMPLE_RATE_HZ.
 *
 * claim(false) hands it straight back; it is safe to call either way twice.
 * Returns false only when the codec was never opened at all. */
bool rx_audio_aux_claim(bool on);
bool rx_audio_aux_active(void);
int  rx_audio_aux_write(const int16_t *pcm, int frames);

void rx_audio_set_volume(uint8_t vol_0_100);
uint8_t rx_audio_get_volume(void);

// ---- Live tuning (RAM only, NOT persisted - dev/field iteration without a
// rebuild+reflash+QMX-power-cycle, see main/net/webserver.c's "rxaudio"
// /api/cmd action). Each setter takes effect on the very next sample; no
// restart, no re-enable needed. -1 in any field of rx_audio_get_tuning()'s
// struct never happens - it is always fully populated, this is just the
// read side of the same five values.
typedef struct {
    float out_clamp;     // hard clip before int16 cast (headroom), >0
    float agc_target;    // AGC target envelope level, >0
    float agc_attack;    // per-sample AGC attack coefficient, 0..1
    float agc_release;   // per-sample AGC release coefficient, 0..1
    float agc_gain_max;  // AGC gain ceiling, >0
} rx_audio_tuning_t;

void rx_audio_set_out_clamp(float v);
void rx_audio_set_agc_target(float v);
void rx_audio_set_agc_attack(float v);
void rx_audio_set_agc_release(float v);
void rx_audio_set_agc_gain_max(float v);
void rx_audio_get_tuning(rx_audio_tuning_t *out);

// Operator-facing units (ms) for agc_attack/agc_release above - converts via
// tau ~= 1/(alpha*fs_dec) and calls through to the coefficient setters.
void rx_audio_set_agc_attack_ms(uint8_t ms);    // 1..50   (default 3)
void rx_audio_set_agc_release_ms(uint16_t ms);  // 10..500 (default 150)
/* AGC bypass. With it set, the envelope is still tracked (the squelch needs
 * it) but the gain is pinned at the ceiling set by rx_audio_set_agc_gain_max()
 * - so the AGC Ceiling control becomes a manual gain. See the branch in the
 * sample loop for why a "very slow AGC" is not the same thing. */
void rx_audio_set_agc_off(bool off);

// ---- Panoramic CW (2026-09-20) ---------------------------------------------
// Splits the CW filter's own selected width in half AT THE TUNED PITCH and
// pans each half hard L/R - two different stations sitting on opposite
// sides of the dial separate spatially (one leans left, one leans right)
// instead of both landing in one mono note. This is frequency-based stereo
// SEPARATION OF MULTIPLE SIGNALS, not a weak-signal aid applied to one -
// see rx_audio.c for the "pre-shift + real lowpass + remix" implementation
// and why an earlier detuned-tone attempt was the wrong technique for this.
// CW/CW-R only; any other mode is plain mono regardless of this setting.
// ⭐ PERSISTED since 2026-11-02. This said "RAM-only, not persisted - same
// class of live tuning as the AGC params above", and that was wrong about its
// own class: the three pan sliders that SHAPE the split were already stored,
// so the only part of the feature that died on a power cycle was the switch
// that turns it on. The operator's call - a user should not have to remember
// to re-enable it, and a caveat in the guide was documenting a defect.
// Takes effect on the next retune (same loop that already tracks
// mode/center-frequency changes).
/* Re-read the stored gain/pan settings and apply them to the live DSP. Called
 * by rx_audio_init(), and by config import - which otherwise writes settings
 * the audio path never hears until the next reboot. */
void rx_audio_apply_settings(void);

/* ---- CW peak filter (A4 step 3, Sam W7STF) --------------------------------
 *
 * A narrow audio peak ON the CW pitch, after the mode filter and BEFORE the
 * AGC, so the AGC rides the wanted tone instead of the hiss either side of
 * it. Width in Hz at -3 dB: 0 = off, else about 80..400.
 *
 * ⛔ IT IS NOT A SECOND IF FILTER AND MUST NOT BE SOLD AS ONE. The radio's
 * own CW filter decides what reaches this chain; this shapes what is left,
 * in the audio, where it costs two biquads and can be switched per ear
 * instantly. A 100 Hz audio peak behind a 300 Hz IF filter does not give
 * 100 Hz of IF selectivity - a strong signal 150 Hz away still drives the
 * AGC in the radio. What it does give is the thing operators ask for: the
 * wanted note pulled forward out of the band noise.
 *
 * Two cascaded identical biquads, not one: a single section wide enough not
 * to ring has skirts too shallow to hear as a filter. The per-section Q is
 * derived so the PAIR lands on the requested width - see cw_peak_rebuild().
 *
 * CW/CW-R only. Persisted, because it is a listening preference rather than
 * a bench knob. */
/* ⭐ SUSPEND THE WHOLE CHAIN, RAM ONLY (T19 server mode).
 *
 * ⛔ NOT rx_audio_set_enabled(false): that one is PERSISTED, and a stored
 * "off" means the codec is not opened at the next boot, which cannot be
 * undone without another restart. This is a session-only gate - the task
 * sleeps on the same indefinite block it already uses when nobody is
 * listening, and resuming wakes it with the same notification.
 *
 * ⛔ A WEB LISTENER OVERRIDES IT. The chain runs for `s_web_en` whatever this
 * says, because audio in the browser is exactly the thing server mode exists
 * to serve: "ONLY what the web needs" (operator, 2026-10-23). What it stops
 * is the demodulator running for a speaker nobody is in the room to hear -
 * measured at 17-20 %% of core 1.
 *
 * Muting is not a substitute: a muted chain still filters, demodulates, runs
 * the AGC and writes the codec. It costs the same and produces silence. */
void     rx_audio_suspend(bool on);

/* The SelfSpotter is open: suspend the speaker chain (if it was on) and let the
 * spot feeds run; false restores it. Session only. A web listener still holds
 * the feeds off. */
void     rx_audio_map_claim(bool on);
bool     rx_audio_is_suspended(void);
/* Wake the task out of its idle block - a consumer that is not the speaker
 * or the browser (rtty_rx) has just turned on. */
void     rx_audio_wake(void);

void     rx_audio_set_cw_peak_hz(uint16_t bw_hz);
uint16_t rx_audio_get_cw_peak_hz(void);

void rx_audio_set_binaural_enabled(bool en);
bool rx_audio_get_binaural_enabled(void);

// Cross-feed fraction, 0.0 (hard L/R split) .. 0.5 (fully centered/mono) -
// widens the effective stereo blend zone so a station near the tuned pitch
// doesn't snap entirely to one ear. Live, RAM-only. Default 0.15 (0.35 was
// tried first and confirmed on the air as too much - collapsed the image).
// A post-mix trick - see rx_audio_set_pan_overlap() for the structural
// control that does not trade away separation to get it.
void rx_audio_set_pan_blend(float v);
float rx_audio_get_pan_blend(void);

// How much the two half-band filters THEMSELVES overlap in the middle of
// the passband, 0.0 (original hard split) .. 1.0 (each half nearly as wide
// as the whole original filter). This is the structural fix for "fixing the
// middle weakens the sides" - pan_blend above can only redistribute energy
// the filters already put entirely on one side; overlap changes how much
// energy near the crossover the filters hand to BOTH sides to begin with,
// so a station well off-center keeps full separation while a centered one
// gets real presence in both ears. Live, RAM-only, takes effect on the next
// filter rebuild (automatic, same loop pass). Default 0.3.
void rx_audio_set_pan_overlap(float v);
float rx_audio_get_pan_overlap(void);

// Mid/side stereo width, 1.0 = unchanged, up to 3.0 = strongly widened,
// down to 0.0 = mono. Exaggerates the L-R difference AFTER overlap/blend
// have shaped where energy goes - this is "how far apart do the two ears
// end up", not "where does a station near the crossover go". Live,
// RAM-only, plain per-sample multiply (no filter rebuild). Default 1.8.
void rx_audio_set_pan_width(float v);
float rx_audio_get_pan_width(void);

// Output samples clamped at out_clamp since the last call - an objective
// answer to "how much is it actually clipping", not a guess by ear. Reading
// it resets the count, so each call reports the rate since the previous one.
uint32_t rx_audio_take_clip_count(void);

// Real timing/starvation data, added 2026-09-04 after several rounds of
// theorizing about the DSP cost and the forward ring's health with no way to
// actually check either. frame_us_avg/max cover ONLY the NCO+FIR+AGC math
// (not the I2S write) - compare against ~21333 us
// (DSP_FFT_SIZE/DSP_SAMPLE_RATE_HZ) to see whether the math itself is keeping
// up. read_us_avg/max is how long dsp_rxaudio_read() itself took to return
// (its own internal 60 ms timeout, separate from frame timing); write_us is
// the blocking esp_codec_dev_write() call. read_timeouts is how many times
// the read came back with zero pairs (forward ring starved). A fix to the
// math alone (frame_us) that leaves read_us or write_us as the real cost
// will show no audible improvement, which is exactly what happened once
// already - check all three, not just frame_us. All fields are
// since-the-last-call rates, same convention as the clip count.
typedef struct {
    uint32_t frame_us_avg;
    uint32_t frame_us_max;
    uint32_t frame_count;
    uint32_t read_timeouts;
    uint32_t read_us_avg;
    uint32_t read_us_max;
    uint32_t write_us_avg;
    uint32_t write_us_max;
    /* ⭐ THE PITCH, AND IT WAS OBSERVABLE NOWHERE UNTIL 2026-10-17 (T21).
     * Sam W7STF reports the WWV 1-second tone changing pitch over time on the
     * Tab5 itself. Pitch is set by exactly one number - s_up_inc, the phase
     * advance per output sample - and it appeared in no log line, no API
     * field and no header, so the symptom could only ever be argued about.
     *
     * Reported as PARTS PER MILLION from nominal (1/D), because that is the
     * quantity the ear hears: 1000 ppm is a tenth of a percent, about 1.7
     * cents, and a steady tone that wanders by tens of ppm is inaudible while
     * one that wanders by hundreds is not. Nominal reads 0.
     *
     * NOT since-the-last-call like the fields above - these three are an
     * instantaneous reading plus a running total: */
    int32_t  resample_ppm;      /* s_up_inc vs nominal, ppm. 0 = no correction */
    int32_t  resample_ppm_min;  /* lowest and highest seen since the last call, */
    int32_t  resample_ppm_max;  /* so a wander between two samples cannot hide */
    uint32_t resample_railed;   /* times the +/-2% clamp was hit, cumulative */
    uint32_t rate_win_refused;  /* T80: rate windows thrown out as starvation, cumulative */
    uint32_t rate_relocked;     /* T80: forced re-seeds of the rate target, cumulative */
} rx_audio_diag_t;

void rx_audio_take_diag(rx_audio_diag_t *out);

/* ⛔ THE AM AUDIO BANDWIDTH, AND IT IS THIS FILE'S TO STATE.
 *
 * AM is demodulated on the Tab5 from the raw I/Q (the QMX's own AM filter,
 * fixed at 3.2 kHz, is in the radio's AUDIO and not in the I/Q - CAT manual
 * Q9: "the raw I & Q samples from the ADC are streamed directly to the USB
 * Sound card"). So the passband an operator is actually listening through is
 * set HERE, by the decimation in rx_audio.c, and not by the radio.
 *
 * 4800 Hz, measured in test/am_demod_harness.c. AM runs at its own decimation
 * factor (RX_DECIM_D_AM = 4, a 12 kHz internal rate and a 5400 Hz stage-1
 * cutoff), and against that chain the skirt is -0.42 dB at 4500, -1.33 at
 * 4800, -6.05 at 5400 and -17.04 at 6000.
 *
 * ⛔ BUT THE DEFAULT IS 3000, NOT THE CHAIN'S 4800, AND THE REASON IS THE
 * BAND AND NOT THE DSP. Shortwave broadcast channels are spaced 5 kHz, so the
 * NEIGHBOURING station's carrier sits 5 kHz from the one being listened to. A
 * +/-4800 filter puts its edge essentially on that neighbour and would hand
 * the operator the adjacent channel along with 4.5 kHz of fidelity - a bad
 * trade on a crowded band, and the reason every receiver with an AM mode
 * offers a CHOICE of width rather than its widest.
 *
 * 3000 (6 kHz RF) is the classic "wide" communications AM filter: it leaves
 * 2 kHz of margin to the adjacent carrier and still carries far more audio
 * than the 1600 that started this. The operator, on air 2026-10-15 on a very
 * strong Chinese broadcaster at 7.410 MHz: "listening now 3.2 kHz but wf
 * indicates signal is approx 5 kHz".
 *
 * ⚠ A strong signal LOOKS wider on a waterfall than it is - the visible
 * width is a function of the display's dynamic range - so that 5 kHz is not a
 * measurement of the transmitted bandwidth. The 5 kHz channel SPACING is the
 * solid argument, not the trace width.
 *
 * ▶ The chain is now capable of 4800 (measured -1.33 dB there, -0.42 dB at a
 * broadcaster's 4500), so a selectable AM width is a small addition on top of
 * this - it needs a setting, a drawer row and a web control, not more DSP.
 *
 * ⚠ IT WAS 2400 FOR ONE COMMIT, when AM shared CW's D=8 (that chain is
 * -3.06 dB at 2400 and -6.00 at 2700). That was half a broadcast station, and
 * the operator heard it as "like you had your ear in a cup".
 *
 * ⚠ ui.c's compute_passband_edges_hz() DRAWS this, so it is exported rather
 * than duplicated: the tint and the filter must be the same number or the
 * display describes a passband nobody is listening through. It was a literal
 * in both files for one commit and that is exactly how they drift.
 *
 * ✅ This now covers what a broadcast station actually transmits. The two
 * earlier values are the history worth keeping: +/-1600 (reading the radio's
 * reported filter as a width) and +/-2400 (the chain's limit while AM shared
 * CW's decimation). */
#define RX_AUDIO_AM_HALF_BW_HZ  3000

/* ⛔ THE DECIMATION FACTORS LIVE HERE, NOT ONLY IN rx_audio.c, because
 * test/am_demod_harness.c is the instrument that decides what they may be
 * and it used to keep its OWN copies, with a comment claiming they matched.
 * On 2026-10-15 AM moved from 4 to 2 and the harness went on measuring 4 -
 * still passing, still printing the old ceiling. A test that cannot see the
 * constant it is testing is not a test. One definition, both readers.
 *
 * NARROW is CW, CW-R, USB and LSB; AM runs at its own factor. Why they
 * differ, and why CW must keep 8, is in rx_audio.c beside decim_for_mode(). */
#define RX_AUDIO_DECIM_D_NARROW 8
#define RX_AUDIO_DECIM_D_AM     4
/* ⛔ D=2 IS PAID FOR BY WIDTH, NOT BY MODE. Measured on the bench,
 * 2026-10-15, AM on 7.0393 MHz with the panadapter and waterfall up, the
 * same screen and frequency on both builds:
 *
 *                 idle0      idle1
 *     D=4         ~18.4%     ~24.6%
 *     D=2         ~17.3%     0.0-0.5%   <- core 1 pinned
 *
 * The audio stayed clean at D=2 (LATE 2/455, clips=0), so it WORKS - and
 * core 1 had nothing left for anything else to want. Running every AM
 * listener at D=2 to give two of the eight widths their bandwidth was the
 * wrong trade, and the first build of this change did exactly that.
 *
 * So: D=4 up to the width D=4 can actually carry, D=2 above it. The
 * threshold is not a round number, it is the old measured ceiling -
 * the D=4 skirt is -1.33 dB at 4800 Hz and -2.40 dB at 5000. */
#define RX_AUDIO_DECIM_D_AM_WIDE    2
#define RX_AUDIO_AM_D4_MAX_HALF_BW_HZ 4800

/* What the chain can carry if a selectable width is ever added - measured, not
 * assumed (test/am_demod_harness.c). Here so the ceiling and the default are
 * not the same number by accident again.
 *
 * ⛔ 4800 IS A MEASUREMENT, NOT A BAND-PLAN NUMBER. On 2026-10-15 I raised
 * it to 5000 so the list could reach 10.0 kHz, the legal maximum for amateur
 * AM below 29 MHz, and wrote in this comment that 4800 had only ever been
 * about broadcast channel spacing. The harness said otherwise. The D=4
 * stage-1 decimator skirt:
 *
 *     4500 Hz  -0.42 dB
 *     4800 Hz  -1.33 dB   <- here
 *     5000 Hz  -2.40 dB
 *     5200 Hz  -3.94 dB
 *     5400 Hz  -6.05 dB
 *
 * Nyquist at D=4 is 6000 Hz and the arithmetic says ±5000 "fits" with 1 kHz
 * to spare. The FILTER does not: at 5000 the top of the passband is the
 * decimator's own skirt, 2.4 dB down, which is the exact failure this
 * harness's header warns about - it does not fail, it quietly rolls off and
 * nobody knows where. That paragraph stands: at D=4 the ceiling WAS 4800.
 *
 * ✅ 2026-10-15, LATER THE SAME DAY: AM MOVED TO D=2 AND THIS IS NOW
 * 10000. Measured first, in the same harness, before any constant was
 * touched - the stage-1 skirt at D=2:
 *
 *      5000 Hz  +0.01 dB      <- 10.0 kHz RF, the HF legal maximum
 *     10000 Hz  -0.62 dB      <- 20.0 kHz RF, here
 *     10500 Hz  -3.07 dB      <- and this is why it stops at 10000
 *     12000 Hz  (Nyquist)
 *
 * ⛔ THE REASON IS SHORTWAVE BROADCAST, NOT A WIDER HAM ALLOWANCE.
 * The 29.7 MHz argument the previous paragraph made is still correct and
 * still irrelevant: a broadcaster runs ±5 kHz of audio on a 9 or 10 kHz
 * channel, which is a 20 kHz RF signal in the middle of the HF bands this
 * radio already receives. Operator, 2026-10-15: "AM BW on tab5/Web: where
 * is 20 kHz for BC?". Dropping it on HF-only grounds was my error - SWL
 * is an HF use.
 *
 * ⚠ D=2 HALVES THE DECIMATION, so stage 2 runs on twice the samples.
 * The buffers are safe (they are all DSP_FFT_SIZE, the FULL rate, so a
 * smaller D only uses MORE of an allocation that was always big enough -
 * checked, not assumed), but the CPU cost is real and is paid only while
 * AM is the mode. CW and SSB stay at D=8. */
/* ⛔ 4800, NOT 10000 - THE WIDTHS THAT NEEDED D=2 ARE GONE. 10.0 and
 * 20.0 kHz were added 2026-10-15 and withdrawn 2026-10-17, because D=2 does
 * not play cleanly on this hardware. MEASURED on bench dev, AM 7.078 MHz,
 * panadapter + waterfall, speaker off:
 *
 *                              idle1    frame avg   worst frame
 *     6.0 kHz  (D=4)           18.4%      7.3 ms          -
 *     10.0 kHz (D=2)            0.0%     21.9 ms        65 ms
 *     10.0 kHz (D=2) + listener 0.0%     22.2 ms        80 ms
 *     6.0 kHz  (D=4) + listener 13-18%   10.9 ms        56 ms
 *
 * Core 1 is pinned at D=2 with NOBODY listening - the browser is not the
 * cost, the width is - and a web listener logged one re-prime in 95 s at
 * 10 kHz against none in 100 s at 6 kHz. That re-prime is the hiccup Samuel
 * W7STF reported, and the operator's rule is that a width which does not play
 * cleanly should not be offered: "it is a ham radio after all".
 *
 * 9.6 kHz is the ceiling D=4 was measured to carry (-1.33 dB at 4800 Hz), so
 * the list stops there. It is 400 Hz short of the 10.0 kHz amateur AM legal
 * maximum and that difference is inaudible. */
#define RX_AUDIO_AM_HALF_BW_MAX_HZ  4800

/* The AM half-bandwidth actually in force. Settable, because the figure above
 * is a default and the right choice depends on the band: on a crowded evening
 * the neighbour 5 kHz away matters more than fidelity, and on a clear channel
 * the opposite. Clamped to RX_AUDIO_AM_HALF_BW_MAX_HZ, which is what the chain
 * was measured to carry.
 *
 * ⚠ ui.c's compute_passband_edges_hz() must draw THIS, not the default -
 * a tint that describes a filter nobody is listening through is the mistake
 * that shipped in 7fcd1b1f. */
void rx_audio_set_am_half_bw_hz(int hz);
int  rx_audio_get_am_half_bw_hz(void);

#ifdef __cplusplus
}
#endif

/* ---- Recorder (2026-09-06, chirp characterisation) ----------------------
 *
 * Keeps the exact samples handed to the codec so the artefact can be LOOKED AT
 * rather than inferred from counters. One-shot: records `seconds` and stops, so
 * the window is contiguous and cannot be overwritten mid-download.
 *
 * Buffer is PSRAM (mono, DSP_SAMPLE_RATE_HZ): ~96 KB per second. */
bool     rx_audio_cap_start(int seconds);   /* false = out of PSRAM */
void     rx_audio_cap_stop(void);
/* Samples captured, capacity, and whether it is still running. */
void     rx_audio_cap_status(uint32_t *n, uint32_t *cap, bool *running);
/* The captured samples (mono int16) - valid while not running. */
const int16_t *rx_audio_cap_data(uint32_t *n);
/* Sample index of every gap in the window, so an artefact in the waveform can
   be matched to one - or shown NOT to coincide, which is just as informative. */
const uint32_t *rx_audio_cap_gaps(uint32_t *n);
