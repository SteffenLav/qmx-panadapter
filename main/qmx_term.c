#include "qmx_term.h"
#include "qmx_term_tx_rows.h"

#include "usb/cdc_acm_host.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "util/psram_task.h"
#include "cat.h"          /* cat_request_iq_reassert - see close_locked */
#include "ui.h"           /* ui_flat_mode_reset                        */
#include <string.h>
#include <stdio.h>

static const char *TAG = "qmx_term";

/* The QMX's second CDC function. Measured on hardware, and NOT guessable: the
 * audio function occupies interfaces 2-4, so the second serial port starts at 5
 * rather than at 1. An earlier probe assumed the CDC functions were contiguous,
 * stopped at the first gap, and reported a two-port radio as having one. */
#define QMX_TERM_INTERFACE 5

/* Same radio, same identifiers as cat.c - kept local rather than exported so the
 * CAT layer's own copies stay private to it. */
#define QMX_VID       0x0483
#define QMX_PID       0xA34C
#define QMX_TERM_BAUD 38400

/* Close the session if nobody has touched it for this long.
 *
 * This is a SAFETY property, not tidiness. The operator's browser can close its
 * tab, lose WiFi, or go flat at any moment, and a session abandoned that way
 * would leave the radio sitting in terminal applications mode with nothing left
 * to walk it out. The watchdog is the only thing that guarantees the exit the
 * QMX manual insists on. Two minutes is longer than anyone reads one menu for,
 * and every screen poll counts as activity - so it only fires when the far end
 * really has gone away. */
#define QMX_TERM_IDLE_MS 120000

/* Opening the second port is retried before the failure is blamed on the radio's
 * serial-port setting (#198). Deliberately short: a radio that only has one port
 * fails all of these in ~0.6 s, which is not a delay anyone notices, while a
 * device still finishing an enumeration usually needs only one more try. */
#define QMX_TERM_OPEN_ATTEMPTS  4
#define QMX_TERM_OPEN_RETRY_MS  200

/* Where the dial was when the session opened, so it can be put back (#261,
 * Randy N4OPI). He reproduced it precisely: Hardware Tests > Diagnostics, then
 * leave the menus, and the radio is on 160 m whatever band it started on. The
 * menus are not isolated from anything - that is the same lesson as the IQ-mode
 * re-assert below, one layer up: this session changes radio state that has
 * nothing to do with what the operator went in to look at.
 *
 * Mode is stored as the STRING cat reports, because cat_request_mode() takes the
 * same spelling back - no enum in the middle to get out of step. */
static uint32_t          s_pre_freq_hz;
static char              s_pre_mode[12];

static cdc_acm_dev_hdl_t s_dev;
static ansi_term_t      *s_scr;          /* PSRAM: ~4 KB of cells */
static bool              s_open;
static int64_t           s_last_activity_us;
static volatile int64_t  s_last_rx_us;
static TaskHandle_t      s_idle_task;

/* Two locks, deliberately.
 *
 * s_lock covers the SESSION (open/close/key) and is held across the blocking
 * CDC writes. s_scr_lock covers only the screen model, and is what the driver's
 * RX callback takes to feed bytes in. They are separate because a single lock
 * would mean a 300 ms blocking TX stalls the CDC driver task that is trying to
 * deliver the reply to that very write. Nothing ever holds both at once - the
 * screen reads inside exit_terminal_mode() take s_scr_lock and give it straight
 * back before any byte goes out. */
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_scr_lock;

static void ensure_locks(void)
{
    if (!s_lock)     s_lock     = xSemaphoreCreateMutex();
    if (!s_scr_lock) s_scr_lock = xSemaphoreCreateMutex();
}

/* Runs on the CDC driver's own client task.
 *
 * ⛔ IT MUST NEVER BLOCK, and the timeout below is zero for a reason that cost a
 * device reboot to find. That task is also what reaps flushed URBs during
 * cdc_acm_host_close(), and `usb_host_interface_release()` allows it exactly
 * vTaskDelay(10) to do so - which at this project's CONFIG_FREERTOS_HZ=1000 is
 * 10 MILLISECONDS, not the 100 ms the vendor comment reads like. An earlier
 * version waited up to 200 ms here for the screen lock; during the exit walk the
 * radio repaints after every keystroke, so the callback was in flight when close
 * ran, the URB was never reaped, release returned ESP_ERR_INVALID_STATE, and the
 * driver's own ESP_ERROR_CHECK called abort(). Serial-captured, cdc_acm_host.c
 * line 717.
 *
 * Dropping a chunk when the lock is momentarily held is harmless: readers hold
 * it for microseconds, and the QMX repaints the whole screen on every keystroke
 * anyway, so anything missed is overwritten within one key. */
/* Per-session RX record, for the log (2026-11-30). The menus fault Randy N4OPI
 * reported could not be explained from the screen model alone: "all 24 rows
 * blank" says nothing about whether the radio sent nothing, sent a clear-screen,
 * or sent a menu we dropped. Written only by on_rx; read racily by the log
 * lines, which is fine for a log. */
static uint32_t s_rx_bytes, s_rx_chunks, s_rx_dropped, s_rx_dropped_bytes;
static uint8_t  s_rx_tail[160];
static uint32_t s_rx_tail_n;           /* total bytes ever put in the tail ring */
/* The screen has shown something in THIS session. The radio clears the whole
 * screen when its own "Exit terminal" is used (measured 2026-11-30, seq +1, all
 * rows blank), so blank-after-drawn means the operator already left the menus. */
