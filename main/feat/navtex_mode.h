// F09: the NavTex variant of the RTTY page. Receive only. Its own NVS
// namespace.
#pragma once
#include <stdbool.h>

// The feature setting. Default off: no drawer door.
bool navtex_mode_enabled(void);
void navtex_mode_set_enabled(bool on);

// True while the RTTY page runs as NavTex (enabled AND last picked in the drawer).
bool navtex_mode_active(void);
void navtex_mode_select(bool navtex);

// 4209.5 kHz only: the QMX+ here refuses 490 and 518 kHz. USB, with the middle
// of the two tones at NAVTEX_AUDIO_HZ.
#define NAVTEX_AUDIO_HZ 1000
#define NAVTEX_DIAL_HZ  (4209500 - NAVTEX_AUDIO_HZ)
