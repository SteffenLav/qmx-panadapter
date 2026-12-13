#ifndef UI_THEME_H
#define UI_THEME_H

#include "lvgl.h"
#include <string.h>
#include <ctype.h>
#include <stdint.h>

/* Physical-keyboard bridge hooks (implemented in ui.c). Declared here so the
 * textarea-styling helper below can register focus tracking without every
 * modal needing to know about the keyboard. */
void ui_kbd_note_focus(lv_obj_t *ta);
void ui_kbd_note_unfocus(lv_obj_t *ta);
void ui_kbd_set_buttons(lv_obj_t *save_btn, lv_obj_t *cancel_btn);
// Let the physical keyboard's arrows / PgUp / PgDn scroll this object while it
// is the visible one. Register once at build time; deletion deregisters.
void ui_kbd_add_scrollable(lv_obj_t *obj);

/*
 * Shared colour tokens for the panadapter UI. Goal: collapse the many
 * near-duplicate greys/blues that accumulated as screens were added
 * one at a time, without flattening the existing two-tier shape
 * hierarchy (full modals vs. anchored top-bar dropdowns).
 *
 * Staged migration - see CLAUDE.md UI theme notes. This first pass
 * only introduces the "primary" action-blue token and migrates the
 * worst offenders (the "9 blues"). Remaining clusters (gold/orange
 * accent split, grey consolidation, surface/border unification) come
 * in follow-up passes.
 */

/* Surfaces / borders (full modals) */
#define UI_COLOR_SURFACE        0x1c2128
#define UI_COLOR_SURFACE_RAISED 0x252b33
#define UI_COLOR_BORDER         0x555555

/* Full-screen modal scrim (the dark overlay behind every modal/popup panel).
 * Was LV_OPA_70 (~70%) everywhere, too opaque to see anything behind a
 * modal - dropped to ~40% (2026-06-30 feedback) so the spectrum/waterfall
 * stays visible through it, particularly useful with the freq pad's small
 * size (see ui.c freq_popup_build) where the whole point of shrinking it is
 * to see what's behind. Single shared token so every modal's scrim moves
 * together if this needs tuning again. */
#define UI_OPA_MODAL_SCRIM      LV_OPA_40

/* Primary action blue (drawer presets, FT8 pounce/transmit accents,
 * memory recall, CQ field add button, TX-slot parity buttons). */
#define UI_COLOR_PRIMARY        0x2a6fb0
#define UI_COLOR_PRIMARY_BORDER 0x4a9fe0

/* Status colours */
#define UI_COLOR_SUCCESS        0x2e8b3a
#define UI_COLOR_SUCCESS_BORDER 0x4caf50
#define UI_COLOR_DANGER         0x962020
#define UI_COLOR_DANGER_BORDER  0xc04040

/* Accent - semantic split: gold for passive selection/VFO/highlight,
 * a distinct warm colour reserved for TX-on-air-only cues. */
#define UI_COLOR_ACCENT_GOLD    0xffd700
// The mouse pointer's "this is clickable" tint. Bright green DELIBERATELY, and
// deliberately not UI_COLOR_PRIMARY: blue already means button, panel, header and
// BT-connected in this UI, so one more blue would say nothing (operator, v1.8.0).
#define UI_COLOR_POINTER_HOT    0x00ff66

// "This surface is clickable, but do NOT tell the operator it is."
//
// For the things you click to DISMISS or to DRAG rather than to press: a modal
// backdrop, the drawer's own body, a band-plan or slider track. They are all
// genuinely clickable, and reporting them turned the green pointer into a
// pointer that is green nearly everywhere, which says nothing (operator,
// v1.8.0). Set it on the surface itself; children are judged on their own.
#define UI_FLAG_NOT_HOT         LV_OBJ_FLAG_USER_1
#define UI_COLOR_TX_ACTIVE      0xff6020

