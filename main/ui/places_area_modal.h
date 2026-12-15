#pragma once
#ifdef __cplusplus
extern "C" {
#endif
// F12: "Store area" dialog. Opened from the Area button of the Places list.
// The operator types a Maidenhead grid (4 or 6 characters); places_preload()
// fetches that area and keeps it on the card for later, offline use.
void places_area_modal_show(void);
#ifdef __cplusplus
}
#endif
