// F03 self-spot: post a spot of our own activation to POTA.
#pragma once
#include <stdbool.h>

// Start one post of a JSON body (self_spot_json) on its own task; the result is
// shown as a pop-up. Returns NULL if started, else why not.
const char *self_spot_post(const char *json);

// Bench test only: send to a catcher on the LAN instead of POTA. Kept in RAM,
// gone at reboot. url must be http:// to a private address; "" restores POTA.
bool self_spot_set_test_url(const char *url);
bool self_spot_is_test(void);

// The last post: still going, and what it ended with ("" until it has).
bool self_spot_busy(void);
const char *self_spot_result(void);
