// FT8 grey-list - see ft8_greylist.h. Small fixed table, mutex-protected
// (written from the decode task's timeout path, read from the LVGL render
// and the pickers). RAM-only by design: reboot = clean slate.

#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "ft8_greylist.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "ft8_grey";

#define GREY_MAX        24   // distinct calls tracked (fail counts + listed)
#define GREY_FAIL_LIMIT 2    // pounce timeouts before a station is listed

typedef struct {
    char    call[12];
    uint8_t fails;
    bool    forced;   // listed by the operator's Skip button, not by timeouts
} grey_entry_t;

static EXT_RAM_BSS_ATTR grey_entry_t      s_tbl[GREY_MAX];
static int               s_count = 0;
static SemaphoreHandle_t s_lock;

// Created lazily because there is no greylist_init() to hang it off, which
// leaves two hazards this guards against (#154):
//
//  - The create can FAIL under memory pressure, and xSemaphoreTake(NULL, t) is
//    not a failed take, it is an immediate abort(). Every caller therefore
//    re-checks s_lock after calling this, exactly as the pickers already did.
//  - The pickers run on taskLVGL and the timeout notes come from the decode
//    task, so an unprotected first call could have BOTH create a mutex, with
//    the second overwriting the first: two tasks each holding a different
//    mutex, i.e. no mutual exclusion at all, plus a leak. The spinlock makes
//    the check-and-create atomic; it is taken once in the life of the table.
static portMUX_TYPE s_lock_mux = portMUX_INITIALIZER_UNLOCKED;

static void ensure_lock(void)
{
    if (s_lock) return;
    portENTER_CRITICAL(&s_lock_mux);
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    portEXIT_CRITICAL(&s_lock_mux);
}

// Slot for `call`, inserting it if new. Recycles the oldest on a full table,
// exactly as note_timeout did before this was factored out of it.
static int find_or_add_locked(const char *call)
{
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_tbl[i].call, call) == 0) return i;
    }
    int i;
    if (s_count < GREY_MAX) {
        i = s_count++;
    } else {
        memmove(&s_tbl[0], &s_tbl[1], sizeof(s_tbl[0]) * (GREY_MAX - 1));
        i = GREY_MAX - 1;
    }
    memset(&s_tbl[i], 0, sizeof(s_tbl[i]));
    strncpy(s_tbl[i].call, call, sizeof(s_tbl[i].call) - 1);
    return i;
}

static int find_locked(const char *call)
{
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_tbl[i].call, call) == 0) return i;
    }
    return -1;
}

void ft8_greylist_note_timeout(const char *call)
{
    if (!call || !call[0]) return;
    ensure_lock();
    if (!s_lock) return;   // create failed - a missed grey-list note, not a reboot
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
    int i = find_or_add_locked(call);
    if (s_tbl[i].fails < 255) s_tbl[i].fails++;
    uint8_t fails = s_tbl[i].fails;
    if (s_lock) xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "%s pounce timeout #%u%s", call, (unsigned)fails,
             fails >= GREY_FAIL_LIMIT ? " - grey-listed" : "");
}

bool ft8_greylist_contains(const char *call)
{
    if (!call || !call[0] || !s_lock) return false;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    int i = find_locked(call);
    bool listed = (i >= 0 && s_tbl[i].fails >= GREY_FAIL_LIMIT);
    if (s_lock) xSemaphoreGive(s_lock);
    return listed;
}

void ft8_greylist_skip_now(const char *call)
{
    if (!call || !call[0]) return;
    ensure_lock();
    if (!s_lock) return;   // see note_timeout: a missing mutex fails safe, unlocked
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    int i = find_or_add_locked(call);
    /* Straight to the limit, not +1. The operator pressed Skip; making them
     * press it twice because the table counts timeouts would be the button
     * doing nothing the first time, which is how the Pause button first read. */
    if (s_tbl[i].fails < GREY_FAIL_LIMIT) s_tbl[i].fails = GREY_FAIL_LIMIT;
    s_tbl[i].forced = true;
    if (s_lock) xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "%s skipped by the operator - grey-listed (forced)", call);
}

bool ft8_greylist_skipped_by_hand(const char *call)
{
    if (!call || !call[0] || !s_lock) return false;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    int i = find_locked(call);
    bool forced = (i >= 0 && s_tbl[i].forced);
    if (s_lock) xSemaphoreGive(s_lock);
    return forced;
}

