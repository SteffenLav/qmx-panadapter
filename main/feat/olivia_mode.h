// F07/F08: the Olivia variant of the RTTY page. Its own NVS namespace, so it
// adds nothing to settings.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "olivia.h"
#include "psk31_mode.h"
#include "wefax_mode.h"
#include "navtex_mode.h"
#include "sstv_mode.h"

// The feature setting. Default on (operator 2026-12-14); a stored "off" stays off.
bool olivia_mode_enabled(void);
void olivia_mode_set_enabled(bool on);

// True while the RTTY page runs as Olivia (enabled AND last picked in the drawer).
bool olivia_mode_active(void);
void olivia_mode_select(bool olivia);

// The tones/bandwidth in use, saved. Default 8/250.
olivia_mode_t olivia_mode_get(void);
int  olivia_mode_index(void);
void olivia_mode_set_index(int i);

// ADIF SUBMODE of the mode in use ("OLIVIA 8/250"), or NULL if ADIF has none.
const char *olivia_mode_submode(char *buf, size_t len);

// The band's Olivia 8/250 calling frequency (dial, USB, for 1500 Hz audio); 0
// if the band has none. region: 2 = IARU R2, anything else = R1/R3.
uint32_t olivia_mode_dial_hz(uint32_t band_hz, int region);

// Which variant the RTTY page runs.
typedef enum { RTTY_VAR_RTTY, RTTY_VAR_PSK31, RTTY_VAR_OLIVIA, RTTY_VAR_WEFAX,
               RTTY_VAR_NAVTEX, RTTY_VAR_SSTV } rtty_variant_t;
static inline rtty_variant_t rtty_variant(void)
{
    if (wefax_mode_active()) return RTTY_VAR_WEFAX;
    if (sstv_mode_active()) return RTTY_VAR_SSTV;
    if (navtex_mode_active()) return RTTY_VAR_NAVTEX;
    if (psk31_mode_active()) return RTTY_VAR_PSK31;
    if (olivia_mode_active()) return RTTY_VAR_OLIVIA;
    return RTTY_VAR_RTTY;
}
