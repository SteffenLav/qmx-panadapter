#include "usb_hid_mouse.h"
#include "hid_cursor.h"
#include "hid_keycode.h"      // HID usage -> text, shared with the BLE keyboard
#include "hid_report_map.h"   // devices do not agree on a byte layout - ask the descriptor
#include "ui/ui.h"            // ui_kbd_feed(): queued, applied on the LVGL thread

#include "usb/hid_host.h"
#include "usb/hid_usage_mouse.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "hidmouse";

/* USB HID: MOUSE, WHEEL AND KEYBOARD (keyboard + wheel added 2026-11-27).
 *
 * Since 67d78d77 the root port runs full speed, so a hub works and a mouse or
 * keyboard can sit beside the QMX. Until then this file handled the mouse's X/Y
 * and buttons only: the wheel field was never read (the BLE path had it), and a
 * keyboard interface connected and had every report thrown away.
 *
 * STATE IS PER INTERFACE. A wireless receiver is ONE device with SEVERAL HID
 * interfaces (seen on bench1: iface0 keyboard, iface1 mouse, iface2 vendor).
 * This used to keep one global mouse layout, which a second interface would
 * overwrite.
 *
 * ⛔ SET_PROTOCOL IS SENT ONLY WHEN THE DESCRIPTOR CANNOT BE READ. It used to be
 * sent first to every boot-subclass interface. On bench1 2026-11-27 it TIMED
 * OUT (5 s) on both mice tried, and every control transfer on that device after
 * it failed to submit - so the report descriptor read that followed returned 0
 * bytes and the mouse fell back to the boot layout with no wheel. A device is in
 * report protocol after reset anyway, so with a parsed descriptor there is
 * nothing to switch.
 *
 * ⛔⛔ AND THE TIMEOUT WAS NOT THE DEVICE - IT WAS A SELF-DEADLOCK. Removing
 * SET_PROTOCOL left the report descriptor read timing out instead (bench1,
 * same day). The driver callback runs ON the HID host background task, and a
 * control transfer's completion is delivered by THAT SAME task, so a blocking
 * request issued from inside the callback can never complete: 5 s timeout,
 * and the transfer stays in flight, so every later request fails to submit.
 * It was true since the mouse support was written (July 2026); the mouse only
 * worked because SET_PROTOCOL physically reached it before the timeout.
 * Espressif's example hands the connect to an application task for this
 * reason, and so does this file now: dev_cb only queues, conn_task works. */

#define MAX_IFACES   6
#define KBD_SLOTS    8

typedef struct {
    bool                     used;
    hid_host_device_handle_t hdl;
    uint8_t                  proto;      // HID_PROTOCOL_MOUSE / _KEYBOARD / other
    hid_mouse_layout_t       m;          // valid => read fields from it
    hid_kbd_layout_t         k;          // valid => read fields from it
    uint8_t                  kprev[KBD_SLOTS];   // keys held, for edge detection
    uint8_t                  kprev_n;
    uint8_t                  addr;       // USB device; one device, many interfaces
    bool                     typed;      // this keyboard has produced a real key
} usb_if_t;

static usb_if_t s_if[MAX_IFACES];        // written by conn_task and the HID task;
                                          // an entry is published (used=true) only
                                          // after it is filled, see dev_open()
static QueueHandle_t s_conn_q;

// ⛔ A COUNT, NOT A FLAG. Two receivers behind a hub are two mouse interfaces.
// This was one bool: pulling one receiver cleared it while the other still
// streamed, so the pointer IMAGE vanished but clicks still landed (bench1
// 2026-11-30, operator: "when i click it the vfo changes - but the pointer is
// not visible"). The BLE side already clears only at link_count() == 0.
static volatile int  s_mouse_count = 0;      // USB mouse interfaces up

bool usb_hid_mouse_present(void) { return s_mouse_count > 0; }
static bool addr_has_mouse(uint8_t addr)
{
    for (int i = 0; i < MAX_IFACES; i++)
        if (s_if[i].used && s_if[i].proto == HID_PROTOCOL_MOUSE && s_if[i].addr == addr)
            return true;
    return false;
}

