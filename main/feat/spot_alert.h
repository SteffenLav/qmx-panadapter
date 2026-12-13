// F02: an on-screen notice when a wanted call or prefix is spotted or decoded.
// Off until a list is set. No sound.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "net/spots.h"

void spot_alert_init(void);                      // loads the list (flash read: app init only)
void spot_alert_set(const char *list);           // stores it; "" = off. Writes flash.
void spot_alert_get(char *out, size_t out_sz);   // normalised, comma separated

// The internet spot feeds, one call per fetch. One notice for the whole batch.
void spot_alert_spots(const spot_t *list, int n);

// Our own FT8/FT4 decode of this station.
void spot_alert_decode(const char *call, uint32_t dial_hz);
