#pragma once
#include "ui_mode.h"

#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>
#include "util/pan_view.h"

/* The operator watermark ("Stef OZ1LAV", g_watermark_img in watermark_img.c):
 * a 25 x 178 px vertical image, 4 px from the right edge, bottom 75 px above
 * the screen bottom - so x 1251..1275, y 467..644. Text that scrolls on this
 * screen must end UI_WATERMARK_GAP px left of UI_WATERMARK_X (operator,
 * 2026-11-12: both CW decode surfaces ran through it). The CW grids are
 * static-asserted against these; if the image changes, change them here. */
#define UI_WATERMARK_W       25
#define UI_WATERMARK_MARGIN  4
#define UI_WATERMARK_X       (1280 - UI_WATERMARK_MARGIN - UI_WATERMARK_W)
#define UI_WATERMARK_GAP     8

/* Thickness and length of the CLOSED-state edge grips - the three on the main
 * screen (left, bottom, right) and the spot map's own copy. 4 px was drawn for
 * a fingertip, which does not need to SEE the line to hit the 30 px gesture
 * strip behind it. A mouse pointer does: the operator aims at the line itself.
 * Doubled to 8 px on 2026-11-16 at his ask, after driving the Tab5 UI with a
 * mouse. The grips stay non-clickable and the gesture zones are unchanged,
 * so this costs a finger nothing.
 * ⛔ Every closed-state grip must use these - spot_map_view.c's copy was
 * written "byte-for-byte" from ui.c's and would otherwise drift again. */
#define UI_EDGE_GRIP_PX       8
#define UI_EDGE_GRIP_LEN_PX 120

void ui_init(lv_display_t *disp);

// Create the LVGL pointer (mouse) input device + on-screen cursor. Call once,
// after ui_init(). Reads USB HID mouse state (usb_hid_mouse.c); the cursor is
// hidden until a mouse is actually present. Safe to call even with no mouse.
void ui_mouse_init(void);

/* Where the mouse pointer is, in SCREEN coordinates, or false when no mouse is
 * present. For hover readouts - a touchscreen has no hover, so anything built
 * on this must be an extra rather than the only way to learn something. */
bool ui_mouse_pointer(lv_point_t *out);

/* Whether the firmware draws the mouse pointer into the framebuffer. Default
 * true, so the Tab5 is unchanged. Set false when something outside the
 * framebuffer draws the pointer instead - a host that scales this 1280x720
 * image to a window of another size, where the thin two-colour arrow does not
 * survive the resampling but a native-resolution one does.
 *
 * It hides the POINTER IMAGE ONLY. The mouse keeps working in full:
 * hid_cursor_present() stays true, ui_mouse_pointer() keeps reporting the
 * position, the wheel, the edge-grip hover and the hot test all keep running. */
void ui_set_pointer_drawn(bool on);
bool ui_get_pointer_drawn(void);

/* True while the pointer is over something CLICKABLE - the green pointer state.
 * Valid even when ui_set_pointer_drawn(false) has turned the image off, which
 * is exactly when an outside drawer needs it to colour its own pointer. */
bool ui_pointer_is_hot(void);

// Restore the UI mode (Panadapter/FT8) persisted at the last toggle.
// Call after ft8_screen_init()/ft8_status_init()/ft8_tx_init()/ft8_qso_init()
// and audio/cat init have completed.
/* Split in two - see the comment above ui_apply_saved_mode_view() in ui.c.
 * The view goes up before the backlight; the engines start later, when audio,
 * dsp and cat exist. */
void ui_apply_saved_mode_view(void);
void ui_apply_saved_mode_start(void);

// Phase 4/5 hooks (stubs for now)
void ui_update_frequency(uint32_t freq_hz);
void ui_update_smeter(int s_units);
/* T120 - the strongest S-unit reading of the last few seconds, for the
 * manual log window's received report. false when nothing was measured in
 * that time, which is NOT the same as a weak signal: the caller falls back
 * to its own default rather than offering S0. See ui.c for the hold policy
 * and for the one thing about it that has not been measured. */
bool ui_smeter_recent_peak(int *out_units);
void ui_update_mode(const char *mode);   // Phase 5.10: e.g. "USB", "CW"
void ui_update_band(const char *band);   // Phase 5.10: e.g. "20m", "40m"
void ui_refresh_band_label(uint32_t freq_hz);  // cheap, call every FA poll
void ui_refresh_freq_label(uint32_t freq_hz);  // cheap, call every FA poll - re-asserts a dropped label write
void ui_refresh_bandplan_strip(uint32_t freq_hz);  // cheap, call every FA poll - same rationale
void ui_push_spectrum(const float *bins, int n_bins);   // Phase 4
void ui_push_waterfall_row(const uint8_t *rgb565_row);  // Phase 5

// Brief centered auto-hiding toast (1.5 s). Runs on the LVGL task — call only
// from the LVGL/UI thread. Used for "Work in progress…." on shelved controls.
void ui_toast(const char *msg);
/* Same toast, with a readable dwell for anything the operator must act on. */
void ui_toast_ms(const char *msg, uint32_t ms);
/* The same, for what must not be missed: opaque, red-framed, closed by any
 * press anywhere (the press still reaches what is under it). Any task. */
void ui_toast_alert_ms(const char *msg, uint32_t ms);

/* A notice the operator must dismiss with OK. Use this - not a toast - for
 * anything they have to ACT on: a toast leaves on its own whether or not it
 * was read. Wraps, so the text may be as long as it needs to be. */