static volatile bool s_drawn;
/* The last close could not confirm that the radio left its menus. Cleared by
 * the next close that does. Read by the IQ banner (ui.c) to name the cause. */
static volatile bool s_left_in_menus;

static bool screen_has_text_locked(void)
{
    for (int r = 0; r < ANSI_ROWS; r++)
        for (int c = 0; c < ANSI_COLS; c++) {
            char ch = s_scr->cell[r][c].ch;
            if (ch && ch != ' ') return true;
        }
    return false;
}

static bool on_rx(const uint8_t *data, size_t len, void *arg)
{
    (void)arg;
    s_last_rx_us = esp_timer_get_time();
    s_rx_bytes += len;
    s_rx_chunks++;
    for (size_t i = 0; i < len; i++) s_rx_tail[(s_rx_tail_n++) % sizeof(s_rx_tail)] = data[i];
    if (s_scr && s_scr_lock && xSemaphoreTake(s_scr_lock, 0) == pdTRUE) {
        ansi_term_feed(s_scr, data, len);
        if (!s_drawn && screen_has_text_locked()) s_drawn = true;
        xSemaphoreGive(s_scr_lock);
    } else {
        s_rx_dropped++;
        s_rx_dropped_bytes += len;
    }
    return true;
}

/* The last bytes the radio sent, escaped, so the log shows what it said. */
static void log_rx_tail(const char *why)
{
    char out[4 * sizeof(s_rx_tail) + 1];
    size_t o = 0;
    uint32_t n = s_rx_tail_n < sizeof(s_rx_tail) ? s_rx_tail_n : sizeof(s_rx_tail);
    for (uint32_t i = s_rx_tail_n - n; i < s_rx_tail_n && o + 5 < sizeof(out); i++) {
        uint8_t b = s_rx_tail[i % sizeof(s_rx_tail)];
        if (b == 0x1b)                  { out[o++] = '^'; out[o++] = '['; }
        else if (b >= 0x20 && b < 0x7f) { out[o++] = (char)b; }
        else o += (size_t)snprintf(out + o, sizeof(out) - o, "<%02x>", b);
    }
    out[o] = '\0';
    ESP_LOGW(TAG, "rx (%s): %lu bytes in %lu chunks, %lu chunks (%lu bytes) not fed to the "
                  "screen, last %lu: %s", why, (unsigned long)s_rx_bytes,
             (unsigned long)s_rx_chunks, (unsigned long)s_rx_dropped,
             (unsigned long)s_rx_dropped_bytes, (unsigned long)n, out);
}

static bool tx(const char *s, int len)
{
    if (!s_dev) return false;
    return cdc_acm_host_data_tx_blocking(s_dev, (const uint8_t *)s, len, 300) == ESP_OK;
}

bool qmx_term_is_open(void) { return s_open; }
bool qmx_term_left_in_menus(void) { return s_left_in_menus; }

const ansi_term_t *qmx_term_lock_screen(void)
{
    if (!s_open || !s_scr || !s_scr_lock) return NULL;
    if (xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(300)) != pdTRUE) return NULL;
    if (!s_open) { xSemaphoreGive(s_scr_lock); return NULL; }
    s_last_activity_us = esp_timer_get_time();
    return s_scr;
}

void qmx_term_unlock_screen(void)
{
    if (s_scr_lock) xSemaphoreGive(s_scr_lock);
}

/* ---- screen queries, used by the exit walk. Caller must NOT hold s_scr_lock. */

/* Find the row whose text contains `needle`, or -1. */
static int find_row(const char *needle)
{
    int found = -1;
    if (!s_scr || xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(300)) != pdTRUE) return -1;
    char line[ANSI_COLS + 1];
    for (int r = 0; r < ANSI_ROWS && found < 0; r++) {
        ansi_term_row_text(s_scr, r, line);
        if (strstr(line, needle)) found = r;
    }
    xSemaphoreGive(s_scr_lock);
    return found;
}

/* Log what the terminal screen holds, for an exit that cannot find its row.
 * Randy N4OPI 2026-11-29 15:02: "no 'Exit terminal' row visible" on all 12
 * tries, while on the operator's radio the same exit works first time - and
 * find_row() says -1 for three different reasons (no screen, lock busy, text
 * absent), so the log could not say which. Non-empty rows only, trimmed. */
static void dump_screen(const char *why)
{
    if (!s_scr) { ESP_LOGW(TAG, "screen dump (%s): no screen buffer", why); return; }
    if (xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(300)) != pdTRUE) {
        ESP_LOGW(TAG, "screen dump (%s): screen lock busy for 300 ms", why);
        return;
    }
    char line[ANSI_COLS + 1];
    int shown = 0;
    for (int r = 0; r < ANSI_ROWS; r++) {
        ansi_term_row_text(s_scr, r, line);
        int e = (int)strlen(line);
        while (e > 0 && line[e - 1] == ' ') line[--e] = '\0';
        if (!e) continue;
        ESP_LOGW(TAG, "screen dump (%s): row %2d |%s|", why, r, line);
        shown++;
    }
    xSemaphoreGive(s_scr_lock);
    if (!shown) ESP_LOGW(TAG, "screen dump (%s): all %d rows blank", why, ANSI_ROWS);
}

