#include "gpio_relay.h"

#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"

#include <string.h>

#include "storage/settings.h"
#include "cat.h"       // cat_is_ready() - the power-cycle sequence's own success test
#include <stdio.h>

static const char *TAG = "gpio_relay";

#define RELAY_PIN_A GPIO_NUM_53
#define RELAY_PIN_B GPIO_NUM_54

static esp_timer_handle_t s_release_timer;
static esp_timer_handle_t s_pc_timer;         /* power-cycle sequence's own timer - see further down */
static void pc_step_cb(void *arg);   /* forward decl - used by gpio_relay_init() below, defined near the power-cycle sequence further down */
static volatile bool      s_busy = false;
static bool               s_inited = false;   /* settings can be set before init() runs */
static uint8_t            s_active_pin;
static bool                s_rest_level;   /* level to return to when the timer fires */

static gpio_num_t pin_to_gpio(uint8_t pin)
{
    if (pin == 53) return RELAY_PIN_A;
    if (pin == 54) return RELAY_PIN_B;
    return GPIO_NUM_NC;
}

/* True when PORT.A belongs to the Unit GPS UART, in which case driving these
 * pins is an electrical fight with a transmitter rather than a preference.
 *
 * The refusal lives HERE and not in the HTTP handler or the web page, because
 * every route into a pin drive has to hit the same wall: /api/cmd's gpio_pulse
 * and gpio_power_cycle, the power-cycle sequence's own on-pulse, and any
 * future caller. A guard that only exists in one UI is a guard that the next
 * UI forgets. */
static bool port_is_unit_gps(char *err, size_t errlen)
{
    if (settings_get_port_a_mode() != PORT_A_MODE_UNIT_GPS) return false;
    if (err && errlen) snprintf(err, errlen, "PORT.A is in Unit GPS mode");
    return true;
}

/* ⭐ THE ONE PLACE THAT DECIDES WHICH PADS THIS MODULE DRIVES.
 *
 * Three callers used to spell this out separately - init, the polarity
 * change, and the mode sequencer's re-drive - and the solo option has to
 * change all three identically or it is a switch that works from one route
 * and not another.
 *
 * `rest` is the level the driven pad(s) sit at. With solo off, BOTH pads are
 * driven to it, which is the long-standing behaviour and the reason is in
 * settings.h: a pin change must not leave the other harness resting on its
 * asserted side. With solo on, the unselected pad is configured as an INPUT
 * first - releasing it before anything else is driven - and only the selected
 * pin is driven.
 *
 * The READ BACK in the log is the evidence, not the intent: #189's rule, and
 * the reason the mode is INPUT_OUTPUT rather than OUTPUT. */