/* Issue 38: many mice declare a keyboard interface for their macro buttons, and
 * counting it hid the on-screen keyboard with no way to type. A keyboard on a
 * device that is also a mouse counts only once it has typed. */
bool usb_hid_keyboard_present(void)
{
    for (int i = 0; i < MAX_IFACES; i++)
        if (s_if[i].used && s_if[i].proto == HID_PROTOCOL_KEYBOARD &&
            (s_if[i].typed || !addr_has_mouse(s_if[i].addr)))
            return true;
    return false;
}

void usb_hid_mouse_get(int *x, int *y, uint8_t *buttons)
{
    hid_cursor_get(x, y, buttons);
}

static usb_if_t *if_find(hid_host_device_handle_t hdl)
{
    for (int i = 0; i < MAX_IFACES; i++)
        if (s_if[i].used && s_if[i].hdl == hdl) return &s_if[i];
    return NULL;
}

static usb_if_t *if_alloc(hid_host_device_handle_t hdl)
{
    for (int i = 0; i < MAX_IFACES; i++)
        if (!s_if[i].used) {
            // Not marked used here: dev_open() publishes it just before
            // hid_host_device_start(), after every field is filled. Only
            // conn_task allocates, so the slot cannot be taken twice.
            memset(&s_if[i], 0, sizeof s_if[i]);
            s_if[i].hdl  = hdl;
            return &s_if[i];
        }
    return NULL;
}

static void mouse_report(usb_if_t *I, const uint8_t *data, size_t len)
{
    int dx, dy, wheel = 0;
    uint8_t btn;

    if (I->m.valid) {
        // The mouse told us where its fields are; believe it.
        const uint8_t *rep = data;
        size_t rlen = len;
        if (I->m.report_id) {              // leading ID byte is not payload
            if (rlen < 1 || rep[0] != I->m.report_id) return;
            rep++; rlen--;
        }
        dx  = hid_field_signed(rep, rlen, I->m.x_bit, I->m.x_bits);
        dy  = hid_field_signed(rep, rlen, I->m.y_bit, I->m.y_bits);
        if (I->m.have_wheel)
            wheel = hid_field_signed(rep, rlen, I->m.wheel_bit, I->m.wheel_bits);
        btn = rlen ? rep[0] : 0;           // buttons are bit 0.. of byte 0
    } else {
        // No usable descriptor. Shared with the BLE path so the same
        // known-real layouts are recognised on both - including the wheel,
        // which the boot layout carries in byte 3 when the mouse sends it.
        hid_mouse_move_t mv;
        if (!hid_fallback_decode(data, len, &mv)) return;
        dx = mv.dx; dy = mv.dy; wheel = mv.wheel; btn = mv.buttons;
    }
    hid_cursor_apply(dx, dy, btn);
    if (wheel) hid_cursor_add_wheel(wheel);

    // Throttled: a per-report log stalled the USB host once (BLE wheel,
    // 2026-11-24), and this runs on the same host.
    static int cnt = 0;
    if (++cnt >= 25) {
        cnt = 0;
        int nx, ny; uint8_t b;
        hid_cursor_get(&nx, &ny, &b);
        ESP_LOGI(TAG, "cursor (%d,%d) buttons=0x%02x", nx, ny, b);
    }
}

/* Same edge detection and translation as bt_kbd_handle(): a key is typed on
 * the report where it first appears, not while it is held. */