void ui_notice(const char *title, const char *msg);
// The QMX was found receiving on VFO B or Split and has been switched to VFO A
// (the panadapter reads and writes VFO A only). Tells the operator, because we
// changed their radio. Safe off the LVGL thread.
void ui_set_vfo_switched_notice(const char *was);

// Phase 5.4: runtime-set spectrum display range (autoscale)
void ui_set_db_range(float db_min, float db_max);
// The QMX's achievable CW filter centres: 500-950 Hz in 25 Hz steps, the union of
// every centre across all its passbands (operation manual, "The complete list of 54
// filters now available in QMX"). Shared because cat.c range-checks the value it
// reads back from the radio and used to reject anything outside 600-800 - the same
// wrong assumption the slider had, which would have discarded a radio genuinely set
// to 550.
#define CW_CENTER_MIN_HZ  500
#define CW_CENTER_MAX_HZ  950
#define CW_CENTER_STEP_HZ 25

void ui_set_cw_pitch_hz(uint16_t hz);  // CW sidetone offset, persisted to NVS
// Adopt the radio's OWN CW centre without writing back to it. The boot-time push of
// our stored value is dead on arrival - measured: sent at 4.5 s, the radio is not
// reachable until ~17 s - so the radio's value is the one that must win, and this is
// how it gets in. Roy KI0ER asked for exactly this.
void ui_seed_cw_pitch_hz(uint16_t hz);
void ui_set_cw_cal_hz(int16_t hz);     // CW LO trim (Hz), +/-100, persisted to NVS
float    ui_get_zoom_factor(void);      // current zoom (1.0=full, max 24.0)
uint16_t ui_get_cw_pitch_hz(void);
void ui_set_rit_pill_show(bool show);  // panadapter RIT pill visibility (NVS-backed)
/* Open the left page picker (same as the left-edge swipe). LVGL thread only. */
void ui_left_drawer_open(void);
/* Make a page's "MODE: X" title a door to the mode board (operator, 2026-12-18).
 * Not used on the Panadapter, which has no such title, and not on the JS8
 * title, which is the submode control. LVGL thread only. */
void ui_title_opens_picker(lv_obj_t *title);

void ui_band_recall_mode(uint32_t center_hz, uint32_t target_hz);   // T188 - after a band button's retune; see ui.c
uint32_t ui_band_last_hz(uint32_t center_hz); // 0 if never visited      // CW sidetone offset in Hz
// True if hz falls inside a recognized HF amateur band's edges (lo/hi
// receive that band's edges if non-NULL). False for anything out of band
// or in a gap between bands - used to refuse saving an out-of-band memory
// channel frequency.
bool ui_validate_band_freq_hz(uint32_t hz, uint32_t *lo_out, uint32_t *hi_out);
// The range the current PAGE lets the operator tune across: the band's edges,
// or on the CW page its CW + DiGi segments. False when hz is in no band.
bool ui_page_range_hz(uint32_t hz, uint32_t *lo_out, uint32_t *hi_out);
// Clamp hz into the CW page's range (a no-op outside CW mode) - the same rule
// ui_tune_commit() applies to every in-file tuning path. Callers outside this
// file that commit a FORCED tune of their own (spots_lane.c) must run their
// target through this first, or the CW page can be walked out of its own band
// segment via a spot tap.
uint32_t ui_cw_tune_clamp_hz(uint32_t hz);
/* Where a band change lands on the current page, given the dial it would
 * otherwise use. RTTY page: the middle of the band's DiGi segment. Every
 * other page: `recalled_hz` unchanged. Tab5 band popup and web set_band. */
uint32_t ui_band_change_target_hz(uint32_t center_hz, uint32_t recalled_hz);
int16_t  ui_get_if_cal_hz(void);         // per-unit IF calibration trim in Hz
int   ui_get_pan_offset_bins(void);     // current pan offset in FFT bins
void  ui_set_zoom(float zoom, int pan_bins); // set zoom+pan, persists zoom to NVS
/* Still display (#298): the spectrum and waterfall hold still and the VFO
 * cursor moves across them, instead of the display following the dial.
 * Toggle from /api/cmd {"action":"still_view","on":false} while it is
 * being evaluated - it changes how the whole panadapter feels. */
/* Tell the still display that the NEXT frequency change is a deliberate jump -
 * a spot pick, a callsign banner, a memory recall - rather than tuning. The
 * view then re-frames on the new frequency instead of holding still and
 * leaving it at a screen edge (Roy KI0ER). Call it BEFORE the tune; it is
 * consumed by the next frequency update, whatever that turns out to be. */
void ui_note_frequency_jump(void);
/* Stronger: the VIEW was dragged, so it re-frames on the new dial
 * unconditionally - no fits-test, no push/land. See ui.c. */
void ui_note_view_reframe(void);

/* Put the visible window's CENTRE at view_center_hz. Pans without touching the
 * radio while the requested window is inside what it can hear, and retunes by
 * exactly the shortfall when it is not - so the window always lands where it
 * was asked for. This is what dragging the band-plan knob does, on the Tab5 and
 * from the web page, and the long rationale is at bp_solve_view() in ui.c.
 * Returns the dial it settled on.
 *
 * ⛔ LVGL-THREAD ONLY. Anything off taskLVGL - the web server above all - must
 * call ui_request_bandplan_view() instead, which queues it for the LVGL thread.
 * See the comment above that function in ui.c. */
uint32_t ui_bandplan_move_view(int64_t view_center_hz);
void ui_request_bandplan_view(int64_t view_center_hz);
/* T126: move the VIEW inside what the radio already hears and leave the dial
 * alone - the opposite promise from ui_request_bandplan_view(), which is the
 * band-plan knob and may retune. Queued for the LVGL thread the same way.
 * ui_pan_is_available() is false when the still view is off, because then the
 * spectrum follows the dial and there is no independent window to move. */