static esp_err_t relay_configure_pads(bool rest)
{
    uint8_t  st_pin = 53;
    bool     st_level = true;
    uint16_t st_ms = 1000;
    settings_get_gpio_relay(&st_pin, &st_level, &st_ms);
    const bool       solo  = settings_get_gpio_relay_solo();
    const gpio_num_t sel   = pin_to_gpio(st_pin);
    const gpio_num_t other = (sel == RELAY_PIN_A) ? RELAY_PIN_B : RELAY_PIN_A;

    esp_err_t e = ESP_OK;

    if (solo) {
        /* Release FIRST. Turning solo on while the other pad is driven is the
         * whole point of the option - Randy N4OPI's Unit GPS is on it - so it
         * must stop being driven before anything else happens. */
        gpio_config_t hiz = {
            .pin_bit_mask = (1ULL << other),
            .mode         = GPIO_MODE_INPUT,
            .pull_up_en   = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type    = GPIO_INTR_DISABLE,
        };
        e = gpio_config(&hiz);
    }

    gpio_config_t cfg = {
        .pin_bit_mask = solo ? (1ULL << sel)
                             : ((1ULL << RELAY_PIN_A) | (1ULL << RELAY_PIN_B)),
        /* INPUT_OUTPUT, not OUTPUT: the input buffer is what makes
         * gpio_get_level() report the level actually on the pin. */
        .mode         = GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    esp_err_t e2 = gpio_config(&cfg);
    if (e == ESP_OK) e = e2;

    gpio_set_level(sel, rest ? 1 : 0);
    if (!solo) gpio_set_level(other, rest ? 1 : 0);

    if (solo)
        ESP_LOGI(TAG, "GPIO%u driven, resting %s (READ BACK %d) - GPIO%d left hi-Z "
                      "(reads %d, whatever is on it decides that)",
                 st_pin, rest ? "HIGH" : "LOW", gpio_get_level(sel),
                 (other == RELAY_PIN_A) ? 53 : 54, gpio_get_level(other));
    else
        ESP_LOGI(TAG, "GPIO53/54 both driven, resting %s - READ BACK %d/%d",
                 rest ? "HIGH" : "LOW",
                 gpio_get_level(RELAY_PIN_A), gpio_get_level(RELAY_PIN_B));
    return e;
}

static void release_cb(void *arg)
{
    (void)arg;
    gpio_set_level((gpio_num_t)pin_to_gpio(s_active_pin), s_rest_level ? 1 : 0);
    ESP_LOGI(TAG, "GPIO%u released -> %d", s_active_pin, (int)s_rest_level);
    s_busy = false;
}

void gpio_relay_init(void)
{
    // Belt as well as braces: the boot branch (task 2.3) already does not call
    // this in Unit GPS mode, but configuring the pins as driven outputs here
    // would put them straight into the GPS TX line, and this function's whole
    // job is to decide what the pins are.
    //
    // ⚠ THE MODE GUARD IS NOT ENOUGH FOR A SHARED PORT. Randy N4OPI runs a
    // Unit GPS on GPIO54 and an opto-isolator on GPIO53 and switches modes to
    // use each, so entering relay mode legitimately drives a pad his module is
    // still connected to. gpio_relay_solo is the answer to that case - see
    // settings.h - and it is honoured in relay_configure_pads() below.
    if (port_is_unit_gps(NULL, 0)) {
        ESP_LOGI(TAG, "GPIO53/54 left unconfigured - PORT.A is in Unit GPS mode");
        return;
    }
    /* ⛔ RESTING LEVEL IS THE STORED POLARITY'S INACTIVE SIDE, NOT A FIXED LOW.
     * This drove both pins LOW unconditionally, under a comment reasoning that
     * "a contact closure should require a deliberate pulse". That reasoning is
     * right and the code did the opposite of it for anyone who had chosen
     * active LOW: LOW IS THE ASSERTED STATE for them, so the relay was held
     * CLOSED from boot until the first pulse happened to release it - on a line
     * wired to a QMX's PWR_ON. Randy N4OPI found it and put it mildly ("doesn't
     * really matter much except if you have chosen an active setting of Low").
     *
     * Both pins are set, not just the configured one: the polarity the operator
     * declared is a fact about their wiring, so a later pin change must not
     * leave the other pin resting on the wrong side. gpio_relay_solo turns
     * that off for a shared port, and settings.h carries the trade-off. */
    uint8_t  st_pin = 53;
    bool     st_level = true;
    uint16_t st_ms = 1000;
    settings_get_gpio_relay(&st_pin, &st_level, &st_ms);   /* narrow accessor - never settings_load_all() here */
    s_rest_level = !st_level;
    esp_err_t e = relay_configure_pads(s_rest_level);

    const esp_timer_create_args_t targs = {
        .callback = release_cb,
        .name     = "gpio_relay_release",
    };
    esp_timer_create(&targs, &s_release_timer);

    const esp_timer_create_args_t pc_targs = {
        .callback = pc_step_cb,
        .name     = "gpio_relay_pc",
    };
    esp_timer_create(&pc_targs, &s_pc_timer);

    s_inited = true;
    /* The pad states and their READ BACK are logged by relay_configure_pads(),
     * which is the only code that knows which pads it drove - this line used
     * to print both pins' levels unconditionally, which would read as a claim
     * about a pin we deliberately do not drive in solo mode. */
    ESP_LOGI(TAG, "relay active %s so resting %s (%s)",
             st_level ? "HIGH" : "LOW", s_rest_level ? "HIGH" : "LOW",
             e == ESP_OK ? "ok" : "gpio_config FAILED");
}

bool gpio_relay_pulse(uint8_t pin, bool level, uint16_t ms, char *err, size_t errlen)
{
    // Checked first, before the pin/ms range checks: the mode is a statement
    // about the whole port, and an operator who has chosen Unit GPS must get
    // the same answer whether or not their stored pin happens to be valid.
    if (port_is_unit_gps(err, errlen)) return false;
    gpio_num_t g = pin_to_gpio(pin);
    if (g == GPIO_NUM_NC) {
        if (err) snprintf(err, errlen, "pin must be 53 or 54");
        return false;
    }
    if (ms < GPIO_RELAY_MIN_MS || ms > GPIO_RELAY_MAX_MS) {
        if (err) snprintf(err, errlen, "duration must be %u-%u ms",
                           (unsigned)GPIO_RELAY_MIN_MS, (unsigned)GPIO_RELAY_MAX_MS);
        return false;
    }
    if (s_busy) {
        if (err) snprintf(err, errlen, "a pulse is already in progress");
        return false;
    }
    /* ⛔ WITH SOLO ON, ONLY THE SELECTED PIN IS AN OUTPUT - so a pulse on the
     * other one would call gpio_set_level() on a pad configured as an INPUT,
     * which drives NOTHING and reports success. The operator would press
     * Pulse, read "GPIO54 -> 1 for 1000 ms" in the log, and have nothing
     * happen on the wire.
     *
     * Found while exercising the solo option on the bench, 2026-10-20, before
     * it shipped: the pin is a free parameter here and nothing tied it to the
     * stored selection, because until solo existed BOTH pads were always
     * driven and any pin worked.
     *
     * Refused rather than re-pointed. Re-configuring the pads to follow the
     * requested pin would start driving the pin solo mode exists to leave
     * alone - Randy N4OPI's GPS is on it. Declaring one pin yours means the
     * other is not available to pulse. */
    {
        uint8_t  sel_pin = 53;
        bool     sel_level = true;
        uint16_t sel_ms = 1000;
        settings_get_gpio_relay(&sel_pin, &sel_level, &sel_ms);
        if (settings_get_gpio_relay_solo() && pin != sel_pin) {
            /* ⚠ MUST FIT 64 BYTES. Every caller passes char err[64], and the
             * first wording ran to 83 - the operator was shown a sentence cut
             * off mid-word at "GPIO5". Measured on the bench, not counted. */
            if (err) snprintf(err, errlen,
                "GPIO%u is hi-Z: only GPIO%u is driven", pin, sel_pin);
            return false;
        }
    }

    s_busy        = true;
    s_active_pin  = pin;
    s_rest_level  = !level;
    gpio_set_level(g, level ? 1 : 0);
    esp_timer_start_once(s_release_timer, (uint64_t)ms * 1000ULL);

    ESP_LOGW(TAG, "GPIO%u -> %d for %u ms (relay pulse)", pin, (int)level, (unsigned)ms);
    return true;
}

bool gpio_relay_busy(void) { return s_busy; }

bool gpio_relay_release(void)
{
    if (s_busy) {
        ESP_LOGW(TAG, "release refused - a pulse is in flight");
        return false;
    }
    if (gpio_relay_power_cycle_status() == GPIO_PC_RUNNING) {
        ESP_LOGW(TAG, "release refused - a power cycle is running");
        return false;
    }

    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << RELAY_PIN_A) | (1ULL << RELAY_PIN_B),
        /* INPUT only: the output driver is switched off, so the pads float.
         * This is the state a UART RX/TX needs - a driven output fighting the
         * GPS's own TX is an electrical fault, not a slow data transfer. */
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    esp_err_t e = gpio_config(&cfg);

    /* Nothing drives these pins any more, so polarity writes must stop trying
     * to: gpio_relay_set_polarity() and gpio_relay_init()'s early exits key
     * off s_inited. */
    s_inited = false;
    s_rest_level = false;

    ESP_LOGI(TAG, "GPIO53/54 released to inputs (hi-Z) - PORT.A handed over (%s)",
             e == ESP_OK ? "ok" : "gpio_config FAILED");
    return e == ESP_OK;
}