static void kbd_report(usb_if_t *I, const uint8_t *data, size_t len)
{
    uint8_t mods = 0;
    uint8_t now[KBD_SLOTS];
    int n;

    if (I->k.valid) {
        const uint8_t *rep = data;
        size_t rlen = len;
        if (I->k.report_id) {
            if (rlen < 1 || rep[0] != I->k.report_id) return;
            rep++; rlen--;
        }
        if (I->k.mod_bits)
            mods = (uint8_t)hid_field_signed(rep, rlen, I->k.mod_bit,
                                             I->k.mod_bits > 8 ? 8 : I->k.mod_bits);
        n = I->k.key_count > KBD_SLOTS ? KBD_SLOTS : I->k.key_count;
        for (int k = 0; k < n; k++) {
            uint16_t bit = (uint16_t)(I->k.key_bit + (uint16_t)k * I->k.key_bits);
            now[k] = (uint8_t)hid_field_signed(rep, rlen, bit,
                                               I->k.key_bits > 8 ? 8 : I->k.key_bits);
        }
    } else {
        // Boot keyboard report: [mods][reserved][6 x keycode].
        if (len < 3) return;
        mods = data[0];
        n = (int)len - 2;
        if (n > 6) n = 6;
        for (int k = 0; k < n; k++) now[k] = data[2 + k];
    }

    for (int k = 0; k < n; k++) {
        uint8_t u = now[k];
        if (u == 0) continue;
        bool was_down = false;
        for (int j = 0; j < I->kprev_n; j++)
            if (I->kprev[j] == u) { was_down = true; break; }
        if (was_down) continue;

        hid_key_event_t ev;
        // A false return (rollover 0x01-0x03, modifiers, no text) is DROPPED.
        if (!hid_keycode_translate(u, mods, &ev)) continue;
        ESP_LOGI(TAG, "key: usage=0x%02x mods=0x%02x -> '%s'",
                 (unsigned)u, (unsigned)mods, ev.text);
        I->typed = true;
        ui_kbd_feed(ev.text, ev.mods);
    }
    for (int k = 0; k < n; k++) I->kprev[k] = now[k];
    I->kprev_n = (uint8_t)n;
}

static void if_release(usb_if_t *I)
{
    if (I->proto == HID_PROTOCOL_MOUSE) {
        if (s_mouse_count > 0) s_mouse_count--;
        if (s_mouse_count == 0) hid_cursor_set_present(HID_CURSOR_SRC_USB, false);
    }
    I->used = false;
}

// Runs on the HID host background task.
static void iface_cb(hid_host_device_handle_t hdl,
                     const hid_host_interface_event_t event, void *arg)
{
    uint8_t data[64];
    size_t len = 0;
    usb_if_t *I = if_find(hdl);

    switch (event) {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT:
        if (!I) return;
        if (hid_host_device_get_raw_input_report_data(hdl, data, sizeof data, &len) != ESP_OK)
            return;
        if (I->proto == HID_PROTOCOL_MOUSE && len >= 3)
            mouse_report(I, data, len);
        else if (I->proto == HID_PROTOCOL_KEYBOARD)
            kbd_report(I, data, len);
        break;
    case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "HID interface disconnected");
        if (I) if_release(I);
        hid_host_device_close(hdl);
        break;
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR:
        ESP_LOGW(TAG, "HID transfer error");
        break;
    default:
        break;
    }
}