/* The row currently drawn in reverse video that is the SELECTED MENU ITEM, or -1.
 *
 * Reverse video marks more than the selection: every open box's TITLE is reverse
 * too, drawn into its top border. The discriminator is the border itself - a
 * title's row contains the box's "+-" corner/edge characters, an item's row does
 * not. Measured in a nested menu, which is the case that matters:
 *
 *   row 1  '+---Main menu------+'      reverse "Main menu"      <- title
 *   row 2  '|+---Configuration--+'     reverse "Configuration"  <- title
 *   row 5  '|  CW              |'      reverse " CW "           <- THE SELECTION
 *
 * ⛔ The first version skipped rows 0-1 instead, on the strength of the MAIN
 * menu, where the only title is on row 1. That is wrong the moment a submenu
 * opens, because the nested box puts its title on row 2 - so this returned the
 * submenu's title and the exit walk would have chased it. It never bit only
 * because the exit backed out with Ctrl-Q first (now back_to_main_menu(), one
 * level per Ctrl-Q, checked on screen). Do not reintroduce a row-number rule;
 * the border test holds at any depth. */
static bool row_is_box_border(int r)
{
    for (int c = 0; c + 1 < ANSI_COLS; c++) {
        if (s_scr->cell[r][c].ch == '+' &&
            (s_scr->cell[r][c + 1].ch == '-' || (c > 0 && s_scr->cell[r][c - 1].ch == '-')))
            return true;
    }
    return false;
}

static int find_selected_row(void)
{
    int found = -1;
    if (!s_scr || xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(300)) != pdTRUE) return -1;
    for (int r = 0; r < ANSI_ROWS && found < 0; r++) {
        if (row_is_box_border(r)) continue;          /* a title, not the selection */
        for (int c = 0; c < ANSI_COLS; c++) {
            if (s_scr->cell[r][c].reverse && s_scr->cell[r][c].ch != ' ') { found = r; break; }
        }
    }
    xSemaphoreGive(s_scr_lock);
    return found;
}

/* True when no cell on the screen holds text. */
static bool screen_blank(void)
{
    if (!s_scr || xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(300)) != pdTRUE) return false;
    bool blank = !screen_has_text_locked();
    xSemaphoreGive(s_scr_lock);
    return blank;
}

/* Wait for the radio's answer to a key to finish: bytes arrived after `since`
 * and then nothing for 300 ms. Returns whether anything arrived at all within
 * max_ms.
 *
 * ⛔ 300, not 120 (measured 2026-11-30): the radio repaints a menu in two
 * stages - the empty box first, then the items - and a 120 ms quiet window
 * ended BETWEEN them. The exit walk then read a main menu with no "Exit
 * terminal" row, gave up, and left the radio in its menu. The old fixed 150 ms
 * delay had the same race, which is how Randy N4OPI's radio was left in its
 * menus for the next open's CR to land on. */