// ---- Deterministic power-cycle sequence (Randy N4OPI, 2026-09-13) ---------
//
// Chained one-shot timers rather than a single long delay, for the same
// reason gpio_relay_pulse() itself is async: this runs from an HTTP handler
// and must return immediately. Each stage schedules the next.
typedef enum { PC_STAGE_ON_PULSE, PC_STAGE_CHECK } pc_stage_t;

#define PC_WAIT_AFTER_OFF_MS      1000
#define PC_ON_PULSE_MS             500
#define PC_WAIT_BEFORE_CHECK_MS   2000
#define PC_CHECK_INTERVAL_MS       500
#define PC_CHECK_MAX_TRIES           16   /* +8 s of polling past the 2 s wait */

static volatile gpio_pc_status_t  s_pc_status = GPIO_PC_IDLE;
static pc_stage_t                 s_pc_stage;
static uint8_t                    s_pc_pin;
static bool                       s_pc_level;
static int                        s_pc_check_tries;
/* Did CAT drop at any sample since the off-press? "CAT answers after the
 * on-press" alone cannot tell a power cycle from a press that never reached
 * the radio - no cable, a broken wire, a press too short to turn it off: the
 * radio simply keeps answering and the old check reported OK (found
 * 2026-11-30 by running the sequence with nothing wired to the pin).
 * Sampled, not event-driven: a drop shorter than the 500 ms sample step can
 * be missed, and that is reported as FAILED, never as a false OK. */