/* Text */
#define UI_COLOR_TEXT           0xffffff
#define UI_COLOR_TEXT_SECONDARY 0xc0c0c0

// Bluetooth glyph in the bottom bar. Three states, because "the radio is up"
// and "actually connected to something" are different facts and the operator
// needs to tell them apart at a glance (operator, 2026-08-28):
//   OFF   - faint grey, the radio is not running (still drawn, as a landmark)
//   IDLE  - YELLOW, the radio is up but no mouse is talking to us
//   ON    - Bluetooth blue, a mouse is connected and driving the cursor
//
// IDLE was a white-ish grey and read as another dim glyph beside the OFF one -
// two states that mean opposite things looked nearly the same. Yellow separates
// them at a glance and carries the right sense: something is running and
// waiting.
//
// ⚠ IDLE means "no mouse is CONNECTED", which covers a mouse that has gone to
// sleep (a BLE mouse terminates the link rather than idling on it - see the
// connect handler in bt_hid_mouse.c), one out of range, and one that was never
// paired at all. The colour cannot tell those apart and does not claim to.
//
// ⛔ The glyph reports the RADIO, never the bt_mouse_en setting (#270, Don
// N2VGU) - the setting only takes effect at the next boot, so driving the icon
// from it greys out a radio that is still transmitting. util/status.c and
// /api/status's bt.en both read bt_hid_mouse_started().
// The drawer's "BT changed - Please restart" button. Amber, and NOT
// UI_COLOR_PRIMARY: a blue button is one more control to press, and this is a
// statement that the switch and the running radio disagree. It breathes for the
// same reason - the operator's call, 2026-08-28, after a plain blue "Restart
// now" was judged too easy to walk past.
#define UI_COLOR_BT_RESTART 0xffb020

#define UI_COLOR_BT_OFF  0x505050
#define UI_COLOR_BT_IDLE 0xffd040
#define UI_COLOR_BT_ON   0x3d8cff
#define UI_COLOR_TEXT_MUTED     0x808890

/* Neutral keyboard/keypad button background (was a mix of 0x2A2A2A
 * and 0x303030 across the on-screen keyboards and freq keypad). */
#define UI_COLOR_KEY_BG         0x2a2a2a

/* Per-mode colours, shared between the freq keypad's DiGi/USB/LSB/CW
 * mode-select row and the memory-channel grid (so a channel's button
 * colour matches what selecting that mode looks like in the freq pad).
 * CW and DiGi are aligned exactly to the band-plan strip's CW/DIGI colours
 * (util/bandplan.c bandplan_seg_color()) so the same mode reads as the same
 * colour everywhere in the UI - keep these two in sync with that function
 * if either changes. USB/LSB have no band-plan equivalent (the strip only
 * has one "Phone" colour for both) so they're independent, chosen to be
 * clearly distinct from CW/DiGi and from each other. All four (plus the
 * band-plan strip's own colours) were dimmed ~30% from their original,
 * too-bright values (2026-06-30 feedback). */
#define UI_COLOR_MODE_DIGI 0xB37724  /* amber     — matches bandplan BP_DIGI */
#define UI_COLOR_MODE_CW   0x2477B3  /* blue      — matches bandplan BP_CW */
/* Brightened 2026-09-16 (operator: "the SB colour is almost invisible on
 * black background") - the 2026-06-30 dim pass (see comment above) went too
 * far for this one specifically. Every other mode colour here sits on a
 * dark background too (freq keypad, memory grid, spots lane tag, band-plan
 * strip), so this needed to move for ALL of them, not just one caller - the
 * whole reason this is one shared constant rather than four local copies. */
#define UI_COLOR_MODE_USB  0xD9634B  /* brick red/brown — was steel blue, too close to CW's blue */
#define UI_COLOR_MODE_LSB  0x633079  /* purple */
#define UI_COLOR_MODE_WSPR 0x3D8C40  /* green     — ui/spot_map_view.c's third self-spotting source, no bandplan analogue to match */

