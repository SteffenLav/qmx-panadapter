// F32 activators on the air and F33 places nearby: one full-screen list.
#pragma once

void field_list_show_on_air(void);   // tap a row: tune to that station
// Tap a row: fill the Activation window. The list opens filtered on sig, the
// programme of the selected activation button.
void field_list_show_places(const char *sig);
