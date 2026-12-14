// F10: the WeFax variant of the RTTY page. Its own NVS namespace.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The feature setting. Default on (operator 2026-12-14); a stored "off" stays off.
bool wefax_mode_enabled(void);
void wefax_mode_set_enabled(bool on);

// True while the RTTY page runs as WeFax (enabled AND last picked in the drawer).
bool wefax_mode_active(void);
void wefax_mode_select(bool wefax);

typedef struct { const char *name; uint32_t hz; } wefax_station_t;   // assigned frequency
extern const wefax_station_t wefax_stations[];
extern const int wefax_nstations;

int  wefax_mode_station(void);
void wefax_mode_set_station(int i);

// Line clock correction, ppm. A property of this radio's sample clock.
int  wefax_mode_slant(void);
void wefax_mode_set_slant(int ppm);

// The subcarrier in USB: dial = assigned frequency - this.
#define WEFAX_AUDIO_HZ 1900
static inline uint32_t wefax_mode_dial_hz(void)
{
    return wefax_stations[wefax_mode_station()].hz - WEFAX_AUDIO_HZ;
}