/* THE SAME COLOUR CANNOT BE BOTH A FILL AND TEXT ON BLACK, and that is what
 * the left drawer asked UI_COLOR_MODE_CW to be.
 *
 * Everywhere the colours above are used - the band-plan strip, the freq
 * keypad's mode row, the memory grid, the spots-lane tag - they are a FILL,
 * with a label drawn ON them. The strip's label is bright white, and the
 * comment where it is created records why: the 2026-06-30 dim pass took the
 * segment colours far enough down that dark text no longer read on them. A
 * fill under white text therefore has to stay dark.
 *
 * The left drawer uses them the other way round: the label IS the colour and
 * it sits on the near-black 0x262c34 button. Measured against that
 * background, CW's fill blue is the dimmest of the six entries at 2.9:1,
 * which is the same complaint that got USB brightened on 2026-09-16.
 *
 * Brightening UI_COLOR_MODE_CW itself does not fix it, it swaps it: the
 * drawer label goes 2.9 -> 5.0 and the strip's white-on-blue goes 4.8 -> 2.8.
 * Measured, not estimated. So the text use gets its own constant and the fill
 * is left exactly where it was. Same hue (204 deg against 205), raised in
 * value until it reads at 6.2:1 - alongside JS8's 6.0 and FT4's 6.4, so no
 * one entry in that stack is the dim one.
 *
 * WSPR got the same treatment in the same change. It is one row below CW in
 * that stack at 3.4:1 and is the identical defect - a fill colour asked to be
 * text - so fixing only the entry that was pointed at would have left the
 * next-dimmest label in the same drawer for someone to report again. Same
 * hue (122 deg), same 6.2:1 target. Its fill is likewise untouched: WSPR has
 * no band-plan segment, but it IS a fill in the spots lane and the memory
 * grid, and those draw on it exactly as the strip does. */
#define UI_COLOR_MODE_CW_TEXT   0x5CB4F0  /* CW blue,  for text on a dark button */
#define UI_COLOR_MODE_WSPR_TEXT 0x5CC060  /* WSPR green, same */
#define UI_COLOR_MODE_PIC_TEXT  0x5FE0A0  /* NavTex and WeFax: receive only */
#define UI_COLOR_MODE_RTTY_TEXT 0xE08AE0  /* RTTY pink, text on a dark button and the page title (R006) */
#define UI_COLOR_MODE_AM   0x1F8A8A  /* teal      — no bandplan analogue either (AM lives inside
                                        the Phone segments), and the five mode
                                        colours have to be told apart at a glance
                                        in a 56 px memory-grid cell: kept clear of
                                        CW's 0x2477B3 blue and WSPR's green. */

/* Map a mode string (as stored in mem_slot_t.mode / used by the freq pad's
 * mode row) to its colour. Substring match so "DiGi"/"FT8"/"FT4"/"RTTY" all
 * land on the DiGi colour without the caller having to enumerate every
 * digital sub-mode name the QMX reports. Falls back to UI_COLOR_KEY_BG for
 * anything unrecognized (FM and not-yet-seen modes). */
static inline uint32_t ui_theme_mode_color(const char *mode)
{
    if (!mode || !mode[0]) return UI_COLOR_KEY_BG;
    if (strstr(mode, "DiGi") || strstr(mode, "DIGI") || strstr(mode, "FT8") ||
        strstr(mode, "FT4")  || strstr(mode, "RTTY"))           return UI_COLOR_MODE_DIGI;
    if (strstr(mode, "USB"))                                    return UI_COLOR_MODE_USB;
    if (strstr(mode, "LSB"))                                    return UI_COLOR_MODE_LSB;
    if (strstr(mode, "CW"))                                     return UI_COLOR_MODE_CW;
    /* After the rest: no other mode string the QMX reports contains "AM". */
    if (strstr(mode, "AM"))                                     return UI_COLOR_MODE_AM;
    return UI_COLOR_KEY_BG;
}