// Runs on conn_task, NEVER on the HID host task (see the deadlock note above).
static void dev_open(hid_host_device_handle_t hdl)
{
    hid_host_dev_params_t p;
    hid_host_device_get_params(hdl, &p);
    ESP_LOGI(TAG, "HID connected: proto=%d sub_class=%d addr=%d iface=%d",
             (int)p.proto, (int)p.sub_class, (int)p.addr, (int)p.iface_num);

    if (p.proto != HID_PROTOCOL_MOUSE && p.proto != HID_PROTOCOL_KEYBOARD) {
        // Vendor/consumer interfaces: nothing here reads them. Not opened, so
        // no control transfer is spent on them.
        return;
    }

    usb_if_t *I = if_alloc(hdl);
    if (!I) { ESP_LOGW(TAG, "no free interface slot - ignored"); return; }
    I->proto = p.proto;
    I->addr  = p.addr;

    const hid_host_device_config_t dc = { .callback = iface_cb, .callback_arg = NULL };
    esp_err_t e = hid_host_device_open(hdl, &dc);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "device_open failed: %s", esp_err_to_name(e));
        I->used = false;
        return;
    }

    // ⛔ DO NOT ASSUME THE BOOT LAYOUT. Kevin KW6E's Surface Arc Mouse sends a
    // 16-bit X; read as boot's int8 it wrapped every 256 counts. The descriptor
    // says where the fields are - read it FIRST, and only fall back to boot
    // protocol when it cannot be read (see the header comment for why the order
    // matters).
    size_t dlen = 0;
    uint8_t *desc = hid_host_get_report_descriptor(hdl, &dlen);
    bool parsed = false;
    if (desc && dlen) {
        if (p.proto == HID_PROTOCOL_MOUSE)
            parsed = hid_report_map_parse(desc, dlen, &I->m) && I->m.valid;
        else
            parsed = hid_report_map_parse_keyboard(desc, dlen, &I->k) && I->k.valid;
    }
    if (parsed && p.proto == HID_PROTOCOL_MOUSE) {
        ESP_LOGI(TAG, "report map: id=%u  X @bit%u/%ub  Y @bit%u/%ub  wheel=%s  payload=%ub",
                 I->m.report_id, I->m.x_bit, I->m.x_bits, I->m.y_bit, I->m.y_bits,
                 I->m.have_wheel ? "yes" : "no", I->m.total_bits);
    } else if (parsed) {
        ESP_LOGI(TAG, "keyboard map: id=%u  mods @bit%u  %u keys @bit%u/%ub",
                 I->k.report_id, I->k.mod_bit, I->k.key_count, I->k.key_bit, I->k.key_bits);
    } else {
        I->m.valid = false;
        I->k.valid = false;
        if (p.sub_class == HID_SUBCLASS_BOOT_INTERFACE)
            hid_class_request_set_protocol(hdl, HID_REPORT_PROTOCOL_BOOT);
        ESP_LOGW(TAG, "could not parse the report map (%u bytes) - assuming the "
                      "boot layout", (unsigned)dlen);
    }

    I->used = true;                      // publish: reports can arrive after start
    e = hid_host_device_start(hdl);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "device_start failed: %s", esp_err_to_name(e));
        I->used = false;
        return;
    }

    if (p.proto == HID_PROTOCOL_MOUSE) {
        s_mouse_count++;
        hid_cursor_set_present(HID_CURSOR_SRC_USB, true);
        ESP_LOGI(TAG, "mouse ready");
    } else {
        ESP_LOGI(TAG, "keyboard ready");
    }
}

// Runs on the HID host background task: queue only, never block here.
static void dev_cb(hid_host_device_handle_t hdl,
                   const hid_host_driver_event_t event, void *arg)
{
    if (event != HID_HOST_DRIVER_EVENT_CONNECTED || !s_conn_q) return;
    if (xQueueSend(s_conn_q, &hdl, 0) != pdTRUE)
        ESP_LOGW(TAG, "connect queue full - interface ignored");
}

static void conn_task(void *arg)
{
    hid_host_device_handle_t hdl;
    for (;;) {
        if (xQueueReceive(s_conn_q, &hdl, portMAX_DELAY) == pdTRUE) dev_open(hdl);
    }
}

void usb_hid_mouse_init(void)
{
    s_conn_q = xQueueCreate(MAX_IFACES, sizeof(hid_host_device_handle_t));
    // Internal RAM stack: it runs USB control transfers and logs. 3 KB is the
    // same order as usb_lib (920 B measured peak) plus the descriptor parse.
    if (!s_conn_q || xTaskCreatePinnedToCore(conn_task, "hid_conn", 3072, NULL, 4,
                                             NULL, 1) != pdPASS) {
        ESP_LOGE(TAG, "hid_conn task/queue failed - USB HID disabled");
        return;
    }

    const hid_host_driver_config_t cfg = {
        .create_background_task = true,
        .task_priority = 4,   // modest; HID reports are low-rate
        .stack_size    = 4096,
        .core_id       = 1,   // keep off core 0 (audio/FFT pipeline)
        .callback      = dev_cb,
        .callback_arg  = NULL,
    };
    esp_err_t e = hid_host_install(&cfg);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "hid_host_install failed: %s", esp_err_to_name(e));
        return;
    }
    ESP_LOGI(TAG, "USB HID host installed (mouse + keyboard)");
}
