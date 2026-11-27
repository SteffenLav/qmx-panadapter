// USB HID mouse (movement, buttons, wheel) and keyboard.
//
// The QMX occupies the ESP32-P4's single USB host (UAC audio + CDC-ACM CAT).
// A mouse or keyboard shares it through a USB hub: the root port runs at full
// speed (67d78d77) so the hub needs no Transaction Translator. Low-speed
// devices behind a hub still fail enumeration on IDF 5.4.4.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Install the USB HID host driver (spawns its own background task). Call once,
// after bsp_usb_host_start(). Harmless if no mouse is ever attached.
void usb_hid_mouse_init(void);

// True while a USB mouse is enumerated and streaming.
bool usb_hid_mouse_present(void);

// True while a USB keyboard interface is enumerated (a wireless receiver
// counts when it exposes a keyboard interface). Safe from any task.
bool usb_hid_keyboard_present(void);

// Latest accumulated cursor position (landscape logical space, 0..1279 / 0..719)
// and raw button bitmask (bit0 = left). Safe from any task. For Phase 2's
// LVGL pointer read_cb.
void usb_hid_mouse_get(int *x, int *y, uint8_t *buttons);

#ifdef __cplusplus
}
#endif
