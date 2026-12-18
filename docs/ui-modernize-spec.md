# "Modernize this window" — spec

Trigger: the operator says "Modernize this window" or "Modernize this page".
Reference implementation: `main/ui/webradio_modal.c` (2026-12-18). Copy its
helpers (`make_badge`, `badge_color`, `paint_chips`, `eq_cb`) instead of
re-inventing them.

## Goal
Friendly, not technical. A user should smile. Keep every function and every
behaviour; change only look and layout.

## Rules
1. Group content in **cards**: radius 20-22, fill ~0x16314d, border 2 px ~0x2a4b6e, no scroll.
2. **Round icon buttons** (symbol font, no text) for Play/Pause, Stop, Refresh, Close, +/-.
   Green = go (`UI_COLOR_SUCCESS`), red = stop (`UI_COLOR_DANGER`), neutral = 0x1b2838.
3. **Pills** replace dropdowns when there are 10 or fewer choices. Selected: gold 0xf0b429 with dark text 0x2a1c00. Height 52 px.
4. **Search**: pill-shaped (radius 28) textarea, placeholder text, `ui_theme_style_textarea`.
5. **List rows** ~56 px, radius 14, dark 0x16222f. Left: round badge with the first letter, colour from a hash of the NAME (8-colour palette) so it stays stable. Right: dim small print. Playing/selected row: gold outline and gold name. Repaint by flag, never rebuild the list (a rebuild resets scroll).
6. **Empty slots** (favourites, memories): dashed look = darker fill + dim border + short hint ("Hold to save").
7. **Status**: name in gold (font 28), detail line in light grey-blue 0xc9d8e6 (font 24). Show activity with a small animation (5-bar equaliser, 5 Hz timer) only while active and only while the window is open. Delete the timer on hide.
8. **Sliders**: filled `lv_bar` in gold, tap/drag sets the value, - and + buttons stay (long-press repeat).
9. Remove columns that are blank for most rows (for example distance).
10. Use symbols and short words. User text says "SD card", never slang.

## Hard constraints (from the operator, do not break)
- Widen panels, **never shrink the font**. Panel stays inside 1280x720.
- Touch targets: new buttons ~8 mm; chips and icon buttons at least 52-56 px, rows at least 56 px.
- Keep tap and long-press semantics exactly as they were (`LV_EVENT_SHORT_CLICKED` + `LV_EVENT_LONG_PRESSED` when both exist).
- Use theme macros (`UI_COLOR_*`) where one exists; raw hex only for the card/pill shades above.
- The house keyboard code stays as it is (`ui_kbd_set_buttons`, caps cycle, key style).
- A new control also goes on the web UI. A pure restyle adds none.
- Show the layout (HTML mock) before flashing; bundle flashes (each flash costs a QMX power cycle).
- Verify on glass: `/ss.bmp` screenshot of the real window, not only a build.

## Procedure
1. Read the window's source in full. List every control and callback.
2. Mock the layout in HTML (dark card UI), get a yes.
3. Rewrite the builder, keep callbacks. Put geometry in `#define`s.
4. Build, commit, ask "Flash bench1 with <hash>?".
5. Check the screenshot; fix clipped labels (label fit is pixels, not chars).