void ui_request_pan_hz(int64_t pan_hz);
/* Steps whenever the spectrum's view actually moves. Carried in the WS frame
 * trailer so the browser can tell, exactly and at any zoom, which frame is the
 * first one drawn on the new window - see the note at sv_apply_pan_hz(). */
uint8_t ui_view_seq8(void);
bool ui_pan_is_available(void);

void ui_set_still_view(bool on);
bool ui_get_still_view(void);

/* The pan the display is ACTUALLY drawn at, in Hz. ui_get_pan_offset_bins() is
 * the same value rounded to a whole FFT bin (46.875 Hz); anything that has to
 * agree with the spectrum to better than that needs this one. */
int64_t ui_get_pan_offset_hz(void);

/* The viewport the spectrum is being drawn with, so the waterfall can use the
 * SAME column->bin mapping instead of deriving its own (they drifted, #297).
 * Returns false when the zoom FFT is active and pan_view does not apply. */
bool ui_pan_view_current(pan_view_cfg_t *c, pan_view_t *v, int n_bins);

/* The on-screen viewport in absolute Hz, valid on BOTH FFT paths - unlike
 * ui_pan_view_current(), which describes the BIN mapping and so declines while
 * the zoom FFT is driving. Ask this when you need to know what frequencies are
 * on screen; ask that when you need to know which bin a frequency is in.
 * See ui.c for the four separate bug reports that came from the browser having
 * no viewport at all above zoom x1. */
void ui_screen_view_hz(int64_t *lo_out, int32_t *span_out);

/* How far the spectrum is slid from where ui_get_pan_offset_hz() says it is,
 * in pixels: the pan gesture while the button or finger is down, 0 otherwise.
 * An overlay drawn as its own LVGL object - rather than painted into the
 * spectrum canvas, which slides bodily - has to add this where it sets its x,
 * or it stands still for the whole drag. See stroll_apply_offset(). */
int ui_stroll_offset_px(void);
/* The on-device spectrum viewport. The CW page's keyer pane covers columns
 * [0, CW_PANE_W), so the Tab5 draws the view into [ui_spec_x0(), 1280) and the
 * WEB keeps the full width - see the block comment in ui.c. Anything drawing on
 * the spectrum, the waterfall or the axis must use these two and the _disp()
 * viewport, or it will disagree with the trace about where a frequency is. */
int  ui_spec_x0(void);
int  ui_spec_w(void);
bool ui_pan_view_current_disp(pan_view_cfg_t *c, pan_view_t *v, int n_bins);

int  ui_get_if_bin_shift(int n_bins);  // Total bin shift = (IF_OFFSET_HZ + if_cal_hz) -> bins
int  ui_get_if_offset_hz(void);        // Baseband Hz the dial maps to (12 kHz, +CW LO offset+trim in CW)
int  ui_get_if_residual_hz(void);      // Hz between the DRAWN centre and the dial:
                                       // the spectrum is rotated a WHOLE number of
                                       // 46.88 Hz bins, so the true offset lands
                                       // between them. Drawn->freq subtracts it;
                                       // dial->pixel adds it. Was worth up to 23 Hz
                                       // of CW tuning error (Roy KI0ER).

// Passband edges in Hz, relative to VFO/dial (mode + CAT-width dependent).
void ui_get_passband_edges_hz(int32_t *out_low, int32_t *out_high);

/* The dB scale the spectrum is drawn against, and the round gridline values
 * derived from it (util/db_gridlines.c). Exposed so the browser can draw the
 * SAME scale instead of the hardcoded -40..-120 it carried, which stopped being
 * true the moment anyone moved the dB-range sliders - the fault db_gridlines.c
 * was written to fix on the Tab5 (Samuel W7STF, v1.8.3). */
void ui_get_db_range(float *out_min, float *out_max);

/* The zoom steps the Tab5 offers. The page had its own list and it was already
 * one short - {1,2,4,8,16} against {1,2,4,8,16,24} - so x24 could not be reached
 * from the browser at all. Returns the count; pass NULL to just ask how many. */
int ui_zoom_presets(const float **out_list);

// Bottom status bar: 3-zone layout (left/center/right). Pass NULL or "" to clear.
void ui_set_bottom_left(const char *text);
void ui_set_bottom_battery(const char *icon, uint32_t icon_color_hex, const char *text);
// Show a static struck-through red battery (no pack attached); no text, no flicker.
void ui_set_bottom_battery_absent(void);

// Bottom-bar firmware version, centered between the battery text and the UTC clock.
void ui_set_bottom_version(const char *text);

// #218: the bottom-bar version label doubles as the update indicator - it is
// the one surface always on screen. Text and colour are composed by status.c
// so the Tab5 and the browser say the same thing.
void ui_set_update_line(const char *text, uint32_t colour);

// Red, fixed-colour, PULSING variant for "a correctly-confirmed action just
// failed" (currently: an OTA download that could not reach the server).
// Fast opacity animation, not a colour swap - a 1 Hz colour alternation
// proved too subtle to read as "blinking" over the few seconds it needs to
// stay unmissable. status.c calls this once per second while the failure
// is being shown; a plain ui_set_update_line() call (any other state)
// stops the pulse.
void ui_set_update_line_failed(const char *text);

// The same breathing line in any colour. Used green for "downloaded, waiting
// for you", which persists until the operator acts and so has to be noticeable
// without taking the whole bar over.
void ui_set_update_line_pulsing(const char *text, uint32_t colour);
// Called on the LVGL thread when the operator taps the update line. status.c
// registers this and, since #239, it does exactly one thing: open ota_modal.
// That is what makes a single plain tap safe - a stray touch costs a
// dismissible window, never a download or a restart.
void ui_set_update_tap_cb(void (*cb)(void));

