#include "diag_log.h"
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR

#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>     // fsync
#include <errno.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "psram_task.h"
#include "esp_app_desc.h"
#include "esp_spiffs.h"   // esp_spiffs_gc() after a rotation
#include "panic_hook.h"   // T138: mark the cache-off stretches
#include "spiffs_guard.h" // the QSO log's check-then-append must not be split
#include "esp_mac.h"
#include "esp_chip_info.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_idf_version.h"
#include "hal/efuse_hal.h"

#include "cat.h"             // cat_get_qmx_fw / cat_is_ready / freq / mode
#include "wifi.h"            // wifi_is_connected / ssid / ip / rssi
#include "settings.h"        // callsign / grid

static const char *TAG = "diag";

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external-pin";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic/exception";
    case ESP_RST_INT_WDT:   return "interrupt-watchdog";
    case ESP_RST_TASK_WDT:  return "task-watchdog";
    case ESP_RST_WDT:       return "other-watchdog";
    case ESP_RST_DEEPSLEEP: return "deep-sleep-wake";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    default:                return "unknown";
    }
}

/* Read once and cached: esp_reset_reason() describes the boot, so it cannot
 * change, and callers on small stacks should not pay for the call. */
const char *diag_log_reset_reason(void)
{
    static const char *s_cached;
    if (!s_cached) s_cached = reset_reason_str(esp_reset_reason());
    return s_cached;
}

bool diag_log_booted_after_brownout(void)
{
    return esp_reset_reason() == ESP_RST_BROWNOUT;
}

