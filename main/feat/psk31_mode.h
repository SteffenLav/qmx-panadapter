// F06: the PSK31 variant of the RTTY page. Its own NVS namespace, so it adds
// nothing to settings.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "psk31.h"

// The feature setting. Default on (operator 2026-12-14); a stored "off" stays off.
bool psk31_mode_enabled(void);
void psk31_mode_set_enabled(bool on);

// True while the RTTY page runs as PSK31 (enabled AND last picked in the drawer).
bool psk31_mode_active(void);
void psk31_mode_select(bool psk31);

// F37: 62.5 Bd instead of 31.25 Bd. Kept across reboots; the RX restarts on a
// change and the next TX over uses it.
bool psk31_mode_is_63(void);
void psk31_mode_set_63(bool on);

// The band's PSK31 calling frequency (dial, USB); 0 if the band has none.
uint32_t psk31_mode_dial_hz(uint32_t band_hz);
