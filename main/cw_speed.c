// See cw_speed.h.
#include "cw_speed.h"

// The longest character is "0": 19 units plus the 3-unit gap. One unit is
// 1200/WPM milliseconds. The radio can report "0 characters left" while the
// last one is still being keyed.
#define HOLD_US_AT_1_WPM 26400000LL

int cw_speed_before_send(cw_speed_t *s, int radio_wpm, int send_wpm)
{
    s->idle_us = 0;
    if (!s->over) {
        if (send_wpm <= 0 || radio_wpm < 0 || radio_wpm == send_wpm) return -1;
        s->over        = true;
        s->key_wpm     = radio_wpm;
        s->applied_wpm = send_wpm;
        return send_wpm;
    }
    int target = send_wpm > 0 ? send_wpm : s->key_wpm;
    if (target == s->applied_wpm) return -1;
    s->applied_wpm = target;
    return target;
}

int cw_speed_poll(cw_speed_t *s, bool busy, int64_t now_us)
{
    if (!s->over) return -1;
    if (busy) { s->idle_us = 0; return -1; }
    if (!s->idle_us) { s->idle_us = now_us; return -1; }
    int wpm = s->applied_wpm > 0 ? s->applied_wpm : 20;
    if (now_us - s->idle_us < HOLD_US_AT_1_WPM / wpm) return -1;
    s->over = false;
    return s->key_wpm;
}
