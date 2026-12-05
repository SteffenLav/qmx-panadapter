#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// FT8/FT4 Roster window (issue 25, Dan AD8LV): what the decode list shows,
// judged against the operator's log and LoTW. Opened by the "Roster" button
// in the Options window, over it. Saves only the roster fields of
// ft8_filters_t, starting from the saved struct.
void ft8_roster_modal_show(void);

#ifdef __cplusplus
}
#endif