// Tell the UI whether the update line currently offers something to tap.
// While true the WHOLE bottom bar accepts the tap (no precision needed), and
// the band-plan strip refuses presses across the label's x-range - the strip is
// only 22 px, sits directly on the bar, and a tap on it retunes, so reaching
// for the update line used to move the dial.
void ui_set_update_line_tappable(bool on);
bool ui_update_line_tappable(void);

// Resource-monitor floating overlay text (see build_resource_monitor in
// ui.c). No-op if the panel object doesn't exist yet or was never toggled on.
/* Re-point the waterfall-rate controls (the left-edge slider and the drawer
 * dropdown) at the stored value. Call after changing it from anywhere that
 * is not one of those two - /api/settings does. */
void ui_sync_wf_rate_controls(void);
/* Same job for the Smoothing slider, called from the same handler. ⚠ The
 * slider is SMOOTHING PERCENT and the stored value is the EMA coefficient;
 * the inversion lives in ui.c next to smoothing_label(). */
void ui_sync_smoothing_controls(void);

/* Band-plan repaint counts since the previous call, then reset. `calls` counts
 * every path into update_bandplan_strip(); `from_poll` counts only the
 * unconditional refresh reached from cat's poll_task. Diagnostic for the strip's
 * 20% share of invalidated pixels - see the comment above update_bandplan_strip. */
void ui_bandplan_call_counts(unsigned *calls, unsigned *from_poll, unsigned *skipped);

/* ⭐ HOW MANY FRAMES DREW THE SAME SPECTRUM - the last unmeasured stage.
 *
 * The chain from the FFT to the glass changes rate twice. fft_task publishes
 * ~47 spectra/s; render_task samples ONE of them every 100 ms (so the data
 * changes at exactly 10 Hz); LVGL then redraws whenever core 0 lets it, which
 * measured 12.2 fps mean with the interval spread 10.9-13.0. Ten and twelve are
 * not harmonically related, so each spectrum is shown once or twice in an
 * irregular pattern, and a refresh that runs long skips one entirely.
 *
 * Nothing measured that. display_frame_spacing() counts frames and
 * render_push_spacing() counts pushes; neither can see that two frames in a row
 * carried the SAME numbers, which is what a stepped trace is made of.
 *
 * repeat[] bins the distinct spectra by how many consecutive refreshes drew
 * them: index 0 = shown once, 1 = twice, 2 = three times, 3 = four or more. A
 * steady 1,1,1,... or 2,2,2,... looks smooth; an alternating 1,2,1,1,2 is the
 * stutter, in numbers. `skipped` counts pushes that NO refresh ever showed.
 *
 * `lock_fail` is the other silent hole: ui_push_spectrum() gives up after 20 ms
 * waiting for the LVGL lock and returns, throwing the frame away with nothing
 * recording it. A failed take costs the full 20 ms, so it also inflates
 * render_push_spacing()'s push_max_us - which is exactly how a dropped frame
 * could read as a slow draw.
 *
 * age_* is push -> the first refresh that showed it, i.e. how stale the trace
 * is by the time it reaches the eye.
 *
 * All O(1); the per-frame half runs inside the REFR_READY callback. Reads and
 * RESETS, so the caller's cadence is the window. */
typedef struct {
    unsigned frames;        /* LVGL refreshes counted in this window      */
    unsigned gens;          /* distinct spectra those frames showed       */
    unsigned repeat[4];     /* gens shown 1, 2, 3, >=4 times in a row     */
    unsigned skipped;       /* pushes no refresh ever drew                */
    unsigned lock_fail;     /* ui_push_spectrum() could not get the lock  */
    unsigned wf_lock_fail;  /* waterfall rows lost the same way           */
    unsigned age_mean_us;   /* push -> first refresh showing it           */
    unsigned age_max_us;
    /* ⭐ The gap between one spectrum APPEARING and the next appearing -
     * i.e. how long each picture stood still. This, not the push interval and
     * not the frame interval, is what a moving trace is made of. Nominal is
     * 100 ms (the data rate); the SD is the stutter, in milliseconds. */
    unsigned appear_n;
    unsigned appear_min_us;
    unsigned appear_mean_us;
    unsigned appear_max_us;
    unsigned appear_sd_us;
    /* Partial-invalidate decision, per window: which branch rejected the
     * band path, and how tall the band was when it was computed. */
    unsigned pi_partial, pi_no_array, pi_stale, pi_overlay, pi_wide;
    unsigned pi_band_mean_px;
    unsigned pi_cols_mean_px;   /* mean WIDTH of the changed region */
    unsigned pi_strips;         /* wide pushes repainted as per-strip bands */
    unsigned pi_strips_nobuf;   /* strips would fit, LVGL area buffer would not */
    /* Carpet: rows written into the buffer, and how many of those actually
     * moved the view. rows/shifts should equal the shift batch. */
    unsigned wf_shifts, wf_rows_written;
} ui_spec_frame_stats_t;

void ui_spec_frame_stats(ui_spec_frame_stats_t *out);

/* Waterfall viewport-shift batching. Every row is still written on its own
 * tick; the VIEW moves N rows at a time, because moving it costs the whole
 * 474 kpx carpet whether it moves 1 px or N. 0 = auto (sized from the row
 * rate), >=1 forces a value - 1 is the pre-2026-10-22 behaviour exactly.
 * See the measurement above ui_push_waterfall_row(). */