static bool wait_settle(int64_t since, int max_ms)
{
    int64_t end = since + (int64_t)max_ms * 1000;
    for (;;) {
        int64_t now = esp_timer_get_time();
        if (s_last_rx_us > since && now - s_last_rx_us > 300000) return true;
        if (now > end) return s_last_rx_us > since;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/* Send one key and wait for the repaint. */
static bool key_settle(const char *k, int len, int max_ms)
{
    int64_t t = esp_timer_get_time();
    if (!tx(k, len)) return false;
    return wait_settle(t, max_ms);
}

/* The MAIN menu is on screen: exactly one box title (the main menu's own) and
 * the "Exit terminal" row. Only the main menu has that row, and a stale copy
 * of it can show under a short submenu - so the title count is checked too. */
/* Open boxes on screen = reverse-video titles in a border row. 1 = the main
 * menu alone, 2+ = a submenu cascade, -1 = screen lock busy. */
static int box_title_count(void)
{
    if (!s_scr || xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(300)) != pdTRUE) return -1;
    int titles = 0;
    for (int r = 0; r < ANSI_ROWS; r++) {
        bool rev = false;
        for (int c = 0; c < ANSI_COLS && !rev; c++)
            rev = s_scr->cell[r][c].reverse && s_scr->cell[r][c].ch != ' ';
        if (rev && row_is_box_border(r)) titles++;   /* reads s_scr; lock held */
    }
    xSemaphoreGive(s_scr_lock);
    return titles;
}

static bool at_main_menu(void)
{
    if (find_row("Exit terminal") < 0) return false;
    return box_title_count() == 1;
}

/* Back out to the main menu, one Ctrl-Q per level (measured 2026-11-30: one
 * Ctrl-Q leaves ONE level, not all of them as the old comment here said). No
 * Ctrl-Q is sent at the main menu itself - what the radio does with one there
 * was never measured, and the old exit sent three blind ones every time. */
static bool back_to_main_menu(void)
{
    for (int i = 0; i < 5; i++) {
        if (at_main_menu()) return true;
        /* ONE box title and no items yet is a repaint in progress: wait.
         *
         * ⛔ Count the titles - do not test for missing main-menu items. That
         * was the old rule ("Main menu" shown, "Configuration" and "Exit
         * terminal" not), and a submenu cascade matches it too: the nested
         * boxes are drawn OVER the main menu's items, while its title on row 1
         * stays. bench1 2026-11-30, closed from System > System config > GPS &
         * Ser. ports: 3 titles on screen, five "still being drawn" waits, no
         * Ctrl-Q sent, radio left in its menus. */
        int titles = box_title_count();
        if (titles <= 1) {
            ESP_LOGI(TAG, "menus: main menu still being drawn - waiting");
            wait_settle(esp_timer_get_time() - 1, 1000);
            continue;
        }
        ESP_LOGI(TAG, "menus: %d boxes open - Ctrl-Q (%d)", titles, i + 1);
        key_settle("\x11", 1, 1500);
    }
    return at_main_menu();
}

/* Leave terminal mode the way the radio wants: select "Exit terminal" and press
 * Enter. Caller holds s_lock.
 *
 * ⛔ 2026-11-30, measured on the operator's QMX+ after Randy N4OPI's report:
 * the old version could not tell "the operator already left" from "not drawn
 * yet". The radio CLEARS the screen on its own Exit terminal, so the old walk
 * saw a blank screen, sent 15 blind Ctrl-Q and arrow keys, and sometimes left
 * the radio IN its menus. The next session's opening CR was then a blind Enter
 * on whatever was selected - it walked the radio to System config > TCXO
 * frequency, and from "Hardware tests" the same Enter can start a transmit
 * test. This version sends nothing it has not first seen the screen for.
 *
 * Returns true when the radio is known to be out of its menus. False means it
 * may still be in them - and then it does not answer CAT, so the IQ check after
 * the close fails and the IQ banner goes up (Randy N4OPI's capture 2026-11-30:
 * exit gave up 07:26:46, Q9 unanswered from then on). The banner names that
 * cause instead of the IQ Mode setting - see qmx_term_left_in_menus(). */
static bool exit_terminal_mode(void)
{
    if (screen_blank()) {
        if (s_drawn) {
            ESP_LOGI(TAG, "exit: the screen was cleared after the menu was shown - the "
                          "radio already left its menus (its own Exit terminal); nothing sent");
            return true;
        }
        /* Never drawn: the radio is in terminal mode with an empty screen, and a
         * CR is what draws the menu there (measured; Randy: "have to hit enter
         * for the menu to pop up"). Nothing is selected yet, so this is not an
         * Enter on an item. */
        ESP_LOGW(TAG, "exit: the menu was never drawn - one CR to draw it");
        key_settle("\r", 1, 800);
        if (screen_blank()) {
            log_rx_tail("exit, still blank");
            ESP_LOGW(TAG, "exit: the radio drew nothing after a CR - nothing more sent");
            return false;
        }
    }
    if (!back_to_main_menu()) {
        dump_screen("exit, not at the main menu");
        log_rx_tail("exit, not at the main menu");
        ESP_LOGW(TAG, "exit: could not get back to the main menu - nothing more sent. "
                      "Leave the menus from the radio's front panel or a terminal.");
        return false;
    }
    for (int attempt = 0; attempt < 8; attempt++) {
        int target = find_row("Exit terminal");
        int sel    = find_selected_row();
        if (target >= 0 && sel == target) {
            key_settle("\r", 1, 800);              /* select it */
            if (screen_blank()) {
                ESP_LOGI(TAG, "terminal exited cleanly - the radio cleared its screen and is "
                              "back on CAT commands");
                return true;
            }
            dump_screen("exit, Enter on Exit terminal did not clear");
            log_rx_tail("exit, Enter on Exit terminal did not clear");
            return false;
        }
        ESP_LOGI(TAG, "exit walk: selected row %d, Exit terminal on row %d", sel, target);
        if (target < 0 || sel < 0) {
            /* A repaint still in progress - wait, send nothing. */
            wait_settle(esp_timer_get_time() - 1, 1000);
            continue;
        }
        /* One key at a time so a wrapping menu cannot run away from us. */
        key_settle(sel < target ? "\x1b[B" : "\x1b[A", 3, 1500);
    }
    dump_screen("exit, gave up");
    log_rx_tail("exit, gave up");
    ESP_LOGW(TAG, "exit: could not select 'Exit terminal' - the radio may still be "
                  "in terminal mode on port 2 (Randy N4OPI 2026-11-30: Q9 then went unanswered for hours)");
    return false;
}

/* ---- session ---- */

/* Wait for the radio to stop sending before tearing the port down.
 *
 * The exit walk ends with a keystroke, and the QMX answers every keystroke with
 * a repaint. Closing into the middle of that is what leaves a URB in flight when
 * usb_host_interface_release() checks - see the note on on_rx(). This does not
 * make the driver's 10 ms window bigger; it makes sure we are not asking for it
 * at the one moment it cannot be met. */
static void wait_for_quiet(void)
{
    const int64_t QUIET_US = 250000;   /* no bytes for this long = settled */
    int64_t deadline = esp_timer_get_time() + 2000000;
    while (esp_timer_get_time() < deadline) {
        if (esp_timer_get_time() - s_last_rx_us > QUIET_US) return;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    ESP_LOGW(TAG, "port still busy after 2 s - closing anyway");
}

/* The port IS closed when a session ends, and that matters: holding a second
 * CDC interface claimed across a QMX power cycle abort()s in IDF's hub layer
 * ("dev_tree_node_dev_gone(NULL, 0)", hub.c:435). Keeping it open was tried and
 * traded one crash for a worse one, since power-cycling the radio is routine.
 *
 * The close itself is only safe because of the standing patch
 * tools/patches/apply_cdc_acm_close_tolerant.ps1 - stock cdc_acm_host_close()
 * feeds usb_host_interface_release() into ESP_ERROR_CHECK, and that returns
 * ESP_ERR_INVALID_STATE whenever an endpoint still has a URB in flight. If this
 * ever starts abort()ing again at cdc_acm_host.c:717, that patch is missing:
 * managed_components/ is git-ignored and wiped by fullclean. */
static void close_locked(void)
{
    if (!s_open) return;
    s_left_in_menus = !exit_terminal_mode();
    wait_for_quiet();
    if (s_scr_lock && xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(500)) == pdTRUE) {
        s_open = false;                 /* under the screen lock, so a reader in
                                           flight cannot see a closed session */
        xSemaphoreGive(s_scr_lock);
    } else {
        s_open = false;
    }
    if (s_dev) { cdc_acm_host_close(s_dev); s_dev = NULL; }

    /* ⭐ Hand the radio back the way the operator-pause resume does, because a
     * terminal session IS a trip through the radio's own menus and has the same
     * two after-effects (#175, Roy KI0ER):
     *
     *   "when I exit the QMX menu on the Tab5 after changing my sidetone volume,
     *    I still need to select 'Let me use the QMX menus' followed immediately by
     *    'Done - Tab5 takes over' in order to clear the waterfall back to its
     *    normal state because the waterfall starts doing the phantom thing."
     *
     * His workaround is literally this code path, which is what identified the
     * cause: resume re-runs the IQ handshake and re-seeds the flat floor, and a
     * terminal close did neither.
     *
     *   - Q9 (IQ mode) is SESSION state on the QMX and a menu visit can drop it.
     *     The radio then keeps streaming audio at full rate while it is no longer
     *     I/Q, so CAT answers normally and the spectrum is wrong - exactly the
     *     shape of the symptom. Queued for the poll task, which owns the pipe.
     *   - Anything changed in there (sidetone, RF gain, a band setting) moves the
     *     noise floor the panadapter is calibrated against.
     *
     * Both are free when nothing changed: the handshake is a no-op if IQ was
     * already on, and a floor re-seed costs one frame. ui_flat_mode_reset() only
     * touches two statics plus the waterfall floor - no LVGL objects - so it is
     * safe from this task without the display lock. */
    cat_request_iq_reassert();
    ui_flat_mode_reset();

    /* Put the dial back where it was (#261, Randy N4OPI). The radio comes out of
     * its own menus on 160 m regardless of where it started, which on a remote
     * station is the difference between carrying on and having to find your way
     * back by hand.
     *
     * Only written when it actually MOVED, so a session that changed nothing
     * sends nothing. Both go through the poll task rather than being written
     * from here: the poll task owns the CDC pipe, and this runs on whichever
     * task closed the session (an HTTP worker, the idle watchdog, or the LVGL
     * task via the Tab5's own view). cat_set_frequency() is the exception - it
     * is already safe to call from any task and is what every other retune path
     * here uses.
     *
     * ⚠ KNOWN AND ACCEPTED: an operator who went into Band Config to change
     * band DELIBERATELY gets that undone. There is no way to tell the two apart
     * from out here, and Randy asked for the restore explicitly; the Tab5
     * already does exactly this across a panadapter<->FT8 switch, so it is the
     * consistent behaviour rather than a new idea. */
    uint32_t now_hz = cat_get_frequency();
    if (s_pre_freq_hz && now_hz && now_hz != s_pre_freq_hz) {
        ESP_LOGW(TAG, "the menus left the radio on %lu Hz - restoring %lu Hz",
                 (unsigned long)now_hz, (unsigned long)s_pre_freq_hz);
        cat_set_frequency_forced(s_pre_freq_hz);
        ui_update_frequency(s_pre_freq_hz);
    }
    if (s_pre_mode[0]) {
        const char *m = cat_get_mode_str();
        if (!m || strcmp(m, s_pre_mode) != 0) {
            ESP_LOGW(TAG, "the menus left the radio in %s - restoring %s",
                     (m && m[0]) ? m : "?", s_pre_mode);
            cat_request_mode(s_pre_mode);
        }
    }

    ESP_LOGI(TAG, "terminal session closed - IQ re-assert queued, flat floor re-seeded");
}

/* The QMX going away mid-session. Without this the handle is stale and the next
 * open() thinks a session is still up. cdc_acm_host requires the user to close
 * the device from here - it will not do it for us. */
static void on_cdc_event(const cdc_acm_host_dev_event_data_t *ev, void *arg)
{
    (void)arg;
    if (!ev || ev->type != CDC_ACM_HOST_DEVICE_DISCONNECTED) return;
    ESP_LOGW(TAG, "the radio disconnected with a terminal session open");
    s_open = false;
    if (s_dev) { cdc_acm_host_close(s_dev); s_dev = NULL; }
}

static void idle_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        if (!s_open) break;
        if ((esp_timer_get_time() - s_last_activity_us) / 1000 < QMX_TERM_IDLE_MS) continue;

        ESP_LOGW(TAG, "no activity for %d s - closing the terminal session so the "
                      "radio is not left in terminal mode", QMX_TERM_IDLE_MS / 1000);
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(5000)) == pdTRUE) {
            close_locked();
            xSemaphoreGive(s_lock);
        }
        break;
    }
    s_idle_task = NULL;
    psram_task_park();   /* park, not vTaskDelete: a PSRAM stack we own leaks on delete (2026-11-11, tools/check_psram_tasks.py) */
}