// Emit the self-identifying header. Runs with capture already enabled, so
// every line lands in the ring as well as the serial console. Keeps every
// fact a remote bug report needs in one place, regardless of whether logging
// was on from boot or toggled on later (radio/WiFi fields just read "no"
// until those subsystems are up).
void diag_log_write_session_header(void)
{
    ESP_LOGI(TAG, "==== diagnostic logging session start ====");

    const esp_app_desc_t *d = esp_app_get_description();
    if (d) {
        ESP_LOGI(TAG, "tab5_fw=%s project=%s idf=%s built=%s %s",
                 d->version, d->project_name, d->idf_ver, d->date, d->time);
    }

    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    ESP_LOGI(TAG, "serial(MAC)=%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t rev = efuse_hal_chip_revision();
    ESP_LOGI(TAG, "chip=%s rev v%u.%u cores=%d",
             chip.model == CHIP_ESP32P4 ? "ESP32-P4" : "unknown",
             (unsigned)(rev / 100), (unsigned)(rev % 100), chip.cores);

    ESP_LOGI(TAG, "reset_reason=%s uptime=%llus",
             reset_reason_str(esp_reset_reason()),
             (unsigned long long)(esp_timer_get_time() / 1000000));

    ESP_LOGI(TAG, "heap: internal_free=%.1fkB psram_free=%.2fMB psram_total=%.0fMB",
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024.0f,
             heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / (1024.0f * 1024.0f),
             heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / (1024.0f * 1024.0f));

    SETTINGS_ON_HEAP(s);
    settings_load_all(s);
    ESP_LOGI(TAG, "operator: callsign='%s' grid='%s'",
             s->my_callsign[0] ? s->my_callsign : "(unset)",
             s->my_grid[0]     ? s->my_grid     : "(unset)");

    ESP_LOGI(TAG, "wifi: configured_ssid='%s' connected=%s ip=%s rssi=%ddBm",
             s->wifi_ssid[0] ? s->wifi_ssid : "(none)",
             wifi_is_connected() ? "yes" : "no",
             wifi_get_ip(), wifi_get_rssi_dbm());

    const char *qfw = cat_get_qmx_fw();
    ESP_LOGI(TAG, "qmx: connected=%s fw=%s freq=%luHz mode=%s",
             cat_is_ready() ? "yes" : "no",
             (qfw && qfw[0]) ? qfw : "(unknown)",
             (unsigned long)cat_get_frequency(),
             cat_get_mode_str());

    ESP_LOGI(TAG, "==== (CAT TX/RX now logged per-line below) ====");
}

// 5 MB of rolling history, PSRAM-backed (the Tab5 has ~30 MB free, so this is
// cheap). Now that capture is always-on (no opt-in) and the SD mirror persists
// it off-chip, a generous ring keeps a long session's worth in RAM too. With
// the CAT poll logging de-duplicated (see cat.c — identical FA/MD/FW poll
// responses are dropped, only changes + a heartbeat remain), steady state is
// ~0 lines/s so 5 MB holds many hours.
#define DIAG_RING_CAP (5 * 1024 * 1024)

static char        *s_ring   = NULL;
static size_t       s_cap    = 0;
static size_t       s_head   = 0;   // next write index (mod s_cap); == s_total % s_cap
static size_t       s_count  = 0;   // bytes stored (<= s_cap)
static uint64_t     s_total  = 0;   // monotonic bytes ever appended (never wraps)
static portMUX_TYPE s_mux    = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_enabled = false;
static vprintf_like_t s_orig_vprintf = NULL;

// Append into the ring under a short spinlock. Lines come from a 256-byte
// stack buffer in the hook, so len is small and the critical section stays
// tiny (two memcpy spans at most).
static void ring_append(const char *buf, size_t len)
{
    if (!s_ring || len == 0) return;
    if (len >= s_cap) {            // pathological: keep only the tail
        buf += (len - s_cap);
        len  = s_cap;
    }
    portENTER_CRITICAL(&s_mux);
    size_t first = s_cap - s_head;
    if (first > len) first = len;
    memcpy(s_ring + s_head, buf, first);
    if (len > first) memcpy(s_ring, buf + first, len - first);
    s_head = (s_head + len) % s_cap;
    s_count += len;
    if (s_count > s_cap) s_count = s_cap;
    s_total += len;
    portEXIT_CRITICAL(&s_mux);
}

// esp_log hook: capture into the ring (when enabled), then always forward to
// the original vprintf so serial-console output is unchanged. Never logs
// itself (no recursion). Must not take a blocking lock — this can run before
// the scheduler starts and from arbitrary task contexts.
// USB enumeration-failure tally. The stale-QMX wedge (TODO #74) ends in the
// driver's "ENUM: [0:0] CHECK_SHORT_DEV_DESC FAILED" with the device object
// freed and no retry - leaving nothing distinguishable from an empty port in
// usb_host_lib_info(), so the log line itself is the only reliable signal.
// This hook already sees every log line; a cheap substring probe here is
// what usb_replug.c's stale-QMX detector reads.
static volatile uint32_t s_usb_enum_failures = 0;

uint32_t diag_log_usb_enum_failures(void)
{
    return s_usb_enum_failures;
}

static int diag_vprintf(const char *fmt, va_list ap)
{
    if (s_enabled && s_ring) {
        va_list ap2;
        va_copy(ap2, ap);
        char line[256];
        int n = vsnprintf(line, sizeof(line), fmt, ap2);
        va_end(ap2);
        if (n > 0) {
            size_t ln = (n < (int)sizeof(line)) ? (size_t)n : sizeof(line) - 1;
            if (strstr(line, "CHECK_SHORT_DEV_DESC") ||
                strstr(line, "CHECK_FULL_DEV_DESC"))
                s_usb_enum_failures++;
            ring_append(line, ln);
        }
    }
    return s_orig_vprintf ? s_orig_vprintf(fmt, ap) : vprintf(fmt, ap);
}

void diag_log_init(void)
{
    if (s_ring) return;
    s_ring = heap_caps_malloc(DIAG_RING_CAP, MALLOC_CAP_SPIRAM);
    if (!s_ring) s_ring = heap_caps_malloc(DIAG_RING_CAP, MALLOC_CAP_8BIT);
    if (s_ring) {
        s_cap = DIAG_RING_CAP;
        s_head = 0;
        s_count = 0;
        s_total = 0;
    } else {
        ESP_LOGW(TAG, "ring buffer alloc failed; capture disabled");
    }
    s_orig_vprintf = esp_log_set_vprintf(diag_vprintf);
    // Always-on: capture from the very first boot log. The session header
    // (diag_log_write_session_header) is written slightly later from app_main,
    // once settings are up and the version/operator fields are valid.
    s_enabled = (s_ring != NULL);
}

bool diag_log_enabled(void)
{
    return s_enabled;
}

/* ⛔ THE WEB DOWNLOAD'S "SINCE LAST TIME" IS A MARK, NOT A RING RESET.
 * diag_log_clear() used to set s_head and s_count to 0 while keeping s_total,
 * which broke head == total % s_cap - the rule diag_log_read_from() locates
 * bytes by. After ANY /api/log download the flash persist task and the SD
 * mirror read where nothing new was being written, so /spiffs/diag.log and
 * the SD qmx-log.txt got OLD ring text instead of the new lines until the next
 * boot (where that memory was never written, ZEROS - measured 2026-11-29,
 * every byte of the copy, with the text intact in the ring). Now a download
 * only moves s_dl_mark; the ring, its head and both writers' cursors are never
 * touched. */
static uint64_t s_dl_mark      = 0;   // s_total at the last completed download
static uint64_t s_snap_total   = 0;   // s_total the last snapshot reached

static size_t dl_count_locked(void)
{
    uint64_t since = s_total - s_dl_mark;
    return (since < (uint64_t)s_count) ? (size_t)since : s_count;
}

size_t diag_log_size(void)
{
    portENTER_CRITICAL(&s_mux);
    size_t n = dl_count_locked();
    portEXIT_CRITICAL(&s_mux);
    return n;
}

/* Where the next web download starts and ends, as diag_log_read_from()
 * cursors. The caller streams [from, end) in small pieces.
 *
 * ⛔ Replaced diag_log_snapshot(), which copied the whole download into ONE
 * buffer first. The ring is 5 MB, so a full ring needed a 5 MB contiguous
 * PSRAM block - and the WSPR page leaves 0.4-3.3 MB free (measured, bench1
 * and Bryan N0LUF's unit, 2026-11-27). Every /api/log on the WSPR page then
 * failed with a bare 500 and nothing logged, while the same download on the
 * Panadapter worked (Mark N8MH, 2026-12-02: "WSPR to Panadapter fixed it",
 * reproducible). A download right after a reboot worked on WSPR too: the
 * ring was still small. */
uint64_t diag_log_dl_begin(uint64_t *out_end)
{
    portENTER_CRITICAL(&s_mux);
    uint64_t end  = s_total;
    uint64_t from = end - (uint64_t)dl_count_locked();
    s_snap_total  = end;                  /* what diag_log_clear() marks as sent */
    portEXIT_CRITICAL(&s_mux);
    if (out_end) *out_end = end;
    return from;
}

void diag_log_clear(void)
{
    /* Mark the end of what the last download sent - not s_total now, so lines
     * logged while the download was on the wire are in the NEXT one. The ring
     * itself is untouched: see the note above dl_count_locked(). */
    portENTER_CRITICAL(&s_mux);
    s_dl_mark = s_snap_total ? s_snap_total : s_total;
    portEXIT_CRITICAL(&s_mux);
}

uint64_t diag_log_total(void)
{
    portENTER_CRITICAL(&s_mux);
    uint64_t t = s_total;
    portEXIT_CRITICAL(&s_mux);
    return t;
}

size_t diag_log_read_from(uint64_t from, char *dst, size_t cap, uint64_t *out_next)
{
    if (!s_ring || !dst || cap == 0) {
        if (out_next) *out_next = from;
        return 0;
    }

    // Snapshot the head/total under the lock, copy without it (the ring is up
    // to 5 MB; a memcpy that large must never run with interrupts off). At our
    // ~0 lines/s steady state the [from, total) span cannot be overwritten
    // mid-copy, so this is safe in practice.
    portENTER_CRITICAL(&s_mux);
    uint64_t total = s_total;
    size_t   count = s_count;
    portEXIT_CRITICAL(&s_mux);

    uint64_t oldest = total - (uint64_t)count;   // earliest total still retained
    if (from < oldest) from = oldest;            // caller fell behind; skip lost bytes
    if (from >= total) {
        if (out_next) *out_next = total;
        return 0;
    }

    uint64_t avail = total - from;
    size_t   n     = (avail > (uint64_t)cap) ? cap : (size_t)avail;
    // head == total % s_cap, so the byte at total-position P lives at P % s_cap.
    size_t start = (size_t)(from % (uint64_t)s_cap);
    size_t first = s_cap - start;
    if (first > n) first = n;
    memcpy(dst, s_ring + start, first);
    if (n > first) memcpy(dst + first, s_ring, n - first);
    if (out_next) *out_next = from + n;
    return n;
}

// ---- Flash persistence -----------------------------------------------------
// The PSRAM ring is wiped on power-off, so a field/POTA session's log would be
// lost the moment the battery is disconnected unless a microSD card is in. To
// guarantee the log survives power-off with NO card, a background task also
// appends the ring to a small rolling file on the internal SPIFFS flash.
//
// Flushed only every 30 s and only when there are new bytes, so flash wear is
// proportional to actual log volume (≈0 at the deduplicated steady state).
// Served to the web UI via /api/log/saved.
//
// ⛔ 128 KB, NOT 256 KB - AND THE 256 KB BUDGET NEVER DELIVERED ITS HISTORY.
// Two generations at 256 KB is 512 KB live on a partition SPIFFS reports as
// 934 KB usable, and SPIFFS cannot garbage-collect without whole free blocks
// to relocate live pages into. Measured 2026-10-12 over 979 boots in one
// capture:
//
//   diag.0.log  median 262,520 B  (the cap, as designed)
//   partition   median 512 KB used, PEAK 743 KB of 934 KB
//   esp_spiffs_gc() at mount returned SPIFFS_ERR_FULL (-10001) on 82 boots
//   "flash-persist: rotated to free space" (the ENOSPC path) fired 251 times
//
// So at the 512 KB budget the log rotates on ENOSPC - DISCARDING a whole
// generation early - a few hundred times rather than at its own cap, and the
// surviving history is both smaller than 512 KB and unpredictable. 128 KB caps
// live at 256 KB, which leaves ~450 KB for SPIFFS to collect in.
//
// ⚠ This is the SECOND attempt at the same fault. CONFIG_SPIFFS_GC_MAX_RUNS
// was raised 10 -> 32 on 2026-08-18 for exactly this (see sdkconfig.defaults),
// which treated the symptom: GC still cannot free a block that does not exist.
// Do not raise it again instead of shrinking the budget.
//
// ⚠ THE TRADE IS REAL: the flash copy now holds 256 KB of history instead of
// a nominal 512 KB. A microSD card is still the answer for a long session.
#define DIAG_FLASH_PATH     "/spiffs/diag.log"
#define DIAG_FLASH_PATH_0   "/spiffs/diag.0.log"
#define DIAG_FLASH_MAX      (128 * 1024)
#define DIAG_FLASH_FLUSH_MS 30000

/* ⛔ esp_spiffs_gc(label, len) IS NOT "COLLECT NOW". It means "make sure len
 * bytes can be written", and IDF 5.4's spiffs_gc_check() decides what to do
 * from len alone:
 *
 *   if (free_blocks > 3 && len < free_pages * PAGE)  return OK;   // no work
 *   if (needed_pages > free_pages + stats_p_deleted) return FULL;  // no work
 *   ... only between those two does the collection loop run
 *
 * So a request that is too LARGE returns SPIFFS_ERR_FULL *before* collecting
 * anything - and IDF logs that at ERROR level itself, which is the same noise
 * this change set out to remove. Asking for DIAG_FLASH_MAX (128 KB) did
 * exactly that: measured 2026-10-12, gc failed 62 ms before the rotation it
 * was meant to tidy up after, having done nothing.
 *
 * 32 KB is a THRESHOLD, not a target. While the partition has room the call
 * returns OK and collects nothing, which is correct - there is nothing to do.
 * Once free space falls under ~32 KB the request lands in the middle window
 * and the loop runs, which is the only state that ever mattered. */
#define DIAG_GC_REQUEST     (32 * 1024)


static uint64_t s_flash_cursor = 0;   // position in s_total space
// The persist task's file and its size. Static, not task locals, so
// diag_log_persist_drop() can close them under the SPIFFS guard - the task
// only touches either while it holds that guard.
static FILE  *s_pf;
static size_t s_pbytes;

static void diag_persist_task(void *arg)
{
    (void)arg;
    /* Every write burst and rotation here runs under the SPIFFS write guard
     * (util/spiffs_guard.h), so it can never land between the QSO log's
     * reserve check and its append. The diag file's own writes are not
     * admitted: in the replay their failures never damaged qso.adi, and the
     * ENOSPC rotation below is how this file makes room for itself. */
    spiffs_guard_take();
    s_pf = fopen(DIAG_FLASH_PATH, "a");
    spiffs_guard_give();
    if (!s_pf) {
        ESP_LOGW(TAG, "flash-persist: cannot open %s (%s)", DIAG_FLASH_PATH, strerror(errno));
        vTaskDelete(NULL);
        return;
    }
    long pos = ftell(s_pf);
    s_pbytes = (pos > 0) ? (size_t)pos : 0;
    /* PSRAM: a stdio read buffer for the diagnostic log, used when the
     * operator asks for the file. FATFS does its own DMA into its own
     * window; this is the destination of a plain fread. */
    static EXT_RAM_BSS_ATTR char buf[2048];
    int  fail_streak = 0;

    for (;;) {
        bool wrote = false;
        spiffs_guard_take();
        // diag_log_persist_drop() (QSO log rotation at the wall) may have
        // closed the file; reopen it, or wait for the next tick.
        if (!s_pf) {
            s_pf = fopen(DIAG_FLASH_PATH, "a");
            long p3 = s_pf ? ftell(s_pf) : 0;
            s_pbytes = (p3 > 0) ? (size_t)p3 : 0;
            if (!s_pf) { spiffs_guard_give(); vTaskDelay(pdMS_TO_TICKS(DIAG_FLASH_FLUSH_MS)); continue; }
        }
        for (;;) {
            uint64_t next = s_flash_cursor;
            size_t got = diag_log_read_from(s_flash_cursor, buf, sizeof(buf), &next);
            if (got == 0) break;
            /* errno is only meaningful if THIS call set it. A short fwrite
             * does not guarantee that, so without clearing it first the log
             * can name a completely unrelated earlier failure - which is how
             * "No such file or directory" ended up printed 19 times a boot for
             * a file that was open and present. Measure the byte, not the
             * word. */
            errno = 0;
            /* T138: a SPIFFS write disables the cache for the duration, which
             * is the stretch main/net/ota_update.c records taking the hardware
             * watchdog. Marked so a reset inside it names itself at the next
             * boot - nothing else can, because that reset never runs the panic
             * handler. */
            panic_hook_crumb_enter("spiffs:diag-write");
            size_t wrote_n = fwrite(buf, 1, got, s_pf);
            panic_hook_crumb_exit();
            if (wrote_n != got) {
                // A failed write leaves the stream's ERROR FLAG SET, and every
                // later fwrite on that handle then fails too - so without the
                // clearerr() below "retry next tick" retries forever and never
                // writes another byte. Found 2026-08-09: /spiffs/diag.log had
                // stopped three days earlier with no error line anywhere, which
                // is exactly the failure this file is supposed to make
                // impossible - the flash copy is the ONLY log that survives a
                // reboot, so its silent death cost the diagnosis of a reboot.
                // The SD mirror learned the same lesson (see CLAUDE.md); this
                // path never got the fix.
                int werr = errno;      /* before clearerr or any other call */
                clearerr(s_pf);
                /* Report at the streaks that MEAN something - 1, and each
                 * point where the next tick escalates. The old "1, then every
                 * 20th" hid streaks 4-8 and 10-14 entirely, so the log went
                 * quiet between the reopens and read exactly like a recovery.
                 * I misread it as one within minutes of writing it. A
                 * diagnostic whose silence is ambiguous is worse than none. */
                ++fail_streak;
                if (fail_streak == 1 || fail_streak == 2 || fail_streak == 8 ||
                    fail_streak == 14 || (fail_streak % 20) == 0) {
                    ESP_LOGW(TAG, "flash-persist: write failed (errno %d, %s) - "
                                  "streak %d, %u bytes pending",
                             werr, werr ? strerror(werr) : "no errno set",
                             fail_streak,
                             (unsigned)(diag_log_total() - s_flash_cursor));
                }

                /* ⛔ RETRYING A DEAD HANDLE FOR EVER IS THE SAME SILENT DEATH
                 * clearerr() WAS ADDED TO FIX, ONE LEVEL UP. Only ENOSPC had a
                 * recovery; every other error just cleared the flag and tried
                 * the identical broken stream again on the next tick, for the
                 * rest of the session.
                 *
                 * Caught 2026-09-07: diag.log sat at exactly 31,982 bytes
                 * across every boot of a whole evening, failing on the FIRST
                 * write each time and never writing another byte - so the one
                 * log that survives a reboot was dead all day, which is
                 * precisely what this file exists to prevent.
                 *
                 * Escalate instead. Reopen first, since that is what recovers
                 * a stale or broken descriptor; only if that does not take does
                 * it drop a generation. */
                if (fail_streak == 3 || fail_streak == 9) {
                    ESP_LOGW(TAG, "flash-persist: reopening %s after %d failures",
                             DIAG_FLASH_PATH, fail_streak);
                    fclose(s_pf);
                    s_pf = fopen(DIAG_FLASH_PATH, "a");
                    if (s_pf) {
                        long p2 = ftell(s_pf);
                        s_pbytes = (p2 > 0) ? (size_t)p2 : 0;
                        break;                          /* try again next tick */
                    }
                    ESP_LOGW(TAG, "flash-persist: reopen failed (%s)", strerror(errno));
                    /* fall through to the rotate below with s_pf == NULL */
                }

                /* Out of space is not transient, and neither is a handle that
                 * will not reopen: drop the older generation so the next tick
                 * has somewhere to go, rather than waiting for room that
                 * nothing will free. */
                if (werr == ENOSPC || !s_pf || fail_streak >= 15) {
                    if (s_pf) fclose(s_pf);
                    /* ⛔ esp_spiffs_check() USED TO RUN HERE, BEFORE THE ROTATE,
                     * and it was a measured no-op 331 times out of 331. On a
                     * FULL filesystem the check has nowhere to write its
                     * repair, so every call printed the same unrepaired object
                     * at error level and changed nothing:
                     *
                     *   E SPIFFS: CHECK: type:PAGE, report:DELETE BAD FILE, 8003:0
                     *
                     * - 331 identical lines across one capture, 245 of them at
                     * runtime, one per ENOSPC rotation. It also scans the whole
                     * partition each time, on the task that is trying to write.
                     *
                     * Free the space FIRST, then collect. gc() is the call that
                     * reclaims a deleted generation's blocks; check() repairs
                     * consistency and belongs at mount, where adif_log_init()
                     * already runs it with room to work. */
                    /* T138: the LONGEST cache-off stretch in this file - an
                     * unlink of a whole generation, a rename, then a garbage
                     * collect over the partition. If the hardware watchdog
                     * ever takes the board here, this is the name that will
                     * come back. */
                    panic_hook_crumb_enter("spiffs:rotate-full");
                    remove(DIAG_FLASH_PATH_0);
                    rename(DIAG_FLASH_PATH, DIAG_FLASH_PATH_0);
                    esp_spiffs_gc("storage", DIAG_GC_REQUEST);
                    panic_hook_crumb_exit();
                    s_pf = fopen(DIAG_FLASH_PATH, "w");
                    s_pbytes = 0;
                    fail_streak = 0;
                    if (!s_pf) {
                        ESP_LOGE(TAG, "flash-persist: rotate-on-full failed (%s) - "
                                      "giving up; /api/log/saved will be stale",
                                 strerror(errno));
                        spiffs_guard_give();
                        vTaskDelete(NULL);
                        return;
                    }
                    ESP_LOGW(TAG, "flash-persist: rotated to free space");
                    break;
                }
                break;                                  // retry on the next tick
            }
            fail_streak = 0;
            s_flash_cursor = next;
            s_pbytes += got;
            wrote = true;
            if (s_pbytes >= DIAG_FLASH_MAX) {              // rotate: keep one generation
                fclose(s_pf);
                panic_hook_crumb_enter("spiffs:rotate-cap");
                remove(DIAG_FLASH_PATH_0);
                rename(DIAG_FLASH_PATH, DIAG_FLASH_PATH_0);
                /* Collect the generation we just dropped. SPIFFS only garbage-
                 * collects when it needs a page and only for
                 * CONFIG_SPIFFS_GC_MAX_RUNS attempts, so without this the
                 * deleted pages stay counted as used until a write FAILS - and
                 * that failure is the ENOSPC path below, which is what the 251
                 * measured early rotations were. Right after a rename is the
                 * cheap moment: whole blocks have just become free. */
                esp_spiffs_gc("storage", DIAG_GC_REQUEST);
                panic_hook_crumb_exit();
                s_pf = fopen(DIAG_FLASH_PATH, "w");
                /* This rotation was SILENT until 2026-10-12, which is why the
                 * capture could only count the ENOSPC ones. Saying which of
                 * the two happened is the instrument for the budget change. */
                ESP_LOGI(TAG, "flash-persist: rotated at the %u KB cap",
                         (unsigned)(DIAG_FLASH_MAX / 1024));
                s_pbytes = 0;
                if (!s_pf) {
                    ESP_LOGW(TAG, "flash-persist: reopen after rotate failed (%s)", strerror(errno));
                    spiffs_guard_give();
                    vTaskDelete(NULL);
                    return;
                }
            }
        }
        if (wrote) {                                    // commit to flash
            /* fsync()'s return is the only report of a full SPIFFS: on failure
             * SPIFFS discards its cached last page and nothing else says so
             * (util/file_commit.h). The cursor has already moved past those
             * bytes, so they are gone from the flash copy - say so. The next
             * tick's fwrite then meets the same full partition and takes the
             * ENOSPC rotation above. */
            errno = 0;
            if (fflush(s_pf) != 0 || fsync(fileno(s_pf)) != 0) {
                int cerr = errno;
                clearerr(s_pf);
                ESP_LOGW(TAG, "flash-persist: commit failed (errno %d, %s) - "
                              "the last tick's bytes are not on flash",
                         cerr, cerr ? strerror(cerr) : "no errno set");
            }
        }
        spiffs_guard_give();
        vTaskDelay(pdMS_TO_TICKS(DIAG_FLASH_FLUSH_MS));
    }
}

bool diag_log_persist_drop(void)
{
    spiffs_guard_take();
    if (s_pf) { fclose(s_pf); s_pf = NULL; }
    remove(DIAG_FLASH_PATH_0);
    remove(DIAG_FLASH_PATH);
    s_pf = fopen(DIAG_FLASH_PATH, "w");
    s_pbytes = 0;
    spiffs_guard_give();
    ESP_LOGW(TAG, "flash-persist: both generations dropped to make room for the QSO log");
    return true;
}

void diag_log_persist_start(void)
{
    // 4096 -> 7168: a qmx_settings_t local in this file, generous not
    // incremental - see sd_archive.c's comment for why.
    psram_task_create(diag_persist_task, "diag_persist", 9216, NULL, 2, tskNO_AFFINITY);
}

const char *diag_log_persist_path(void)
{
    return DIAG_FLASH_PATH;
}

const char *diag_log_persist_path_rotated(void)
{
    return DIAG_FLASH_PATH_0;
}
