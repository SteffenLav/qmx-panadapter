// Diagnostic logger: an always-on in-RAM ring buffer that captures all
// ESP_LOG output (and per-line CAT TX/RX traffic) so that whenever something
// goes wrong, the log is already there to hand back — no need to have flipped
// a switch beforehand.
//
// Three extraction paths:
//   - USB serial: everything still streams to the console as normal, so the
//     existing tools/capture_serial_log.ps1 keeps working (works with no WiFi).
//   - WiFi: the web UI exposes GET /api/log which downloads the ring buffer
//     as qmx-log.txt.
//   - microSD: storage/sd_archive mirrors the ring to /sdcard as a rotating
//     file (the persistence path — the PSRAM ring is wiped on reboot, the SD
//     copy survives the reboot that follows a crash). It reads the ring
//     incrementally via diag_log_total() / diag_log_read_from().
//
// The capture hook is installed once at boot (diag_log_init) and capture is
// on from that point — no enable flag, no opt-in.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Install the esp_log vprintf hook and allocate the ring buffer (PSRAM
// preferred). Capture is on from the moment this returns. Call once, first
// thing in app_main, before other subsystems init so their boot logs are
// captured. Safe to call again (no-op once allocated).
void diag_log_init(void);

// Write the self-identifying session header (firmware version, MAC, chip,
// reset reason, operator, WiFi/QMX state) into the log. Call once early in
// app_main *after* settings_init() so the operator/version fields are valid
// (diag_log_init runs too early for that). Marks the start of each boot's
// log clearly for crash analysis.
void diag_log_write_session_header(void);

// Whether capture is active. Always true after diag_log_init(); retained so
// callers that gate verbose CAT TX/RX logging on it keep compiling.
bool diag_log_enabled(void);

/* ⛔ WHY THE RESET REASON IS NOW READABLE OUTSIDE THIS FILE.
 *
 * Samuel W7STF spent days on "the Tab5 reboots on its own" while listening to
 * SSB, suspected his own unit, and posted "it's bothersome others are not
 * reporting this." His three diagnostic logs contain TEN
 * `reset_reason=brownout` lines: his supply rail is collapsing, not our
 * firmware crashing. Every one of those reboots was already correctly
 * identified by reset_reason_str() - and then written only to a log file
 * nobody reads until they think to send it.
 *
 * A brownout is the one reset reason the OPERATOR can act on, and the only
 * one that is not our bug. It must reach a screen.
 *
 * Returns the same short string the session header prints ("brownout",
 * "panic/exception", "power-on", ...). Never NULL. */
const char *diag_log_reset_reason(void);

// True when THIS boot followed a supply brownout. Distinct from a crash: the
// rail dropped below the chip's threshold, so nothing in our code was at
// fault and nothing in our code could have prevented it.
bool diag_log_booted_after_brownout(void);

// Bytes held in the ring that are newer than the last web download.
size_t diag_log_size(void);

// Start a web download: returns the diag_log_read_from() cursor of its first
// byte and sets *out_end to the cursor after its last. Read [from, end) in
// small pieces - never into one buffer the size of the ring (5 MB; see
// diag_log.c). Thread-safe.
uint64_t diag_log_dl_begin(uint64_t *out_end);

// Mark everything up to the last diag_log_dl_begin() end as downloaded, so the next download
// hands back only what is new. The ring, its write position and the flash/SD
// writers' cursors are NOT touched - resetting them is what wrote zeros into
// both log files until reboot (fixed 2026-11-29, see diag_log.c). Thread-safe.
void diag_log_clear(void);

// Total number of bytes ever appended to the ring this boot (monotonic,
// never wraps). The cursor space for diag_log_read_from(). Thread-safe.
uint64_t diag_log_total(void);

// Path of the rotated (older) generation of the flash-persisted log,
// /spiffs/diag.0.log - may not exist until the first rotation.
const char *diag_log_persist_path_rotated(void);

// Count of USB enumeration failures seen in the log stream since boot
// (ENUM CHECK_SHORT/FULL_DEV_DESC FAILED lines - the stale-QMX wedge
// signature, TODO #74). Read by usb_replug.c's stale-QMX detector.
uint32_t diag_log_usb_enum_failures(void);

// Incremental tail read for the SD mirror. Copies bytes in [from, total)
// still retained in the ring into dst (up to cap), returns the count, and
// sets *out_next to the new cursor. If `from` has fallen off the back of the
// ring (mirror fell behind by more than the ring size — not expected), the
// lost bytes are skipped and *out_next jumps to the oldest retained position.
// Thread-safe.
size_t diag_log_read_from(uint64_t from, char *dst, size_t cap, uint64_t *out_next);

// Start the background task that persists the log to a small rolling file on
// internal SPIFFS flash (two generations of 128 KB), so it survives power-off even with no SD
// card inserted (the PSRAM ring alone is wiped on reboot). Call once from
// app_main AFTER SPIFFS is mounted (i.e. after adif_log_init()).
void diag_log_persist_start(void);

// Delete both flash generations (diag.log, diag.0.log) and start an empty
// diag.log. ONLY for QSO log rotation at the wall, after the caller has copied
// both files to the card (adif_log_rotate). Takes the SPIFFS guard.
bool diag_log_persist_drop(void);

// Path to the flash-persisted log file (served by the web UI's /api/log/saved).
const char *diag_log_persist_path(void);

#ifdef __cplusplus
}
#endif