bool qmx_term_open(void)
{
    ensure_locks();
    if (!s_lock || !s_scr_lock) return false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(5000)) != pdTRUE) return false;

    if (s_open) { s_last_activity_us = esp_timer_get_time();
                  xSemaphoreGive(s_lock); return true; }

    if (!s_scr) {
        s_scr = heap_caps_malloc(sizeof(*s_scr), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_scr) {
            ESP_LOGE(TAG, "no PSRAM for the screen model");
            xSemaphoreGive(s_lock);
            return false;
        }
    }
    ansi_term_reset(s_scr);

    /* Snapshot the dial BEFORE the session touches anything. CAT keeps polling
     * interface 0 throughout a terminal session (measured - see the header), so
     * these are live values, not stale ones. */
    s_pre_freq_hz = cat_get_frequency();
    {
        const char *m = cat_get_mode_str();
        snprintf(s_pre_mode, sizeof(s_pre_mode), "%s", (m && m[0]) ? m : "");
    }

    const cdc_acm_host_device_config_t cfg = {
        .connection_timeout_ms = 1000,
        .out_buffer_size = 64,
        .in_buffer_size  = 512,
        .event_cb = on_cdc_event,
        .data_cb  = on_rx,
        .user_arg = NULL,
    };
    // RETRY BEFORE BLAMING THE RADIO'S CONFIGURATION (#198, Samuel W7STF).
    // He got "set the radio to two USB serial ports" once after swapping cables,
    // on a radio that was already set correctly. This open used to be one shot, and
    // ANY failure produced that wording - so a device still coming back up after a
    // re-enumeration was reported as a settings mistake, sending the operator into
    // the radio's menus to change something that was already right.
    //
    // The two cases genuinely differ in how they fail: a radio set to ONE serial
    // port has no interface 5 and will never have one, so it fails identically
    // every time; a device mid-enumeration fails now and succeeds a moment later.
    // Retrying is what separates them. Same shape as the IQ-mode handshake in cat.c
    // and the opening-CR retry below, both of which exist for the same reason.
    esp_err_t e = ESP_FAIL;
    for (int attempt = 0; attempt < QMX_TERM_OPEN_ATTEMPTS; attempt++) {
        if (attempt) vTaskDelay(pdMS_TO_TICKS(QMX_TERM_OPEN_RETRY_MS));
        e = cdc_acm_host_open(QMX_VID, QMX_PID, QMX_TERM_INTERFACE, &cfg, &s_dev);
        if (e == ESP_OK && s_dev) break;
        s_dev = NULL;
    }
    if (e != ESP_OK || !s_dev) {
        // Only name the setting when the radio is demonstrably THERE. CAT lives on
        // interface 0 of the same device, so a live CAT link proves it enumerated
        // and the missing interface really is a configuration matter. Without it we
        // cannot tell a one-port radio from an absent/rebooting one, and saying so
        // is better than guessing wrong in the direction of "go change your menus".
        if (cat_is_ready())
            ESP_LOGW(TAG, "port 2 (interface %d) would not open (0x%x) after %d tries - "
                          "radio USB serial ports = %d%s",
                     QMX_TERM_INTERFACE, e, QMX_TERM_OPEN_ATTEMPTS, cat_qmx_usb_serial_ports(),
                     cat_qmx_usb_serial_ports() == 2 ? " (set, not power-cycled since)" : "");
        else
            ESP_LOGW(TAG, "port 2 (interface %d) would not open (0x%x) after %d tries, "
                          "and CAT is not up either - the radio is not connected or is "
                          "still starting, so this is NOT a serial-port setting problem",
                     QMX_TERM_INTERFACE, e, QMX_TERM_OPEN_ATTEMPTS);
        s_dev = NULL;
        xSemaphoreGive(s_lock);
        return false;
    }
    const cdc_acm_line_coding_t lc = {
        .dwDTERate = QMX_TERM_BAUD, .bCharFormat = 0, .bParityType = 0, .bDataBits = 8,
    };
    cdc_acm_host_line_coding_set(s_dev, &lc);
    cdc_acm_host_set_control_line_state(s_dev, true, true);

    s_open = true;
    s_last_activity_us = esp_timer_get_time();
    s_drawn = false;
    s_rx_bytes = s_rx_chunks = s_rx_dropped = s_rx_dropped_bytes = 0;

    /* ⛔ NEVER SEND THE OPENING CR INTO A LIVE MENU (2026-11-30).
     *
     * A bare CR switches the radio from CAT-command mode into its menus (manual
     * 8.2). But when an earlier exit failed, the radio is STILL in its menus,
     * and then this CR is an Enter on whatever item is selected - and the old
     * retry sent up to three. Measured on the operator's QMX+: it walked to
     * System config > TCXO frequency, the place Randy N4OPI found his radio
     * "three levels in". From "Hardware tests" two such Enters can start a test
     * that transmits, and this path never went through the Enter guard.
     *
     * So probe first. Ctrl-Q backs out one level and a submenu answers it with
     * a repaint - but at the MAIN menu it draws nothing (measured: the probe
     * missed a live main menu and the CR opened "PC and CAT"). So if Ctrl-Q
     * draws nothing, Up is sent too: a live menu repaints for an arrow
     * (measured), and at the main menu it only moves the selection. CAT mode
     * and the empty-screen state below draw nothing for either. Ctrl-Q goes
     * first because an arrow inside a value editor could change the value. */
    vTaskDelay(pdMS_TO_TICKS(150));
    bool answered = false;
    int64_t probe_at = esp_timer_get_time();
    tx("\x11", 1);
    bool live = wait_settle(probe_at, 500) && !screen_blank();
    if (!live) {
        probe_at = esp_timer_get_time();
        tx("\x1b[A", 3);
        live = wait_settle(probe_at, 500) && !screen_blank();
    }
    if (live) {
        ESP_LOGW(TAG, "the radio was still in its menus from an earlier session - no "
                      "Enter sent; backing out to the main menu");
        answered = back_to_main_menu();
        if (!answered) {
            dump_screen("open, live menu");
            log_rx_tail("open, live menu");
        }
    } else {
        /* Not in a menu: the CR is safe, and it is retried, because it is not
         * always acted on. Measured 2026-11-30: after an exit, the first CR often
         * draws nothing, and the next one gets a reply that only CLEARS the
         * screen (2 screen updates, no menu) - a state where arrows and Ctrl-Q
         * draw nothing and only a further CR draws the menu (Randy: "you get
         * nothing and have to hit enter for the menu to pop up"). The old loop
         * stopped at ANY reply, so it stopped in exactly that state. Now the
         * test is the screen: retry only while it is still blank, and never
         * after a chunk was dropped, since then blank may not mean blank. */
        for (int attempt = 1; attempt <= 4 && !answered; attempt++) {
            uint32_t dropped = s_rx_dropped;
            int64_t sent_at = esp_timer_get_time();
            tx("\r", 1);
            bool reply = wait_settle(sent_at, 800);
            if (!screen_blank()) { answered = true; break; }
            ESP_LOGW(TAG, "opening CR %d/4: %s", attempt,
                     reply ? "the radio answered but drew no menu" : "no reply");
            if (reply) log_rx_tail("open, blank after CR");
            if (s_rx_dropped != dropped) {
                ESP_LOGW(TAG, "a reply chunk was dropped - not sending another CR blind");
                break;
            }
        }
    }
    if (answered) {
        /* ⭐ STEP OFF "Exit terminal" - a trap of our OWN making.
         *
         * The radio remembers the selected item between sessions, and the last
         * thing our close does is select "Exit terminal" and press Enter. So
         * every session after the first opens with that item highlighted, and
         * the operator's first Enter - the most natural key on a menu - drops
         * them straight back out. Measured: after open, the only selection was
         * row 7, ' Exit terminal  '.
         *
         * One Down wraps to the first item (measured: row 7 -> row 3), so the
         * operator arrives somewhere useful instead of one keypress from the
         * door. */
        int exit_row = find_row("Exit terminal");
        if (exit_row >= 0 && find_selected_row() == exit_row)
            key_settle("\x1b[B", 3, 600);
    } else if (live) {
        /* The menu IS drawn - the back-out failed. "screen is blank" was logged
         * here before, which was false (bench1 2026-11-30). */
        ESP_LOGW(TAG, "the radio is in a submenu that could not be backed out - "
                      "the operator gets it as it is; no Enter was sent");
    } else {
        log_rx_tail("open, no menu");
        ESP_LOGW(TAG, "the radio drew no menu - the port is open but the screen is blank");
    }

    /* Background housekeeping, and the strings it writes are literals rather
     * than stack buffers, so a PSRAM stack is safe here. */
    if (!s_idle_task) {
        psram_task_reap();   /* the last session's parked idle task */
        s_idle_task = psram_task_create_reapable(idle_task, "qmx_term_idle", 3072, NULL, 2,
                                        tskNO_AFFINITY);
    }
    ESP_LOGI(TAG, "terminal session open on interface %d", QMX_TERM_INTERFACE);
    xSemaphoreGive(s_lock);
    return true;
}

