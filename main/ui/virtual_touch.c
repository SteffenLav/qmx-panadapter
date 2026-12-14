// See virtual_touch.h.
#include "virtual_touch.h"

#include "display.h"
#include "hid_rotate.h"

#include "lvgl.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define VT_LIFT_US 150000   // report "no fingers" this long, so both pollers see the lift

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static vt_finger_t  s_f[2];
static int          s_fingers;
static int64_t      s_start_us, s_len_us;
static volatile bool s_busy;
static esp_err_t  (*s_hw_read)(esp_lcd_touch_handle_t);

bool virtual_touch_start(const vt_finger_t *f, int fingers, int ms)
{
    if (!f || fingers < 1 || fingers > 2) return false;
    if (ms < 100) ms = 100;
    if (ms > 5000) ms = 5000;
    portENTER_CRITICAL(&s_mux);
    bool ok = !s_busy;
    if (ok) {
        for (int i = 0; i < fingers; i++) s_f[i] = f[i];
        s_fingers  = fingers;
        s_start_us = esp_timer_get_time();
        s_len_us   = (int64_t)ms * 1000;
        s_busy     = true;
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

int virtual_touch_sample(int32_t x[2], int32_t y[2])
{
    if (!s_busy) return -1;
    int64_t now = esp_timer_get_time();
    int n = -1;
    portENTER_CRITICAL(&s_mux);
    int64_t t = now - s_start_us;
    if (t < s_len_us) {
        n = s_fingers;
        for (int i = 0; i < n; i++) {
            x[i] = s_f[i].x0 + (int32_t)((s_f[i].x1 - s_f[i].x0) * t / s_len_us);
            y[i] = s_f[i].y0 + (int32_t)((s_f[i].y1 - s_f[i].y0) * t / s_len_us);
        }
    } else if (t < s_len_us + VT_LIFT_US) {
        n = 0;
    } else {
        s_busy = false;
    }
    portEXIT_CRITICAL(&s_mux);
    return n;
}

static esp_err_t vt_read(esp_lcd_touch_handle_t tp)
{
    int32_t x[2], y[2];
    int n = virtual_touch_sample(x, y);
    if (n < 0) return s_hw_read(tp);

    lv_display_t *d = lv_display_get_default();
    portENTER_CRITICAL(&tp->data.lock);
    tp->data.points = (uint8_t)n;
    for (int i = 0; i < n; i++) {
        int32_t px, py;   // the panel's own coordinates, as the driver gives them
        hid_rotate_to_indev(display_is_flipped() ? HID_ROT_270 : HID_ROT_90,
                            lv_display_get_horizontal_resolution(d),
                            lv_display_get_vertical_resolution(d),
                            x[i], y[i], &px, &py);
        tp->data.coords[i].x = (uint16_t)px;
        tp->data.coords[i].y = (uint16_t)py;
        tp->data.coords[i].strength = 1;
    }
    portEXIT_CRITICAL(&tp->data.lock);
    return ESP_OK;
}

// The panel's interrupt line puts LVGL's device in event mode: it reads only
// when a finger raises the line. A virtual finger does not, so read it here.
static void vt_timer_cb(lv_timer_t *t)
{
    static bool was_busy;
    bool busy = s_busy;
    if (busy || was_busy) {
        for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
            if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) lv_indev_read(i);
    }
    was_busy = busy;
}

void virtual_touch_init(esp_lcd_touch_handle_t tp)
{
    if (!tp || s_hw_read) return;
    if (tp->read_data) {
        s_hw_read = tp->read_data;
        tp->read_data = vt_read;
    }
    lv_timer_create(vt_timer_cb, 20, NULL);
}
