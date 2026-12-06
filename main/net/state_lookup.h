// State/province callbook lookup for the FT8 roster (issue 25 item 1).
//
// A station the roster cannot place from its call or grid (subdiv.h) is
// looked up here, in the background, and the answer is cached for the
// session:
//   US (291, 6, 110): callook.info (free, no account), then HamQTH us_state.
//   RU (54, 15):      HamQTH oblast.
// HamQTH needs a free account, typed by the operator on the web page. There
// is no callbook source for JA, CN, MX or DE prefectures/provinces; those
// come only from the STATE field of a logged or confirmed QSO.
//
// The cache feeds three places, through hooks set by state_lookup_start():
//   award_idx (subdivision of a decode/log record), award (the want queue),
//   adif_log (STATE written into a new QSO - a callbook answer, never a guess).
// Lookups run only while the roster chases a State group (roster_sub_groups).
#pragma once

void        state_lookup_start(void);
// "off", "no account", "ok", "login failed", "rejected" - for the web page.
const char *state_lookup_hamqth_status(void);