void qmx_term_close(void)
{
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(8000)) != pdTRUE) {
        ESP_LOGW(TAG, "close: session busy, not closing");
        return;
    }
    close_locked();
    xSemaphoreGive(s_lock);
}

/* ⛔ T65: WOULD PRESSING ENTER HERE KEY THE TRANSMITTER?
 *
 * Caller holds s_lock. Reads the selected row's text and asks
 * qmx_term_row_transmits(); see qmx_term_tx_rows.h for the list, where it came
 * from, and why this REFUSES instead of consulting the band guard.
 *
 * ⚠ A row this cannot read is ALLOWED. Refusing on an unreadable screen
 * would break every legitimate keypress whenever a repaint is mid-flight, and
 * the screen is read again on the next key. The gap is named in
 * check_tx_guard.py's output rather than left to be discovered.
 */
static bool enter_would_transmit(const char **why)
{
    if (why) *why = NULL;
    int sel = find_selected_row();
    if (sel < 0) return false;
    char line[ANSI_COLS + 1];
    if (!s_scr || xSemaphoreTake(s_scr_lock, pdMS_TO_TICKS(300)) != pdTRUE) return false;
    ansi_term_row_text(s_scr, sel, line);
    xSemaphoreGive(s_scr_lock);
    return qmx_term_row_transmits(line, why);
}