static bool s_pc_saw_cat_down;

static void pc_step_cb(void *arg)
{
    (void)arg;
    switch (s_pc_stage) {
    case PC_STAGE_ON_PULSE: {
        char err[64];
        if (!cat_is_ready()) s_pc_saw_cat_down = true;
        if (!gpio_relay_pulse(s_pc_pin, s_pc_level, PC_ON_PULSE_MS, err, sizeof(err))) {
            // Only cause: something else grabbed the relay in the 1 s window
            // between the off-pulse releasing and this firing - a stray
            // concurrent gpio_pulse call, since power-cycle already checked
            // "busy" before starting. Rare enough that failing outright,
            // rather than retrying blind, is the honest answer.
            ESP_LOGW(TAG, "power-cycle: on-pulse refused (%s) - reporting failed", err);
            s_pc_status = GPIO_PC_FAILED;
            return;
        }
        ESP_LOGW(TAG, "power-cycle: GPIO%u on-pulsed, watching for CAT", s_pc_pin);
        s_pc_stage = PC_STAGE_CHECK;
        s_pc_check_tries = 0;
        esp_timer_start_once(s_pc_timer, (uint64_t)(PC_ON_PULSE_MS + PC_WAIT_BEFORE_CHECK_MS) * 1000ULL);
        break;
    }
    case PC_STAGE_CHECK:
        if (cat_is_ready() && s_pc_saw_cat_down) {
            ESP_LOGW(TAG, "power-cycle: QMX went off and answered CAT again - done, %d check(s)",
                     s_pc_check_tries);
            s_pc_status = GPIO_PC_OK;
            return;
        }
        if (!cat_is_ready()) s_pc_saw_cat_down = true;
        if (cat_is_ready() && s_pc_check_tries >= 2) {
            /* Still answering 3 s after the on-press and it never dropped:
             * waiting the full window cannot change that. */
            ESP_LOGW(TAG, "power-cycle: the QMX never stopped answering CAT - it did not "
                          "turn off (no relay/cable, or the press did not reach it); reporting failed");
            s_pc_status = GPIO_PC_FAILED;
            return;
        }
        if (++s_pc_check_tries >= PC_CHECK_MAX_TRIES) {
            ESP_LOGW(TAG, "power-cycle: no CAT response after %d ms - reporting failed",
                     PC_WAIT_BEFORE_CHECK_MS + PC_CHECK_MAX_TRIES * PC_CHECK_INTERVAL_MS);
            s_pc_status = GPIO_PC_FAILED;
            return;
        }
        esp_timer_start_once(s_pc_timer, (uint64_t)PC_CHECK_INTERVAL_MS * 1000ULL);
        break;
    }
}