/* Textareas and keyboards default to LVGL's light theme (near-white)
 * unless explicitly restyled - these helpers apply the dark theme. */
/* Route a textarea's focus lifecycle to the physical-keyboard bridge so typed
 * characters land in whichever field the user last tapped. FOCUSED makes this
 * textarea the keyboard target; DEFOCUSED/DELETE clear it (DELETE prevents the
 * keyboard task from touching a freed object). */
static inline void ui_theme_ta_kbd_focus_cb(lv_event_t *e)
{
    lv_obj_t *ta = (lv_obj_t *)lv_event_get_target(e);
    if (lv_event_get_code(e) == LV_EVENT_FOCUSED) {
        ui_kbd_note_focus(ta);
    } else {
        ui_kbd_note_unfocus(ta);
    }
}

static inline void ui_theme_style_textarea(lv_obj_t *ta)
{
    lv_obj_add_event_cb(ta, ui_theme_ta_kbd_focus_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(ta, ui_theme_ta_kbd_focus_cb, LV_EVENT_DEFOCUSED, NULL);
    lv_obj_add_event_cb(ta, ui_theme_ta_kbd_focus_cb, LV_EVENT_DELETE, NULL);

    lv_obj_set_style_bg_color(ta, lv_color_hex(UI_COLOR_KEY_BG), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(UI_COLOR_TEXT), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(ta, 1, 0);

    /* Blinking line-cursor, shown only in the focused field (not every field at
     * once - that was confusing with multiple text entries on screen), and only
     * AFTER the operator has selected one. Nothing pre-focuses a field on modal
     * open any more: the blink is the acknowledgement that a touch landed and
     * that this is where typing will go. See the tombstone below. */
    lv_obj_set_style_bg_opa(ta, LV_OPA_TRANSP, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_color(ta, lv_color_hex(UI_COLOR_ACCENT_GOLD), LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_anim_duration(ta, 500, LV_PART_CURSOR | LV_STATE_FOCUSED);
}

/* ⛔ REMOVED - do not bring this back. It used to pre-focus a modal's first
 * field so "its cursor blinks immediately without the user tapping in first",
 * and that cursor was a LIE in two ways:
 *
 *  - lv_obj_add_state(LV_STATE_FOCUSED) paints the cursor but does NOT send
 *    LV_EVENT_FOCUSED, which is what records the field as the typing target.
 *    So the blinking field was not necessarily the one that would receive
 *    keystrokes.
 *  - and it blinked before the operator had chosen anything, so it could not
 *    mean "type here" - which is the one job a cursor has.
 *
 * The operator's rule, and it is the right one: no cursor when a modal opens,
 * a cursor once a field is selected. That makes the blink an acknowledgement
 * of a touch rather than decoration - which matters most with a Bluetooth
 * keyboard, where nothing else on screen confirms the tap landed. */

static inline void ui_theme_style_keyboard(lv_obj_t *kb)
{
    lv_obj_set_style_bg_color(kb, lv_color_hex(UI_COLOR_SURFACE), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(kb, lv_color_hex(UI_COLOR_BORDER), 0);
    lv_obj_set_style_border_width(kb, 1, 0);

    /* ⛔ THE KEY FILL LIVES HERE NOW, AND NOT IN TEN COPIES.
     *
     * Every panel with a keyboard used to open with the same fifteen lines -
     * a file-static lv_style_t, an inited flag, and an lv_obj_add_style() on
     * LV_PART_ITEMS - copied from the panel written before it. js8_text_modal
     * says so in its own comment: "copied here from ft8_filter_modal.c rather
     * than reinvented".
     *
     * activation_modal.c was the one that did NOT get the block, so its keys
     * fell back to the LVGL default theme's fill while every other panel drew
     * the dark key. Operator, 2026-10-31: "Activation keyb is NOT the usual
     * keyb style we use". That is what a hand-copied block costs - not the
     * nine that were right, the tenth that was never written.
     *
     * Two of the copies had also drifted: a literal 0x505050 border where the
     * rest read UI_COLOR_BORDER (0x555555). Five units is nothing on the
     * glass; it is the drift itself that matters, because it shows the copies
     * were being maintained separately.
     *
     * Every one of those panels already called THIS function, so moving the
     * style in fixes the missing case and deletes the other ten.
     *
     * The style is function-local static: one per translation unit that uses
     * the keyboard, which is a handful of structs and never freed - the same
     * lifetime the file-static copies had. */
    static lv_style_t s_kb_key;
    static bool s_kb_key_inited = false;
    if (!s_kb_key_inited) {
        lv_style_init(&s_kb_key);
        lv_style_set_bg_color(&s_kb_key, lv_color_hex(UI_COLOR_KEY_BG));
        lv_style_set_bg_opa(&s_kb_key, LV_OPA_COVER);
        lv_style_set_text_color(&s_kb_key, lv_color_hex(UI_COLOR_TEXT));
        lv_style_set_border_width(&s_kb_key, 1);
        lv_style_set_border_color(&s_kb_key, lv_color_hex(UI_COLOR_BORDER));
        s_kb_key_inited = true;
    }
    lv_obj_add_style(kb, &s_kb_key, LV_PART_ITEMS);

    /* KEY LABELS BIG ENOUGH TO READ OUTSIDE.
     *
     * Don WB0LQW, 2026-10-22, about the Activation panel: "I love the little
     * keyboard that appears in Settings--Activation. The only problem is I
     * have trouble reading the key chars, especially when I am outside."
     *
     * Set HERE rather than in activation_modal.c, because the keyboard he is
     * looking at is the same object every other panel uses - WiFi, FT8 free
     * text, the lot - and they are all read in the same daylight. Fixing only
     * the one he happened to name would leave the identical complaint waiting
     * in the next panel.
     *
     * The keys are ~70 px tall at the 280 px keyboard height, so the default
     * label was small relative to its own key rather than small in absolute
     * terms - there is room for this without touching any layout.
     *
     * He also asked for bold. LVGL's built-in Montserrat ships ONE weight, so
     * size is the only lever here without adding a font to the binary; saying
     * so is better than quietly giving him half of what he asked for. */
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_28, LV_PART_ITEMS);

    /* The default theme draws "checked" keys (active mode toggle, shift,
     * etc.) with a bright primary-colour fill - override to keep the same
     * dark key background used everywhere else. CHECKED is repurposed by
     * the shift-cycle below to mark the "Abc" pending-shift state on the
     * shift key only, shown via gold text rather than a highlight fill.
     *
     * ⛔ "THE SHIFT KEY ONLY" IS AN INVARIANT WE HAVE TO MAINTAIN, NOT A
     * FACT ABOUT LVGL. Reported by the operator 2026-10-21: "as soon as i
     * start using the on screen keyb more than the Abc key turn yellow".
     * LVGL's own default_kb_ctrl_lc_map / _uc_map / _spec_map set
     * LV_BUTTONMATRIX_CTRL_CHECKED on the row-4 keys `_` and `-`, on `.` `,`
     * `:`, and on both arrow keys - so a freshly loaded default map paints
     * five or seven keys gold before we touch anything.
     * lv_keyboard_def_event_cb() reloads that map on EVERY mode change, so
     * clearing the bits once at attach time is not enough; see
     * ui_theme_kb_clear_stray_checked(). */
    lv_obj_set_style_bg_color(kb, lv_color_hex(UI_COLOR_KEY_BG), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    /* ⛔ WAS GOLD, AND THAT IS THE WHOLE BUG. LVGL defines
     *
     *   #define LV_KEYBOARD_CTRL_BUTTON_FLAGS (LV_BUTTONMATRIX_CTRL_NO_REPEAT |
     *                                          LV_BUTTONMATRIX_CTRL_CLICK_TRIG |
     *                                          LV_BUTTONMATRIX_CTRL_CHECKED)
     *
     * so EVERY control key - 1#, the shift key, the keyboard icon, OK - is
     * CHECKED by definition, and the default maps add CHECKED to `_` `-` `.`
     * `,` `:`, both arrows, backspace and enter on top. Gold on CHECKED paints
     * all of them, which is what the operator photographed on 2026-10-21.
     *
     * ⚠ MY FIRST FIX WAS WRONG AND CHANGED NOTHING ON THE GLASS. It added
     * more lv_buttonmatrix_clear_button_ctrl_all(CHECKED) calls, on the theory
     * that a reloaded default map was restoring the bits. But apply_state()
     * ALREADY cleared them on attach and on every state change - if that call
     * had the assumed effect the keys would never have been gold in the first
     * place. Flashed, looked at, unchanged: "No changes at all to the keyb".
     *
     * So do not depend on the flag at all. CHECKED keys get the ordinary key
     * text colour, and the pending-shift state is shown where it always
     * actually was - the shift key's own label, abc / Abc / ABC. */
    lv_obj_set_style_text_color(kb, lv_color_white(), LV_PART_ITEMS | LV_STATE_CHECKED);
}

/* iPad-style 3-state shift key: abc -> Abc -> ABC -> abc, shown via the
 * shift key's own label text. "Abc" types ONE capital letter then reverts
 * to abc; "ABC" is a caps-lock that stays until pressed again. All keys
 * keep the same dark background in every state - "Abc" is distinguished
 * only by the shift key's label being shown in gold (via LV_STATE_CHECKED,
 * repurposed for this - see ui_theme_style_keyboard).
 *
 * State is stored packed into the keyboard's user_data as
 * (shift_btn_id << 3) | (state << 1) | active, where shift_btn_id is the
 * button-matrix index of the shift key in the TEXT-mode map, state: 0=abc,
 * 1=Abc (pending), 2=ABC, and active marks "the TEXT map currently has our
 * custom shift label applied" (cleared while the keyboard is showing the
 * 1# number/special layout, which has a different map - see
 * ui_theme_kb_shift_cb). */
static inline void ui_theme_kb_apply_state(lv_obj_t *kb, int state, uint32_t shift_btn)
{
    lv_keyboard_mode_t mode = (state == 0) ? LV_KEYBOARD_MODE_TEXT_LOWER : LV_KEYBOARD_MODE_TEXT_UPPER;
    lv_keyboard_set_mode(kb, mode);

    if (shift_btn != LV_BUTTONMATRIX_BUTTON_NONE) {
        static const char *labels[3] = {"abc", "Abc", "ABC"};
        const char * const *map = lv_buttonmatrix_get_map(kb);

        /* Copy the map's pointer array, swapping in our label for the
         * shift key. lv_buttonmatrix_set_map() copies this array into its
         * own storage and (since the button count is unchanged) leaves
         * ctrl_bits - including widths - untouched. */
        static const char *map_buf[64];
        uint32_t n = 0, btn = 0;
        while (map[n][0] != '\0' && n < 62) {
            map_buf[n] = map[n];
            if (map[n][0] != '\n') {
                if (btn == shift_btn) map_buf[n] = labels[state];
                btn++;
            }
            n++;
        }
        map_buf[n] = map[n]; /* "" terminator */

        lv_buttonmatrix_set_map(kb, map_buf);

        /* CHECKED is repurposed (see ui_theme_style_keyboard) to render the
         * shift key's label in gold while in the "Abc" pending state -
         * same background as every other key. */
        lv_buttonmatrix_clear_button_ctrl_all(kb, LV_BUTTONMATRIX_CTRL_CHECKED);
        if (state == 1) lv_buttonmatrix_set_button_ctrl(kb, shift_btn, LV_BUTTONMATRIX_CTRL_CHECKED);
    }

    lv_obj_set_user_data(kb, (void *)(intptr_t)((shift_btn << 3) | ((uint32_t)state << 1) | 1u));
}

/* Re-assert "CHECKED means the pending shift key, and nothing else".
 *
 * Call after anything that may have reloaded a default map - that is, after
 * lv_keyboard_def_event_cb(), which calls lv_keyboard_set_mode() for the
 * "abc"/"1#" keys. Cheap: two buttonmatrix calls, no redraw unless a bit
 * actually changed. */
static inline void ui_theme_kb_clear_stray_checked(lv_obj_t *kb, int state, uint32_t shift_btn)
{
    lv_buttonmatrix_clear_button_ctrl_all(kb, LV_BUTTONMATRIX_CTRL_CHECKED);
    if (state == 1 && shift_btn != LV_BUTTONMATRIX_BUTTON_NONE)
        lv_buttonmatrix_set_button_ctrl(kb, shift_btn, LV_BUTTONMATRIX_CTRL_CHECKED);
}

/* Find the shift key's button-matrix index in the keyboard's CURRENT map
 * (must be the TEXT lower/upper layout - both place "abc"/"ABC" at the
 * same slot). */
static inline uint32_t ui_theme_kb_find_shift_btn(lv_obj_t *kb)
{
    const char * const *map = lv_buttonmatrix_get_map(kb);
    uint32_t shift_btn = LV_BUTTONMATRIX_BUTTON_NONE, btn = 0;
    for (uint32_t i = 0; map[i][0] != '\0'; i++) {
        if (map[i][0] == '\n') continue;
        if (strcmp(map[i], "abc") == 0 || strcmp(map[i], "ABC") == 0) { shift_btn = btn; break; }
        btn++;
    }
    return shift_btn;
}

/* Sole VALUE_CHANGED handler for a caps-cycle keyboard (LVGL's built-in
 * lv_keyboard_def_event_cb is removed in attach below, and we invoke it
 * ourselves for normal keys). This ordering is the whole point: the built-in
 * handler types ANY button label it doesn't recognise as a control key
 * ("abc"/"ABC"/"1#"/symbols are recognised, nothing else is), so when the shift
 * key shows the pending "Abc" label, the built-in handler would insert literal
 * "Abc" into the field (the v0.15.12 keyboard bug: tapping Abc->ABC typed
 * "Abc"). By driving the shift key entirely here and never passing it to the
 * default handler, the label is never typed - regardless of field state
 * (a delete-after-type fix would corrupt a max-length-full field). */
static inline void ui_theme_kb_shift_cb(lv_event_t *e)
{
    lv_obj_t *kb = lv_event_get_target(e);
    uintptr_t packed = (uintptr_t)lv_obj_get_user_data(kb);
    int active = (int)(packed & 0x1);
    int state = (int)((packed >> 1) & 0x3);
    uint32_t shift_btn = (uint32_t)(packed >> 3);

    uint32_t btn_id = lv_buttonmatrix_get_selected_button(kb);
    if (btn_id == LV_BUTTONMATRIX_BUTTON_NONE) return;

    lv_keyboard_mode_t mode = lv_keyboard_get_mode(kb);
    bool text_mode = (mode == LV_KEYBOARD_MODE_TEXT_LOWER ||
                      mode == LV_KEYBOARD_MODE_TEXT_UPPER);

    /* The shift key drives our 3-state cycle and must NEVER reach the default
     * handler (which would type its "Abc" pending label). We do the mode +
     * label change ourselves and stop here. */
    if (text_mode && active && btn_id == shift_btn) {
        ui_theme_kb_apply_state(kb, (state + 1) % 3, shift_btn);
        return;
    }

    /* Every other key: let LVGL's built-in handler do its normal thing - type
     * the character (in whatever mode we're in: upper while state 1/2),
     * backspace, OK/ready, or switch to/from the 1# number layout. */
    lv_keyboard_def_event_cb(e);

    lv_keyboard_mode_t new_mode = lv_keyboard_get_mode(kb);
    if (new_mode != LV_KEYBOARD_MODE_TEXT_LOWER &&
        new_mode != LV_KEYBOARD_MODE_TEXT_UPPER) {
        /* Switched to the 1# number/special layout (a different map where our
         * shift index no longer applies): clear the gold pending highlight and
         * mark inactive so the text layout reinitialises to "abc" on return. */
        lv_buttonmatrix_clear_button_ctrl_all(kb, LV_BUTTONMATRIX_CTRL_CHECKED);
        lv_obj_set_user_data(kb, (void *)(intptr_t)((shift_btn << 3) | 0u));
        return;
    }

    if (!active) {
        /* Just returned to the text layout from the number pad (the default
         * handler processed the "abc" key): re-find the shift key in the fresh
         * map and reset the cycle to lowercase. */
        ui_theme_kb_apply_state(kb, 0, ui_theme_kb_find_shift_btn(kb));
        return;
    }

    if (state == 1 && btn_id != shift_btn) {
        /* Pending single-shift consumed by a normal key (the default handler
         * just typed it in upper case): drop back to lowercase for the next.
         * apply_state() re-asserts the CHECKED invariant itself. */
        ui_theme_kb_apply_state(kb, 0, shift_btn);
        return;
    }

    /* Still in the same state, but the default handler may have reloaded the
     * map underneath us and with it LVGL's own CHECKED bits on `_ - . , :`
     * and the arrows. This is the line that keeps the gold on the shift key
     * alone. */
    ui_theme_kb_clear_stray_checked(kb, state, shift_btn);
}

/* Attach the iPad-style shift-cycle behaviour to a keyboard. Removes LVGL's
 * built-in VALUE_CHANGED handler and installs ours as the sole handler (which
 * calls the built-in one explicitly for non-shift keys). Always starts at
 * "abc" (lowercase), regardless of the keyboard's mode before this call. */
static inline void ui_theme_keyboard_attach_caps_cycle(lv_obj_t *kb)
{
    lv_obj_remove_event_cb(kb, lv_keyboard_def_event_cb);
    ui_theme_kb_apply_state(kb, 0, ui_theme_kb_find_shift_btn(kb));
    lv_obj_add_event_cb(kb, ui_theme_kb_shift_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

/* Same as above but starts in the ABC (caps-lock) state. Use for fields
 * where input is always uppercase: callsigns, Maidenhead grids, FT8 CQ
 * messages. The user can still tap the shift key to cycle down to Abc/abc. */
static inline void ui_theme_keyboard_attach_caps_cycle_upper(lv_obj_t *kb)
{
    lv_obj_remove_event_cb(kb, lv_keyboard_def_event_cb);
    ui_theme_kb_apply_state(kb, 2, ui_theme_kb_find_shift_btn(kb));
    lv_obj_add_event_cb(kb, ui_theme_kb_shift_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

/* Same as above but starts in the "Abc" pending-shift state: the first
 * letter typed comes out capitalized, then it reverts to lowercase for the
 * rest (matching how someone naturally starts a free-text label/name).
 * Use for fields where a capitalized-first-word convention reads better
 * than starting in either full lowercase or full caps-lock - e.g. the
 * memory-channel label field. */
static inline void ui_theme_keyboard_attach_caps_cycle_pending(lv_obj_t *kb)
{
    lv_obj_remove_event_cb(kb, lv_keyboard_def_event_cb);
    ui_theme_kb_apply_state(kb, 1, ui_theme_kb_find_shift_btn(kb));
    lv_obj_add_event_cb(kb, ui_theme_kb_shift_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

#endif /* UI_THEME_H */

/* Show a modal's on-screen keyboard, unless a Bluetooth keyboard is connected
 * and doing the job (#273). Use this instead of clearing LV_OBJ_FLAG_HIDDEN by
 * hand, so the decision stays in one place. */
void ui_osk_show(lv_obj_t *kb);