/* Is the Diagnostics screen up? Its "Transmitter" block is the heading the
 * manual names, and `t`/`p` there key the radio. */
static bool on_diagnostics_screen(void)
{
    return find_row("Transmitter") >= 0;
}

bool qmx_term_select(const char *label)
{
    if (!s_lock || !label || !label[0]) return false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(5000)) != pdTRUE) return false;

    bool ok = false;
    if (s_open) {
        s_last_activity_us = esp_timer_get_time();
        for (int attempt = 0; attempt < 24; attempt++) {
            int target = find_row(label);
            int sel    = find_selected_row();
            if (target < 0) {
                ESP_LOGW(TAG, "select: '%s' not on screen (attempt %d)", label, attempt);
                break;
            }
            if (sel == target) {
                /* ⛔ T65: the walk aims at a label WE chose, but the row
                 * under the selection is what the radio acts on - and this
                 * menu's siblings key the transmitter. Both are checked: the
                 * label because it is what we asked for, the screen because
                 * it is what the radio agrees with. */
                const char *why = NULL;
                if (qmx_term_row_transmits(label, &why) || enter_would_transmit(&why)) {
                    ESP_LOGW(TAG, "select: REFUSED '%s' - %s", label,
                             why ? why : "it can key the transmitter");
                    break;
                }
                tx("\r", 1);
                vTaskDelay(pdMS_TO_TICKS(400));   /* the radio repaints */
                ESP_LOGI(TAG, "select: '%s' entered", label);
                ok = true;
                break;
            }
            /* One key at a time, re-reading between, so a wrapping menu cannot
             * run away - and so we never press Enter on a row we did not aim
             * at. Several of this menu's items key the transmitter. */
            tx((sel < 0 || sel < target) ? "\x1b[B" : "\x1b[A", 3);
            vTaskDelay(pdMS_TO_TICKS(150));
        }
    }
    xSemaphoreGive(s_lock);
    return ok;
}

