// F36 (Michael KZ4LY): keyboard and memory text at one speed, the paddle at
// another. The QMX has ONE keyer speed (KS), so the Tab5 switches it around a
// send and switches it back.
//
// Measured on a QMX 1_04_004, 2026-12-13: KS acts at once, also on text already
// in the radio's KY buffer, and the radio keeps KS over a power cycle. So the
// paddle speed is restored only after the last character, and the caller must
// remember it across a restart.
//
// No ESP dependencies: test/cw_speed_harness.c compiles this on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool    over;        // the radio is at the send speed
    int     key_wpm;     // the paddle speed to go back to (0 = straight key)
    int     applied_wpm; // what was last asked of the radio, <=0 unknown
    int64_t idle_us;     // when the radio was first seen idle, 0 = busy
} cw_speed_t;

// A chunk is waiting to go. radio_wpm = last KS read-back (-1 unknown),
// send_wpm = the setting (0 = same as the paddle). Returns the speed to write
// before the chunk, or -1 for none.
int cw_speed_before_send(cw_speed_t *s, int radio_wpm, int send_wpm);

// Nothing is waiting. busy = a chunk is queued, in flight or still keying.
// Returns the paddle speed to write once the radio has been idle for one long
// character, or -1.
int cw_speed_poll(cw_speed_t *s, bool busy, int64_t now_us);