bool gpio_relay_power_cycle_start(uint8_t pin, bool level, uint16_t off_ms,
                                   char *err, size_t errlen)
{
    // Same refusal as gpio_relay_pulse(), stated here too rather than only
    // arriving through the pulse call below: a caller reading this function
    // must be able to see that it refuses, and an explicit early return keeps
    // the answer identical if the pulse checks are ever reordered.
    if (port_is_unit_gps(err, errlen)) return false;
    if (s_pc_status == GPIO_PC_RUNNING) {
        if (err) snprintf(err, errlen, "a power-cycle is already running");
        return false;
    }
    // gpio_relay_pulse() does the pin/ms validation and the "already busy"
    // check that matters here (a plain Pulse mid-flight) - not repeated.
    if (!gpio_relay_pulse(pin, level, off_ms, err, errlen)) return false;

    s_pc_pin   = pin;
    s_pc_level = level;
    s_pc_saw_cat_down = !cat_is_ready();
    s_pc_stage = PC_STAGE_ON_PULSE;
    s_pc_status = GPIO_PC_RUNNING;
    esp_timer_start_once(s_pc_timer, (uint64_t)((uint32_t)off_ms + PC_WAIT_AFTER_OFF_MS) * 1000ULL);
    ESP_LOGW(TAG, "power-cycle: GPIO%u off-pulsed %u ms, on-pulse and CAT check to follow",
             pin, off_ms);
    return true;
}

gpio_pc_status_t gpio_relay_power_cycle_status(void) { return s_pc_status; }

void gpio_relay_set_polarity(bool active_level)
{
    bool rest = !active_level;

    /* Mid-pulse, only the destination changes: driving the pin now would cut
     * the pulse short, and the pulse is a real contact closure on someone's
     * radio. release_cb lands on the new resting level when the timer fires. */
    s_rest_level = rest;
    /* A setting can be written before init() has configured the pins (config
     * import, say). The stored resting level above is what init() will read,
     * so there is nothing to drive yet. */
    if (!s_inited) return;

    /* 2.2: the wiring triple is still SETTABLE while PORT.A is in Unit GPS
     * mode - it is the operator's hardware and they may be restoring a backup
     * - but setting it must not drive a pin. The stored resting level above is
     * what gpio_relay_init() will apply when mode returns to relay, so the
     * value is kept and only the drive is skipped. Nothing here claims a READ
     * BACK either: the log line is a statement about pins this module is
     * driving, and right now it is not. */
    if (port_is_unit_gps(NULL, 0)) {
        ESP_LOGI(TAG, "polarity stored (active %s) - PORT.A is in Unit GPS mode, pins not driven",
                 active_level ? "HIGH" : "LOW");
        return;
    }
    if (s_busy) {
        ESP_LOGI(TAG, "polarity now active %s - resting level applies when the pulse ends",
                 active_level ? "HIGH" : "LOW");
        return;
    }

    /* Re-CONFIGURES, not just re-levels: this is also the path
     * settings_set_gpio_relay_solo() takes, and turning solo on has to release
     * a pad that is currently driven. A bare set_level pair would have stored
     * the choice and changed nothing until the next boot. */
    s_rest_level = rest;
    relay_configure_pads(rest);
    ESP_LOGI(TAG, "polarity now active %s", active_level ? "HIGH" : "LOW");
}