void ui_wf_set_shift_batch(int n);
int  ui_wf_get_shift_batch(void);

void ui_set_resource_monitor_text(const char *text);

// Dev-only: toggle the resource-monitor overlay's visibility. Not a user
// feature — no drawer control. Triggered only by the hidden `resmon` web
// command (POST /api/cmd {"action":"resmon"}).
void ui_resource_monitor_toggle(void);

// Bottom-bar SD-backup indicator: a small static dot (+ "SD" label) between the
// battery voltage and the firmware version. Static, never breathing - a card in
// the slot is ambient state, not something to draw the eye to.
typedef enum {
    UI_SD_NONE = 0,        // no card found            -> dot hidden
    UI_SD_MIRRORING,       // mounted, mirroring live   -> GREEN
    UI_SD_SNAPSHOT_ONLY,   // boot backup written, live mirroring unavailable
                           // (WiFi is on - see sd_archive.c) -> YELLOW
} ui_sd_state_t;

void ui_set_sd_state(ui_sd_state_t st);

// Back-compat shim: true -> UI_SD_MIRRORING, false -> UI_SD_NONE.
void ui_set_sd_active(bool active);

// Bottom-bar Unit GPS status: ONE symbol - LV_SYMBOL_GPS - coloured by state,
// with no text beside it (the Bluetooth glyph's construction: the colour is the
// whole message).
//   -1 = hidden (Port mode is relay, or the module is OFF)
//    0 = amber   LISTENING / DEVICE - running, no fresh fix
//    1 = green   LOCKED
//    2 = red     LOST - was locked, went stale
// It reports the RECEIVER, never the clock authority: the suffix next to the
// clock already says UTC(GPS) only when this module is the live source, so two
// widgets answering the same question two ways is exactly what this separation
// avoids. Called from status_task (1 Hz, off the LVGL thread) - it records the
// intent and sim_border_keepalive_cb() applies it.
void ui_set_unit_gps_chip(int state);

// Persistent top-of-screen red banner shown whenever the QMX never confirmed
// IQ mode (see cat_get_iq_mode_confirmed()) - without it the spectrum will
// appear mirrored/shifted. Called from cat.c's link_task after the Q9 1;/Q9;
// retry loop at connect time; cleared automatically once a later attempt
// confirms IQ mode (e.g. on reconnect/power-cycle).
void ui_set_iq_mode_warning(bool active);

// Is the IQ-mode warning currently up? Read by the context-help triage so
// "the spectrum looks mirrored" is offered first when it is actually happening.
bool ui_iq_mode_warning_active(void);

// Release the radio to its own front panel (Stan's pause button, via Samuel
// W7STF), or take it back. Drives cat_user_pause_set() plus the on-screen
// banner and the drawer button's label, so every entry point - drawer, banner
// tap, web - leaves the same visible state. Safe from any task (the display
// lock is recursive).
void ui_set_cat_paused(bool paused);

/* Open/close the settings drawer from outside the UI. Used by the hidden
 * /api/cmd {"action":"drawer"} dev action so a layout change can be checked on
 * a screenshot. Call with the display lock held. */
void ui_set_drawer_open(bool open);

// TEMP (#285): hide the spectrum/waterfall canvases so LVGL's drawing cost can
// be decomposed against cpu_owners. bit0=spectrum, bit1=waterfall. Delete with
// the #284/#285 instruments.
void ui_dev_canvas_hide(unsigned mask);
void ui_set_drawer_expert(bool expert);
/* Scroll the open drawer so a section below the fold can be screenshotted. */
void ui_set_drawer_scroll_y(int y);
/* Re-lay the drawer for the current mode AND FT8 sub-mode. Called when the
 * sub-mode changes, because FT8/FT4/JS8 share one ui_mode_t and the JS8
 * submode picker is shown for only one of them. */
void ui_drawer_relayout(void);

/* Power the Tab5 off after putting the radio back into receive.
 *
 * The power BUTTON cuts power in hardware with no warning to firmware, so a
 * shutdown mid-burst leaves the QMX keyed until it is power-cycled (Roy KI0ER).
 * This is the route that can be made safe: stop transmitting, flush settings,
 * then signal power off. Blocking, takes roughly a third of a second, and does
 * not return. */
void ui_power_off_safely(void);

// Call whenever a help overlay (the docs Reader, the "What's wrong?" panel) opens
// or closes. While one owns the screen the top-bar hit zones and the drawer/memory
// edge swipes are dropped out of hit-testing, and the QMX-wait prompt stands down -
// otherwise Panadapter navigation steals touches meant for the overlay, which is
// what made the Reader's own Back/Exit buttons untappable.
void ui_help_overlay_changed(void);

// True while any full-screen overlay (Reader, "Need guidance?", the radio
// terminal, SelfSpotter) is covering the whole display. Exported so render.c
// can skip drawing the spectrum/waterfall canvases underneath one, the same
// way it already skips them in FT8 mode - see render.c's pan_visible.
bool ui_any_overlay_active(void);

