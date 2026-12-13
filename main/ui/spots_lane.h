#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

// Source colours, shared with the settings-drawer checkboxes (ui.c's
// DRAWER_SEC_SPOTS) so a checkbox's label text and the spot it toggles can
// never show two different colours for the same thing. POTA/DX-cluster/SOTA
// all currently share COL_POTA - see spots_lane.c's own comment on the
// colour table for why (no source-specific hue exists yet for the latter
// two). Defined here rather than left file-local in spots_lane.c precisely
// so a second file can reference them instead of re-typing the hex.
#define SPOTS_COL_POTA 0xFFC864
#define SPOTS_COL_RBN  0x70FF90

// Live POTA/RBN spots drawn at their frequency as a SEE-THROUGH overlay on the
// spectrum - the FlexRadio/SmartSDR convention: a bright callsign with a thin
// vertical line dropping from it to the frequency axis, so the line points at the
// frequency the spot is on.
//
// This replaced a dedicated 36 px strip between the spectrum and the frequency
// axis (operator's call, 2026-08-05, after seeing both). The overlay is the
// better trade: it reads the way every other panadapter does, and it gives those
// 36 px back to the waterfall.
//
// The callsign block is centred on the middle of the spectrum and the lines run
// from there DOWN to the axis. See-through comes from the line being 2 px wide
// rather than from dimming it - line and callsign are drawn at the same opacity
// so they read as one object.
//
// Implementation note that matters: the spots are LVGL objects composited over
// the spectrum canvas, NOT drawn into it. The render task rewrites that canvas
// at 30 Hz, so anything drawn in would be erased on the next frame.
//
// The overlay container is deliberately NOT clickable, and only the callsign
// labels are - otherwise a transparent object covering the whole spectrum would
// swallow tap-to-tune and pinch-zoom. Tapping the callsign itself is also how
// Flex does it.
//
// The visible window is fed in by ui.c from update_freq_axis_labels(), so the x
// mapping is the SAME one the axis labels use. If the two ever drifted, a spot
// would point at the wrong frequency under a correct axis - the one failure mode
// that makes this feature worse than not having it.

// Build the overlay. (x spans the display; `y`/`h` are the spectrum's own rect.)
void spots_lane_build(lv_obj_t *parent, int y, int h);

// Follow the spectrum when the operator drags the spectrum/waterfall split
// (T216). Same `y`/`h` meaning as spots_lane_build. The label block is centred
// on the spectrum's middle, so this must be called or the callsigns stay at the
// old centre - a copy of the height lives here as well as in ui.c.
void spots_lane_set_geometry(int y, int h);

// Publish the currently visible frequency window. Call from wherever the
// frequency axis is recomputed so the two can never disagree.
void spots_lane_set_view(uint32_t lo_hz, uint32_t hi_hz);

// Show/hide as a whole - the lane belongs to the panadapter page only.
void spots_lane_set_visible(bool visible);

// The strip object, so the page-transition code can slide and hide it exactly
// like the other panadapter panes. NULL before spots_lane_build().
lv_obj_t *spots_lane_obj(void);

// Screen y of the topmost callsign's hit area. The top-bar dropdown hit-zones
// are cut off just above this so they cannot swallow taps meant for a spot -
// derived rather than hard-coded so a change to the font, the row height or the
// row count moves the cut-off with it instead of silently re-creating the
// conflict. 0 before spots_lane_build().
int spots_lane_top_hit_y(void);

// Verify the frequency->x mapping, the age fade and the row packing against
// known values, logging PASS or the individual failures. Runs at boot: the lane
// is pure geometry, which is the part that cannot be checked by re-reading the
// code, and a wrong mapping would point callsigns at the wrong frequencies while
// looking perfectly plausible.
void spots_lane_selftest(void);

// Slide the whole lane sideways by off px, or 0 to put it back. Called only
// by the pan gesture: the lane's spots are positioned from a view that does
// not move until the drag is released, so without this the callsigns sit
// still over a spectrum that is sliding under them.
void spots_lane_set_stroll_x(int off);

// Tune to a spot exactly as a tap on its label does (F32 list).
void spots_lane_tune(const char *call, uint8_t mode, uint32_t freq_hz);