void ft8_greylist_clear(const char *call)
{
    if (!call || !call[0] || !s_lock) return;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    int i = find_locked(call);
    if (i >= 0) {
        memmove(&s_tbl[i], &s_tbl[i + 1], sizeof(s_tbl[0]) * (s_count - i - 1));
        s_count--;
    }
    if (s_lock) xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "%s cleared from grey-list", call);
}

// Snapshot the listed calls for the web UI's viewer - the toggle existed there
// with no way to see WHO was being skipped, which made "why is it ignoring that
// station?" undiagnosable from another room. Returns entries actually LISTED
// (i.e. being skipped), not ones merely carrying a first strike.
/* ⭐ ONLY THE ONES THE OPERATOR SKIPPED BY HAND, newest first.
 *
 * Randy N4OPI, 2026-10-22: "a list of skipped stations with the ability to
 * clear it at the bottom of the screen is a nice touch."
 *
 * ⛔ DELIBERATELY NOT ft8_greylist_get_all(). That returns stations the
 * software set aside after repeated timeouts, which is a different list with
 * a different meaning: one is "this station cannot hear me", the other is "I
 * decided against this station". Mixing them would make the Clear button
 * ambiguous - clearing a deaf station is a retry, clearing a skip is changing
 * your mind - and would show the operator entries he never made.
 *
 * Newest first because the one most likely to be cleared is the one just
 * added, usually a skip made by mistake.
 */
int ft8_greylist_get_skipped(char out[][12], int max)
{
    ensure_lock();
    if (!out || max <= 0 || !s_lock) return 0;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) return 0;
    int n = 0;
    for (int i = s_count - 1; i >= 0 && n < max; i--) {
        if (s_tbl[i].forced) {
            snprintf(out[n], 12, "%.11s", s_tbl[i].call);
            n++;
        }
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

/* Drop every hand skip, leaving timeout entries alone - the Clear button next
 * to the list above, and the same asymmetry for the same reason. */
void ft8_greylist_clear_skipped(void)
{
    ensure_lock();
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) return;
    int w = 0;
    for (int i = 0; i < s_count; i++) {
        if (s_tbl[i].forced) continue;      /* drop it */
        if (w != i) s_tbl[w] = s_tbl[i];
        w++;
    }
    s_count = w;
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "operator cleared the skip list (%d entries remain)", w);
}

/* ⛔⛔ BUG FOUND 2026-11-06 (Randy N4OPI): this used to return every entry
 * with fails >= GREY_FAIL_LIMIT, with NO check of `forced` - but
 * ft8_greylist_skip_now() sets fails STRAIGHT TO the limit on a hand skip
 * (see its own comment), so every station the operator skipped by hand also
 * passed this filter. The web viewer's own comment, right next to where this
 * is called (webserver.c, building "greylist"), already says the intent:
 * "showing him entries he never made ... would be a different feature
 * wearing the same label" - the code just never implemented it. The result
 * was the two lines on the web page ALWAYS showing the same calls for hours,
 * because nothing had reached the limit any other way, and "Grey-listed
 * (skipped by auto pickers)" read as a confusing mirror of "Skipped by you".
 * Now excludes `forced`, so this is genuinely auto-listed-only, matching
 * the label and the already-documented intent. */
int ft8_greylist_get_all(char out[][12], int max)
{
    ensure_lock();
    if (!out || max <= 0 || !s_lock) return 0;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) return 0;
    int n = 0;
    for (int i = 0; i < s_count && n < max; i++) {
        if (s_tbl[i].fails >= GREY_FAIL_LIMIT && !s_tbl[i].forced) {
            snprintf(out[n], 12, "%.11s", s_tbl[i].call);
            n++;
        }
    }
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

/* Drop every AUTO (timeout) entry, leaving hand skips alone - the inverse of
 * ft8_greylist_clear_skipped(), and the scoped clear the web "Grey-listed"
 * line needs now that get_all() above is auto-only: before this existed, its
 * Clear button went through greylist_clear_all() and wiped hand skips too -
 * the same "also clears Skipped by you" Randy N4OPI reported. */
void ft8_greylist_clear_auto(void)
{
    ensure_lock();
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) return;
    int w = 0;
    for (int i = 0; i < s_count; i++) {
        if (!s_tbl[i].forced) continue;      /* drop it (auto/timeout entry) */
        if (w != i) s_tbl[w] = s_tbl[i];
        w++;
    }
    s_count = w;
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "auto grey-list cleared (%d hand-skip entries remain)", w);
}