/* ---- SERVER MODE (T19, Sam W7STF's A1) ------------------------------------
 *
 * "We just shut down any activity (including the screen) that do not serve
 * the Web Socket."
 *
 * ⛔ THE SAVING IS NOT THE BACKLIGHT. A dark screen with taskLVGL still
 * drawing leaves core 0 exactly where it was - measured 2026-10-23, taskLVGL
 * 64.5-68.6 % of core 0 with the panadapter up. What costs is the DRAWING:
 * the waterfall carpet alone was 4127 kpx/s of 4804 invalidated pixels in
 * that same sample. So server mode gates the CANVASES, and the backlight
 * goes off with them because nobody is looking.
 *
 * ⛔ IT DOES NOT SUSPEND taskLVGL. Timers, modals and the touch path all
 * still expect to run, and stopping the task they live on is the risk this
 * feature was re-sized around. render_task simply skips the canvas work, the
 * same way it already does under a full-screen overlay - one predicate, not
 * a second mechanism.
 *
 * The browser is unaffected: ws_push_task reads dsp_get_spectrum() itself,
 * never this pipeline, so the web spectrum and waterfall keep running at
 * full rate. That is the whole point - the Tab5 stops drawing for nobody and
 * keeps feeding the screen someone is actually watching.
 *
 * ⚠ RAM ONLY, deliberately not persisted: a unit that boots with a dark
 * screen and no trace is indistinguishable from a dead one. Switch it on
 * when you want it; a reboot gives you the panadapter back.
 *
 * A touch wakes it, exactly like the idle sleep. */
void ui_set_server_mode(bool on);
bool ui_get_server_mode(void);

// Opens the on-device docs Reader at its top level. Exported 2026-09-13 so
// ui/spot_map_view.c's own settings drawer can offer the same "User Manual"
// button the main drawer has, rather than duplicating reader_view.c's API.
void ui_open_user_manual(void);

// Called from cat.c's VN; response handler once the QMX firmware version is
// known, so the drawer can reveal 1_04+-gated sections (AM mode, Tune button)
// even if it was already built (lazy, first-open) before VN; answered. No-op
// if the drawer hasn't been built yet - drawer_build() will see the current
// firmware string directly.
void ui_notify_qmx_fw_known(void);

// Called from cat_set_frequency() when a retune clears RIT, so tap-to-RIT mode
// stands down with the offset it was setting. Without it the operator's next tap
// on the spectrum would silently set an offset instead of tuning — a mode they
// did not ask to still be in. Flag write only, safe from any task; the pill's own
// timer repaints. See the RIT block in ui.c.
void ui_rit_notify_retune(void);

// Ask for the Panadapter/FT8 view to change, from any task. Thread-safe: sets a
// flag that the LVGL thread drains within ~1 s (the switch spawns/stops ft8_task
// and moves widgets, so it cannot run on the caller's task). Used by the web
// UI's view buttons.
void ui_request_base_mode(bool ft8);
void ui_request_base_mode_m(ui_mode_t m);
// Any task: show the keyboard-mode page as this variant (rtty_variant_t).
void ui_request_rtty_variant(int variant);   // names any of the three pages

/* Re-raise the edge-swipe strips. ⛔ ANY PAGE THAT FOREGROUNDS ITS OWN
 * near-full-screen container must call this afterwards, or it buries the
 * strips and the operator cannot swipe off that page. */
void ui_raise_edge_strips(void);

// Full-screen breathing red bezel shown while FT8 simulation mode is on
// (see ft8_sim.h) - an unmissable reminder that nothing transmitted right
// now is real. Called from the FT8-drawer-only sim mode toggle and once at
// drawer-build time to restore the saved NVS state.
void ui_set_sim_mode_indicator(bool active);

// Re-evaluate the breathing red border from the drawer's general sim-mode
// toggle, which is its only source. Call this after that setting changes,
// instead of ui_set_sim_mode_indicator() directly.
//
// ⚠ This used to say the border also followed the FT8/FT4 sub-mode "since FT4
// TX is always forced through the same interlock". No such interlock exists -
// see the corrected note at the implementation in ui.c.
void ui_refresh_sim_mode_indicator(void);

// Bottom-bar right zone: strength fan, SSID (or "off"), then the IP pinned to
// the right edge. rssi_dbm drives the fan's lit-element count and is ignored
// when connected=false (fan shown fully dim). Pass ip="" when disconnected.
// Bottom-bar Bluetooth glyph: dim when disabled, pale when scanning, blue when
// a device is connected.
void ui_set_bottom_bt(bool enabled, bool connected);

void ui_set_bottom_wifi(const char *ssid, bool connected, int rssi_dbm, const char *ip);

// Bottom-bar UTC clock (center): the time-source suffix, e.g. " UTC(NTP)".
// The digits are painted by ui.c's own LVGL timer from time(), and show
// "--:--:--" until the clock is synced.
void ui_set_bottom_clock_suffix(const char *suffix);
/* CW-Tune (A4 step 2, Sam W7STF): put the dial exactly on the CW signal
 * nearest to it, so the tone lands at the CW centre.
 *
 * ⛔ OPERATOR-INVOKED, NEVER AUTOMATIC. The device used to carry a
 * snap-to-peak that fired on its own; it was removed in 2026-08, and #276 is
 * still open with Sam reporting "tuning is set, then there are one or two
 * automatic corrections" and no cause established. A tuning aid that moves
 * the dial unasked is indistinguishable from that fault, so this runs once
 * per press and does nothing in between.
 *
 * Accuracy is the FFT bin (46.9 Hz at 48 kHz / 1024) refined by parabolic
 * interpolation on the three dB values around the peak - a few Hz on a clean
 * carrier, which puts the tone inside a 300 Hz CW filter. It is not a
 * frequency counter. */
typedef enum {
    UI_CW_TUNE_OK = 0,
    UI_CW_TUNE_NOT_CW,        /* not in CW/CW-R                       */
    UI_CW_TUNE_NO_FREQ,       /* the dial is not known yet (no CAT)   */
    UI_CW_TUNE_NO_SPECTRUM,   /* nothing has been drawn yet           */
    UI_CW_TUNE_NO_SIGNAL,     /* nothing stands above the noise       */
    UI_CW_TUNE_LISTENING,     /* nothing yet - waiting for a signal   */
} ui_cw_tune_t;