bool qmx_term_key_checked(const char *name, char *err, size_t err_len)
{
    if (err && err_len) err[0] = '\0';
    if (!s_lock || !name || !name[0]) return false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(3000)) != pdTRUE) return false;

    bool ok = false;
    if (s_open) {
        s_last_activity_us = esp_timer_get_time();
        /* ⛔ T65 - THE TWO WAYS A FORWARDED KEYSTROKE PUTS RF OUT.
         *
         * Enter on a Hardware-tests row (the sweeps, SSB Calibration, Test
         * ADC I/Q, PA mod. test, Virtual U3S), and `t`/`p` once the
         * Diagnostics screen is up - where the manual says the transmit is
         * "at the full PA voltage and there is no SWR protection". Both
         * arrive here from the browser and from the Tab5, and nothing
         * checked either of them. */
        const char *tx_why = NULL;
        if (!strcmp(name, "enter") && enter_would_transmit(&tx_why)) {
            ESP_LOGW(TAG, "key REFUSED: Enter on a row that transmits - %s",
                     tx_why ? tx_why : "");
            if (err && err_len) {
                snprintf(err, err_len, "Refused: %s",
                         tx_why ? tx_why : "that row can key the transmitter");
            }
            xSemaphoreGive(s_lock);
            return false;
        }
        if (name[1] == '\0' && on_diagnostics_screen() &&
            qmx_term_key_transmits_on_diagnostics(name[0], &tx_why)) {
            ESP_LOGW(TAG, "key REFUSED: '%s' on the Diagnostics screen - %s",
                     name, tx_why ? tx_why : "");
            if (err && err_len) {
                snprintf(err, err_len, "Refused: %s",
                         tx_why ? tx_why : "that key transmits");
            }
            xSemaphoreGive(s_lock);
            return false;
        }

        if      (!strcmp(name, "up"))     ok = tx("\x1b[A", 3);
        else if (!strcmp(name, "down"))   ok = tx("\x1b[B", 3);
        else if (!strcmp(name, "right"))  ok = tx("\x1b[C", 3);
        else if (!strcmp(name, "left"))   ok = tx("\x1b[D", 3);
        else if (!strcmp(name, "enter"))  ok = tx("\r", 1);
        else if (!strcmp(name, "esc"))    ok = tx("\x1b", 1);
        else if (!strcmp(name, "ctrl-q")) ok = tx("\x11", 1);
        /* ⭐ THE DELETE BYTE IS 0x7F, MEASURED ON THE RADIO - not 0x08.
         *
         * This was got wrong twice, so the evidence is written down rather than
         * the conclusion. Randy N4OPI answered the open question from PuTTY:
         * "landing in a numerical field puts the cursor at the right most digit,
         * Backspace deletes leftward and then you can type in the desired values,
         * Del does nothing." I read "Backspace" as 0x08, shipped 0x08 as the only
         * key and deleted 0x7F.
         *
         * PuTTY's Backspace sends 0x7F by default (its "Backspace key" option
         * defaults to Control-?), so his Backspace WAS 0x7F all along, and his
         * "Del does nothing" refers to PuTTY's Delete, which sends ESC[3~.
         *
         * Measured on 1_04_004, in Configuration -> Protection -> Max. PA
         * voltage, with up/down as the control to prove the key path works:
         *
         *   up / down        selection moves, screen updates      (transport OK)
         *   left / right     NOTHING - the radio does not answer
         *   Enter            NOTHING
         *   0x08 (BS)        NOTHING
         *   0x7F (DEL)       "11.5" -> "11." -> "11"   deletes leftward ✓
         *   then '9'         "11" -> "119"              typing appends ✓
         *
         * So the key stays NAMED "bksp" and LABELLED BS - backspace is what it
         * does to the operator - and sends 0x7F, which is what the radio acts on.
         *
         * ⚠ The editing model is backspace-and-retype, NOT arrow-adjust: L/R do
         * nothing on a field like this, and per Randy the arrows moving between
         * columns in a TABLE is correct behaviour. Do not "fix" that.
         *
         * ⚠ And do not conclude anything about numeric fields from the Messages
         * field: my earlier probe there found 0x08 moving the cursor without
         * deleting, which is a text field behaving differently and proved nothing.
         */
        else if (!strcmp(name, "bksp"))   ok = tx("\x7f", 1);   /* 0x7F - see above */
        else if (name[1] == '\0')         ok = tx(name, 1);   /* a literal character */
        else ESP_LOGW(TAG, "unknown key '%s'", name);
    }
    xSemaphoreGive(s_lock);
    return ok;
}