/* Returns what happened; *moved_hz (may be NULL) is how far the dial went. */
ui_cw_tune_t ui_cw_tune_to_peak(int32_t *moved_hz);
const char  *ui_cw_tune_reason(ui_cw_tune_t r);

/* How the last DEFERRED CW or SSB tune ended (the Tab5's toast text), for the
 * web. Returns a sequence number that changes with every new outcome; 0 means
 * none yet this boot. buf may be NULL. */
uint32_t ui_tune_outcome(char *buf, size_t n);

/* T90 SSB auto-tune - the sibling of CW-Tune, on the same gesture.
 *
 * SSB has no carrier, so the reference is the sharp edge the far station's
 * own transmit filter leaves at the suppressed carrier. The estimate alone is
 * worth about +/-100 Hz, which would be useless on its own - what makes it
 * work is that the other operator is nearly always on a round 500 Hz, so the
 * estimate only has to pick the right grid point. Measured on two real bench
 * captures: every accepted frame snapped to the SAME point, on a clean band
 * and on one with a second station 1 kHz away.
 *
 * It is a VOTE over a 4 s window, not one frame: the estimator accepts about
 * 10 % of frames on a clean band and 2.5 % with a neighbour present, so a
 * single frame can be the only evidence there is. Fewer than two agreeing
 * frames is a refusal, and a refusal leaves the dial alone. */
typedef enum {
    UI_SB_TUNE_OK = 0,
    UI_SB_TUNE_NOT_SSB,       /* not in USB/LSB                        */
    UI_SB_TUNE_NO_FREQ,       /* the dial is not known yet (no CAT)    */
    UI_SB_TUNE_NO_SPECTRUM,   /* nothing has been drawn yet            */
    UI_SB_TUNE_LISTENING,     /* the 4 s window is open                */
    UI_SB_TUNE_NO_EDGE,       /* the window closed without two votes   */
} ui_sb_tune_t;

/* RIT park/restore - switch an offset off and back on WITHOUT losing it,
 * which is what a rig with a dedicated RIT button does and what clearing it
 * cannot express (Roy KI0ER's round robin: one station off frequency, the
 * offset wanted and unwanted as the turn passes round).
 *
 * On the Tab5 this is a long press on the RIT pill. It is also /api/cmd
 * {"action":"rit_park"}, because a long press is not available to a browser
 * and the parked value is firmware state either surface may move.
 *
 * Safe from any task: it drives CAT and a static int, and touches no widget. */
typedef enum {
    UI_RIT_PARKED = 0,   /* an engaged offset was stood down and remembered */
    UI_RIT_RESTORED,     /* the remembered offset was put back              */
    UI_RIT_NOTHING,      /* nothing engaged and nothing parked              */
} ui_rit_park_t;

/* *hz (may be NULL) is the offset parked or restored; 0 for UI_RIT_NOTHING. */
ui_rit_park_t ui_rit_park_toggle(int *hz);

/* The parked offset in Hz, 0 if nothing is parked. */
int ui_rit_parked_hz(void);

ui_sb_tune_t ui_sb_tune_start(void);
const char  *ui_sb_tune_reason(ui_sb_tune_t r);

/* Spectrum peak hold: the window in SECONDS, 0 = off. A sliding window, not
 * a latch - what is drawn is the highest each column reached in the last N
 * seconds. Safe from any task: the setter only stores the number, and the
 * buffers live and die inside ui_push_spectrum(). */
void    ui_set_peak_hold_s(uint8_t secs);
uint8_t ui_get_peak_hold_s(void);

bool ui_get_flat_mode(void);
void ui_set_flat_mode(bool on);
/* Flat mode from the web (#357). ui_set_flat_mode() moves LVGL objects and so
 * may only be called on the display thread; this leaves a request that the
 * 500 ms reconcile applies. Safe from httpd. */
void ui_request_flat_mode(bool on);
/* Web zoom: applied by the LVGL task within 500 ms. Never call ui_set_zoom()
 * from httpd - see ui_request_zoom() in ui.c for what that cost. */
void ui_request_zoom(float zoom);
void ui_flat_mode_reset(void);  // re-seed flat-spectrum floor on first audio after QMX (re)connect

// Phase 5.4: update dB label text (called by autoscale)
void ui_set_db_labels(float db_min, float db_max);


// Phase 5.10G: passband indicator (CAT FW or mode default)
void ui_update_passband_width(uint32_t hz);

// Phase 9 (v0.9.5): read-only getters for the web server status JSON.
// Updated by the CAT task; readers may observe a torn ASCII string briefly
// during a mode change. Acceptable for a 1 Hz status poll.
const char *ui_get_mode_str(void);
const char *ui_get_band_str(void);
/* The same for display: "---" when the dial is outside every amateur band. */
const char *ui_get_band_label_str(void);
uint32_t ui_get_passband_width_hz(void);

// The frequency the display is working from (freshest UI-commanded dial reading,
// falling back to the last CAT poll). Use this rather than cat_get_frequency()
// for anything display-shaped: cat reads 0 while the radio is off, but the Tab5
// keeps showing - and drawing spots on - the band it was last tuned to.
uint32_t ui_get_dial_freq_hz(void);

// Open the frequency entry keypad pre-filled with initial_hz and
// initial_mode (one of "DiGi"/"USB"/"LSB"/"CW"), in "picker" mode: Enter
// calls cb(typed_hz, selected_mode, true) without touching the QMX; Cancel
// (or tap-outside) calls cb(0, selected_mode, false). Used by the memory
// modal to confirm/edit a frequency + mode before naming a memory slot.
// Returns true to accept (closes the freq pad) or false to reject (the freq
// pad stays open, exactly as the user left it, so they can correct the value
// without losing their place - e.g. an out-of-band frequency). The return
// value is only consulted when accepted==true (the user pressed Enter);
// the accepted==false call (Cancel) always closes regardless of what's
// returned.
typedef bool (*ui_freq_picker_cb_t)(uint32_t freq_hz, const char *mode, bool accepted);
void ui_freq_picker_open(uint32_t initial_hz, const char *initial_mode, ui_freq_picker_cb_t cb);

// Restart the infinite-repeat "breathing" opacity animations on the
// edge-swipe grip handles. lv_anim_delete_all() (screenshot capture) kills
// these along with one-shot anims; call this after taking a snapshot.
void ui_restart_edge_grip_anims(void);

// ---- Physical (Tab5 snap-on) keyboard bridge ----
// Track which textarea the physical keyboard should type into. Called from
// the textarea FOCUSED/DEFOCUSED/DELETE events wired up in
// ui_theme_style_textarea(); not normally called directly.
void ui_kbd_note_focus(lv_obj_t *ta);
void ui_kbd_note_unfocus(lv_obj_t *ta);

// True while EITHER physical keyboard can type - BLE or the snap-on. This is
// the predicate ui_osk_show() gates on, and the one a layout should ask when
// it needs to know whether the 280 px on-screen keyboard will appear. Never
// cached: both halves go false on a detach. See T131 in TODO.md.
bool ui_phys_kbd_active(void);

// Register the open modal's Save and Cancel buttons so the physical keyboard's
// Enter key clicks Save (commit + close) and Esc clicks Cancel. Either may be
// NULL. Auto-cleared when the buttons are deleted (modal closed). Call once
// after the modal's buttons are created.
/* Feed one keystroke from a non-snap-on source (Bluetooth HID keyboard, #273).
 * text: one char = literal, longer = a named key token ("enter", "esc", "tab",
 * "backspace", "del", "left", "right", "up", "down", "pgup", "pgdn").
 * mods: HID_KEY_MOD_CTRL / HID_KEY_MOD_ALT, as ui.c's own shortcut table uses. */
void ui_kbd_feed(const char *text, uint8_t mods);

void ui_kbd_set_buttons(lv_obj_t *save_btn, lv_obj_t *cancel_btn);
// Let the physical keyboard's arrows / PgUp / PgDn scroll this object while it
// is the visible one. Register once at build time; deletion deregisters.
void ui_kbd_add_scrollable(lv_obj_t *obj);

/* An open dropdown's list: every option when it fits on screen, otherwise cut
 * to the screen and scrollable (finger and mouse wheel). Call from the
 * dropdown's LV_EVENT_CLICKED handler, after any font change. */
void ui_dropdown_list_unfold(lv_obj_t *list);

// User-defined keyboard shortcuts (#233). Bindings store an ACTION ID, so the
// numbering in ui.c's k_kbd_actions[] is a persisted contract: append freely,
// never renumber. ui_kbd_bindings_set() validates and persists in one step.
#include "storage/settings.h"        // kbd_binding_t
int         ui_kbd_action_count(void);
const char *ui_kbd_action_name(int id);
int         ui_kbd_bindings_get(kbd_binding_t *out, int max);
void        ui_kbd_bindings_set(const kbd_binding_t *in, int n);
void        ui_kbd_bindings_reset_defaults(void);

// Register the physical keyboard's text callback (installs an internal handler
// that applies typed characters to the focused textarea on the LVGL thread).
// Call once after the UI is built.
void ui_kbd_bridge_init(void);

// ---- Basic/Advanced drawer membership (web "Tab5 config" table) -----------
// One entry per drawer section, in DRAWER ORDER, so the web page renders the
// table without knowing the grouping or inventing an order. The label comes
// from the same table the drawer itself is laid out from, so the page can never
// name a section the firmware does not have.
int  ui_drawer_map_count(void);
bool ui_drawer_map_entry(int idx, int *id, const char **group, const char **label,
                         bool *in_basic, bool *in_adv);
// Replace both masks (bit N = section id N) and re-lay the drawer. Safe from
// the httpd task: it takes the display lock itself.
void ui_drawer_map_set(uint64_t basic_mask, uint64_t adv_mask);
// Seeded from the group table's own expert flag, so the browser never has to
// know what the firmware considers advanced.
void ui_drawer_map_defaults(void);
// Current masks, so a partial update can leave untouched sections alone.
void ui_drawer_map_masks(uint64_t *basic, uint64_t *adv);

/* Called by app_main when start-up is finished. Until then the "Now turn on
 * or reboot your QMX/+" prompt stays hidden: obeying it mid-boot starves
 * internal RAM for the whole session. */
void ui_notify_boot_complete(void);

/* ---- T216: the spectrum/waterfall split (Robert VE7ZN) -------------------
 * Long-press the frequency scale between the two panes, then drag. Shared by
 * the panadapter, CW and RTTY pages because all three show the SAME spectrum
 * and waterfall objects - there is one of each, hidden and slid per mode.
 * ui_set_spectrum_h() clamps to 100..400 px, persists, and must run on the
 * LVGL thread.
 *
 * ⚠ A config IMPORT (qmx-config.txt "spectrum_h") writes the setting but does
 * NOT move the panes - config_io runs off the LVGL thread and nothing here
 * polls. The imported split appears at the next boot. There is no web control
 * for the same reason; the gesture is the only live path. */
void ui_set_spectrum_h(int h);
int  ui_get_spectrum_h(void);
